#include "wifi_manager.h"
#include "serial_log.h"
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Preferences.h>
#include <esp_wifi.h>
#include "config.h"
#include "espnow_link.h"

enum WifiMode : uint8_t { MODE_STATION, MODE_SETUP };

static Preferences s_prefs;
static NetConfig   s_cfg = {};
static bool        s_haveCfg = false;
static WifiMode    s_mode = MODE_STATION;
static uint32_t    s_modeSince = 0;
static uint32_t    s_lastConnected = 0;

static WebServer   s_web(80);
static DNSServer   s_dns;
static bool        s_webRunning = false;
static bool        s_routesAdded = false;
static String      s_networkOptions;      // <option> list from the last scan
static String      s_apName;

static uint8_t     s_channel = 1;
static uint32_t    s_nextHop = 0;
static uint32_t    s_holdUntil = 0;
static uint32_t    s_applyAt = 0;         // leave setup mode at this time (after a save)

// ------------------------------------------------------------- Storage -----
static void copyStr(char *dst, size_t dstLen, const char *src, size_t srcMax) {
  size_t n = strnlen(src, srcMax);
  if (n >= dstLen) n = dstLen - 1;
  memcpy(dst, src, n);
  dst[n] = 0;
}

static void loadConfig() {
  s_prefs.begin("net", false);
  memset(&s_cfg, 0, sizeof(s_cfg));
  s_prefs.getString("ssid", s_cfg.ssid, sizeof(s_cfg.ssid));
  s_prefs.getString("pass", s_cfg.password, sizeof(s_cfg.password));
  s_prefs.getString("host", s_cfg.host, sizeof(s_cfg.host));
  s_cfg.port = s_prefs.getUShort("port", MQTT_PORT);
  if (!s_cfg.host[0]) copyStr(s_cfg.host, sizeof(s_cfg.host), MQTT_HOST, sizeof(s_cfg.host));
  if (!s_cfg.port) s_cfg.port = MQTT_PORT;
  s_haveCfg = s_cfg.ssid[0] != 0;
}

static void saveConfig() {
  s_prefs.putString("ssid", s_cfg.ssid);
  s_prefs.putString("pass", s_cfg.password);
  s_prefs.putString("host", s_cfg.host);
  s_prefs.putUShort("port", s_cfg.port);
  s_haveCfg = s_cfg.ssid[0] != 0;
}

// ---------------------------------------------------------- Web portal -----
static String htmlEscape(const String &s) {
  String o;
  o.reserve(s.length() + 8);
  for (char c : s) {
    switch (c) {
      case '&': o += "&amp;"; break;
      case '<': o += "&lt;"; break;
      case '>': o += "&gt;"; break;
      case '"': o += "&quot;"; break;
      case '\'': o += "&#39;"; break;
      default: o += c;
    }
  }
  return o;
}

