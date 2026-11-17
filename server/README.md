# Smart Safety Helmet — Control Room server

One Node.js process that runs on a PC in the Control Room:

- **MQTT broker** (Aedes) that the helmets connect to, with a login and topic rules per helmet
- **HTTPS web server** with the **Control Room dashboard** and the **worker web app** (PWA)
- **WebSocket** for live updates, **SQLite** for telemetry and alarm history
- **Web Push** notifications to workers' phones
- A **local certificate authority** so phones can trust the HTTPS site without a public domain

```
helmet --(Wi-Fi 2.4 GHz, MQTT :1883)--> server --(HTTPS + WebSocket :8443)--> dashboard / phones
```

## Requirements

- Node.js **22.5 or newer** (uses the built-in `node:sqlite`; tested with 24.18)
- The PC and the helmets on the same 2.4 GHz network

## Install and run

```bash
cd server
npm install
npm start
```

On Windows you can double-click **`start-dashboard.bat`** instead: it installs the dependencies on the first run, starts the server and opens the dashboard (`http://localhost:8091`) in the default browser. Close the window to stop the server.

The first run creates:

| Path | What | Git |
|---|---|---|
| `config.json` | Copy of `config.example.json`. **Edit the passwords.** | ignored |
| `data/` | SQLite database, local CA and server certificate, VAPID keys | ignored |

When the server is ready it prints the addresses to use, for example:

```
Helmets (MQTT)  : 10.150.188.138:1883
Dashboard       : https://10.150.188.138:8443
Phone certificate setup: http://10.150.188.138:8090
```

## Ports

| Port | Use | Config key |
|---|---|---|
| 1883 | MQTT broker (helmets) | `mqttPort` |
| 8443 | HTTPS: dashboard, worker app, API, WebSocket | `httpsPort` |
| 8090 | Plain HTTP page to download the CA certificate (redirects everything else to HTTPS) | `httpPort` |
| 8091 | Plain HTTP on `localhost` only, for previews and tools that reject a self-signed certificate | `localPreviewPort` |

If a port is busy the server exits with a message; change it in `config.json`. Both web servers bind to IPv4.

## Configuration (`config.json`)

| Key | Meaning |
|---|---|
| `controlRoomPassword` | Password for the Control Room dashboard |
| `mqttAdmin` | MQTT login that can publish and subscribe anywhere (for tools such as `mosquitto_sub`) |
| `helmets` | One entry per helmet, keyed by helmet ID (`H001`): `name`, `worker`, `mqttPassword` (the helmet's MQTT password), `pin` (the worker's login PIN) |
| `publicHosts` | Extra host names or IPs to put in the HTTPS certificate (for example a fixed DNS name). The PC's own IPv4 addresses are always included |
| `vapidSubject` | `mailto:` contact sent with Web Push requests |
| `offlineAfterSeconds` | A helmet with no message for this long is shown offline |
| `keepTelemetryDays` | Telemetry older than this is deleted hourly |

Restart the server after changing `config.json`. If the PC's IP address or `publicHosts` changes, the server certificate is regenerated automatically on the next start. The CA stays the same, so phones do not need to reinstall it. The server certificate is valid for 820 days, the CA for 10 years.

## Connecting a helmet

The helmet stores the server address in flash (setup hotspot `SSH-<ID>-Setup`, or shared by the watch). Set:

- **Server**: the PC's IP and port 1883
- **MQTT user**: the helmet ID, for example `H001`
- **MQTT password**: `mqttPassword` for that helmet in `config.json`

Use a **fixed IP** for the server PC (DHCP reservation), or the helmets will lose it when the address changes.

### MQTT topics

| Topic | Direction | Payload |
|---|---|---|
| `ssh/helmet/<ID>/telemetry` | helmet → server | JSON sensor readings |
| `ssh/helmet/<ID>/alarm` | helmet → server | JSON alarm event |
| `ssh/helmet/<ID>/status` | helmet → server | text, online/offline (also the Last Will) |
| `ssh/helmet/<ID>/cmd` | server → helmet | JSON command (acknowledge, locate buzzer, …) |

A helmet can publish only to its own `telemetry`, `alarm` and `status` topics and subscribe only to its own `cmd` topic. The `mqttAdmin` login is not restricted.

## Installing the certificate on phones

The HTTPS certificate is signed by a CA generated on this PC, so phones must trust that CA once. Without HTTPS the worker app cannot install as a PWA or receive push notifications.

1. On the phone, on the same Wi-Fi, open `http://<PC-IP>:8090`.
2. Download the CA certificate (`/ca.crt`) and follow the on-page steps for Android or iOS.
   - **iOS**: install the profile, then enable it in *Settings → General → About → Certificate Trust Settings*.
   - **Android**: *Settings → Security → Encryption & credentials → Install a certificate → CA certificate*.
3. Open `https://<PC-IP>:8443/worker.html`, log in, and choose "Add to home screen".

## Using it

- **Control Room**: open `https://<PC-IP>:8443/control.html` and log in with `controlRoomPassword`. You get the helmet list, live readings, a map, alarms with acknowledge, the locate buzzer command, and history.
- **Worker app**: open `https://<PC-IP>:8443/worker.html` (`https://<PC-IP>:8443` is the landing page), log in with the helmet ID and PIN. A worker sees only their own helmet and receives push notifications for its alarms.
- **HTTP API** (used by the web apps; needs a session token from `POST /api/login`): `/api/me`, `/api/helmets`, `/api/alarms`, `/api/push/key`, `/api/push/subscribe`, `/api/logout`. Live updates arrive over a WebSocket on the same HTTPS port.

## Tools

Run from the `server` folder while the server is running.

```bash
# Simulated helmet H001, interactive keyboard control
npm run simulate

# Another helmet, or a remote server
npm run simulate -- --id H002 --host 192.168.1.10

# Automatic scenario (falls, gas, SOS, ...)
npm run simulate -- --scenario

# End-to-end test against a running server with the default example config
node tools/e2e-test.mjs

# Regenerate the PWA icons
npm run icons
```

The end-to-end test logs in with the **example** passwords and PINs, so run it only with an unchanged `config.example.json`-style config (or temporarily set the same values).

## Security notes

- `data/` holds the **CA private key**, the server key and the **VAPID private key**. Never commit, share or back it up somewhere public. Anyone with the CA key can issue certificates your phones trust.
- `config.json` holds every password. It is git-ignored.
- Change **every default password and PIN** before real use, and keep the server on a network you control (a dedicated router is best). The MQTT port 1883 is not encrypted.
- Sessions are bearer tokens stored in SQLite and expire automatically.

## Folder layout

| Path | Content |
|---|---|
| `src/index.js` | Starts everything |
| `src/broker.js` | MQTT broker, logins and topic rules |
| `src/hub.js` | Live helmet state, alarm logic, offline detection, commands |
| `src/web.js` | HTTPS and HTTP servers, API, WebSocket |
| `src/db.js` | SQLite storage (telemetry, alarms, sessions, push subscriptions) |
| `src/certs.js` | Local CA and server certificate |
| `src/push.js` | Web Push |
| `public/` | Dashboard, worker app, service worker, manifest, styles |
| `tools/` | Simulator, end-to-end test, icon generator |