static const char PAGE_HEAD[] PROGMEM = R"HTML(<!doctype html><html lang="en"><head>
<meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Helmet Wi-Fi setup</title><style>
body{font-family:system-ui,sans-serif;margin:0;background:#f4f5f7;color:#15181e}
main{max-width:420px;margin:0 auto;padding:20px 16px}
h1{font-size:20px;margin:0 0 4px}p{color:#5d6573;font-size:14px}
label{display:block;font-size:13px;color:#5d6573;margin:14px 0 6px}
input,select{width:100%;box-sizing:border-box;height:42px;padding:0 10px;font-size:16px;border:1px solid #d9dde4;border-radius:9px;background:#fff}
button{width:100%;height:46px;margin-top:20px;border:0;border-radius:9px;background:#e8730c;color:#fff;font-size:16px;font-weight:600}
.card{background:#fff;border:1px solid #d9dde4;border-radius:12px;padding:16px;margin-top:14px}
</style></head><body><main>)HTML";

static void handleRoot() {
  String page = FPSTR(PAGE_HEAD);
  page += "<h1>Smart Safety Helmet " HELMET_ID "</h1>";
  page += "<p>Choose the <b>2.4 GHz</b> Wi-Fi this helmet should use. It is saved in the helmet, not in the code.</p>";
  page += "<form class='card' method='POST' action='/save'>";
  page += "<label for='pick'>Nearby networks</label><select id='pick' onchange=\"document.getElementById('ssid').value=this.value\">";
  page += "<option value=''>Select…</option>" + s_networkOptions + "</select>";
  page += "<label for='ssid'>Wi-Fi name (SSID)</label><input id='ssid' name='ssid' maxlength='32' required value='";
  page += htmlEscape(s_cfg.ssid);
  page += "'><label for='pass'>Wi-Fi password</label><input id='pass' name='pass' type='password' maxlength='64'>";
  page += "<label for='host'>Control Room server IP</label><input id='host' name='host' maxlength='39' value='";
  page += htmlEscape(s_cfg.host);
  page += "'><label for='port'>MQTT port</label><input id='port' name='port' type='number' value='";
  page += String(s_cfg.port);
  page += "'><button type='submit'>Save and connect</button></form></main></body></html>";
  s_web.send(200, "text/html", page);
}

static void handleSave() {
  String ssid = s_web.arg("ssid"), pass = s_web.arg("pass"), host = s_web.arg("host");
  long port = s_web.arg("port").toInt();
  ssid.trim(); host.trim();
  if (ssid.isEmpty() || ssid.length() > 32 || pass.length() > 64 || host.length() > 39) {
    s_web.send(400, "text/plain", "Invalid input. Go back and check the fields.");
    return;
  }
  copyStr(s_cfg.ssid, sizeof(s_cfg.ssid), ssid.c_str(), 33);
  copyStr(s_cfg.password, sizeof(s_cfg.password), pass.c_str(), 65);
  if (!host.isEmpty()) copyStr(s_cfg.host, sizeof(s_cfg.host), host.c_str(), 40);
  if (port > 0 && port < 65536) s_cfg.port = (uint16_t)port;
  saveConfig();
  Serial.printf("[WIFI] Saved from setup page: \"%s\", server %s:%u\n", s_cfg.ssid, s_cfg.host, s_cfg.port);

  String page = FPSTR(PAGE_HEAD);
  page += "<h1>Saved</h1><p>The helmet is now joining <b>" + htmlEscape(ssid) +
          "</b>. This hotspot will close. If the Wi-Fi details are wrong, the hotspot opens again after about 2 minutes.</p></main></body></html>";
  s_web.send(200, "text/html", page);
  s_applyAt = millis() + 1500;
}

static void handleNotFound() {
  // Captive portal: send every unknown URL (phone connectivity checks) to the setup page
  s_web.sendHeader("Location", "http://192.168.4.1/", true);
  s_web.send(302, "text/plain", "");
}

static void scanNetworks() {
  s_networkOptions = "";
  int n = WiFi.scanNetworks();
  String seen = "\n";
  for (int i = 0; i < n; i++) {
    String ssid = WiFi.SSID(i);
    if (ssid.isEmpty() || WiFi.channel(i) > 14) continue;       // 2.4 GHz only
    if (seen.indexOf("\n" + ssid + "\n") >= 0) continue;        // skip duplicates
    seen += ssid + "\n";
    s_networkOptions += "<option value='" + htmlEscape(ssid) + "'>" + htmlEscape(ssid) +
                        " (" + String(WiFi.RSSI(i)) + " dBm)</option>";
  }
  WiFi.scanDelete();
  LOG_PRINTF("[WIFI] Scan found %d networks\n", n);
}

// --------------------------------------------------------------- Modes -----
static void startStation() {
  s_mode = MODE_STATION;
  s_modeSince = millis();
  s_lastConnected = 0;
  WiFi.mode(WIFI_STA);
  WiFi.setBandMode(WIFI_BAND_MODE_2G_ONLY);
  WiFi.setSleep(false);          // keep the radio awake so ESP-NOW packets are not missed
  WiFi.setAutoReconnect(true);
  WiFi.begin(s_cfg.ssid, s_cfg.password);
  LOG_PRINTF("[WIFI] Connecting to \"%s\" (2.4 GHz)...\n", s_cfg.ssid);
}

static void startSetup() {
  s_mode = MODE_SETUP;
  s_modeSince = millis();
  s_applyAt = 0;
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(false, false);
  WiFi.mode(WIFI_AP_STA);
  WiFi.setBandMode(WIFI_BAND_MODE_2G_ONLY);
  WiFi.setSleep(false);
  scanNetworks();

  s_apName = String("SSH-") + HELMET_ID + "-Setup";
  s_channel = 1;
  WiFi.softAP(s_apName.c_str(), SETUP_AP_PASSWORD, s_channel);
  s_dns.start(53, "*", WiFi.softAPIP());
  if (!s_routesAdded) {
    s_web.on("/", HTTP_GET, handleRoot);
    s_web.on("/save", HTTP_POST, handleSave);
    s_web.onNotFound(handleNotFound);
    s_routesAdded = true;
  }
  s_web.begin();
  s_webRunning = true;
  s_nextHop = millis() + SETUP_AP_PHASE_MS;
  espnowSendSetupBeacon();
  Serial.printf("[WIFI] SETUP MODE: hotspot \"%s\" (password in config.h), page http://192.168.4.1\n",
                s_apName.c_str());
  Serial.println("[WIFI] Also listening for Wi-Fi details from the watch (channel sweep every ~70 s)");
}

static void stopSetup() {
  if (s_webRunning) { s_web.stop(); s_webRunning = false; }
  s_dns.stop();
  WiFi.softAPdisconnect(true);
}

// -------------------------------------------------------------- Public -----
void wifiManagerBegin() {
  loadConfig();
  if (s_haveCfg) startStation();
  else {
    Serial.println("[WIFI] No Wi-Fi saved yet");
    startSetup();
  }
}

void wifiManagerLoop(uint32_t now) {
  if (s_mode == MODE_STATION) {
    if (WiFi.status() == WL_CONNECTED) {
      s_lastConnected = now;
    } else {
      uint32_t since = s_lastConnected ? s_lastConnected : s_modeSince;
      if (now - since > WIFI_FAIL_TO_SETUP_MS) {
        LOG_PRINTF("[WIFI] \"%s\" not reachable for %lu s -> setup mode\n", s_cfg.ssid,
                      (unsigned long)(WIFI_FAIL_TO_SETUP_MS / 1000));
        startSetup();
      }
    }
    return;
  }

  // ---- Setup mode
  s_dns.processNextRequest();
  s_web.handleClient();

  if (s_applyAt && (int32_t)(now - s_applyAt) >= 0) {
    s_applyAt = 0;
    stopSetup();
    startStation();
    return;
  }

  int clients = WiFi.softAPgetStationNum();
  if (clients > 0) {
    // A phone is on the setup page: keep the hotspot still
    if (s_channel != 1) { s_channel = 1; esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE); }
    s_nextHop = now + SETUP_AP_PHASE_MS;
  } else {
    // Phase A: hotspot parked on channel 1 for SETUP_AP_PHASE_MS (easy for phones to find).
    // Phase B: one sweep over channels 2..13 and back to 1, SETUP_HOP_DWELL_MS each, sending a
    // setup beacon on every channel so the watch (on its own Wi-Fi channel) can answer.
    if ((int32_t)(now - s_holdUntil) >= 0 && (int32_t)(now - s_nextHop) >= 0) {
      s_channel = s_channel >= 13 ? 1 : s_channel + 1;
      esp_wifi_set_channel(s_channel, WIFI_SECOND_CHAN_NONE);
      s_nextHop = now + (s_channel == 1 ? SETUP_AP_PHASE_MS : SETUP_HOP_DWELL_MS);
      espnowSendSetupBeacon();
    }
    // Saved Wi-Fi may be back (e.g. router restarted): retry it now and then
    if (s_haveCfg && now - s_modeSince > SETUP_RETRY_MS) {
      LOG_PRINTLN("[WIFI] Retrying the saved Wi-Fi");
      stopSetup();
      startStation();
    }
  }
}

bool wifiManagerApplyFromWrist(const WifiConfigPkt &p) {
  char ssid[33], pass[65], host[40];
  copyStr(ssid, sizeof(ssid), p.ssid, sizeof(p.ssid));
  copyStr(pass, sizeof(pass), p.password, sizeof(p.password));
  copyStr(host, sizeof(host), p.server, sizeof(p.server));
  if (!ssid[0]) return false;

  bool changed = strcmp(ssid, s_cfg.ssid) != 0 || strcmp(pass, s_cfg.password) != 0 ||
                 (host[0] && strcmp(host, s_cfg.host) != 0) ||
                 (p.mqtt_port && p.mqtt_port != s_cfg.port);
  if (!changed && s_mode == MODE_STATION) return true;      // same settings: nothing to do

  memcpy(s_cfg.ssid, ssid, sizeof(ssid));
  memcpy(s_cfg.password, pass, sizeof(pass));
  if (host[0]) memcpy(s_cfg.host, host, sizeof(host));
  if (p.mqtt_port) s_cfg.port = p.mqtt_port;
  saveConfig();
  Serial.printf("[WIFI] Saved from the watch: \"%s\", server %s:%u\n", s_cfg.ssid, s_cfg.host, s_cfg.port);

  if (s_mode == MODE_SETUP) s_applyAt = millis() + 500;     // let the ACK go out first
  else { WiFi.disconnect(false, false); startStation(); }
  return true;
}

void wifiManagerHoldChannel(uint32_t now) {
  if (s_mode == MODE_SETUP) s_holdUntil = now + SETUP_HOLD_MS;
}

bool wifiManagerSetConfig(const char *ssid, const char *password, const char *host, uint16_t port) {
  if (!ssid || !ssid[0] || strlen(ssid) >= sizeof(s_cfg.ssid)) return false;
  if (password && strlen(password) >= sizeof(s_cfg.password)) return false;
  if (host && strlen(host) >= sizeof(s_cfg.host)) return false;
  copyStr(s_cfg.ssid, sizeof(s_cfg.ssid), ssid, sizeof(s_cfg.ssid));
  copyStr(s_cfg.password, sizeof(s_cfg.password), password ? password : "", sizeof(s_cfg.password));
  if (host && host[0]) copyStr(s_cfg.host, sizeof(s_cfg.host), host, sizeof(s_cfg.host));
  if (port) s_cfg.port = port;
  saveConfig();
  Serial.printf("[WIFI] Saved over USB: \"%s\", server %s:%u\n", s_cfg.ssid, s_cfg.host, s_cfg.port);
  if (s_mode == MODE_SETUP) s_applyAt = millis() + 500;
  else { WiFi.disconnect(false, false); startStation(); }
  return true;
}

bool wifiManagerSetServer(const char *host, uint16_t port) {
  if (!host || !host[0] || strlen(host) >= sizeof(s_cfg.host)) return false;
  copyStr(s_cfg.host, sizeof(s_cfg.host), host, sizeof(s_cfg.host));
  if (port) s_cfg.port = port;
  s_prefs.putString("host", s_cfg.host);
  s_prefs.putUShort("port", s_cfg.port);
  Serial.printf("[WIFI] Server saved: %s:%u (used at the next MQTT connect)\n", s_cfg.host, s_cfg.port);
  return true;
}

void wifiManagerForget() {
  s_prefs.clear();
  loadConfig();
  Serial.println("[WIFI] Saved Wi-Fi erased");
  if (s_mode == MODE_SETUP) stopSetup();
  startSetup();
}

void wifiManagerEnterSetup() {
  if (s_mode != MODE_SETUP) startSetup();
}

void wifiManagerPrint() {
  Serial.printf("Wi-Fi mode %s  saved \"%s\"  server %s:%u  %s\n",
                s_mode == MODE_SETUP ? "SETUP" : "STATION", s_cfg.ssid, s_cfg.host, s_cfg.port,
                s_mode == MODE_SETUP ? (String("hotspot ") + s_apName + " ch " + s_channel).c_str()
                                     : (WiFi.status() == WL_CONNECTED ? "connected" : "not connected"));
}

bool        wifiManagerInSetup()   { return s_mode == MODE_SETUP; }
bool        wifiManagerHasConfig() { return s_haveCfg; }
const char *wifiManagerSsid()      { return s_cfg.ssid; }
const char *wifiManagerHost()      { return s_cfg.host; }
uint16_t    wifiManagerPort()      { return s_cfg.port; }

bool wifiManagerGetConfig(NetConfig &out) {
  if (!s_haveCfg) return false;
  out = s_cfg;
  return true;
}
