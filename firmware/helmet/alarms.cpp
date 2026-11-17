#include "alarms.h"
#include "serial_log.h"
#include "config.h"
#include "app_state.h"

// ================================================================ Table =====
struct AlarmInfo {
  const char *name;
  Severity    severity;
  bool        latched;    // stays active until acknowledged by the Control Room
};

static const AlarmInfo ALARM_INFO[ALARM_COUNT] = {
  /* NONE                  */ {"NONE",                     SEV_LOW,      false},
  /* FALL_DETECTED         */ {"FALL_DETECTED",            SEV_CRITICAL, true },
  /* IMPACT                */ {"IMPACT",                   SEV_HIGH,     true },
  /* SOS                   */ {"SOS",                      SEV_CRITICAL, true },
  /* GAS_WARNING           */ {"GAS_WARNING",              SEV_HIGH,     false},
  /* GAS_DANGER            */ {"GAS_DANGER",               SEV_CRITICAL, false},
  /* HEAT_STRESS           */ {"HEAT_STRESS",              SEV_HIGH,     false},
  /* HR_ABNORMAL           */ {"HR_ABNORMAL",              SEV_HIGH,     false},
  /* SPO2_LOW              */ {"SPO2_LOW",                 SEV_CRITICAL, false},
  /* WRIST_DISCONNECTED    */ {"WRIST_DISCONNECTED",       SEV_MEDIUM,   false},
  /* BATTERY_LOW           */ {"BATTERY_LOW",              SEV_LOW,      false},
  /* BATTERY_CRITICAL      */ {"BATTERY_CRITICAL",         SEV_MEDIUM,   false},
  /* WRIST_BATTERY_LOW     */ {"WRIST_BATTERY_LOW",        SEV_LOW,      false},
  /* WRIST_BATTERY_CRITICAL*/ {"WRIST_BATTERY_CRITICAL",   SEV_MEDIUM,   false},
};

const char *alarmCodeName(AlarmCode c) { return c < ALARM_COUNT ? ALARM_INFO[c].name : "UNKNOWN"; }
Severity    alarmSeverity(AlarmCode c) { return c < ALARM_COUNT ? ALARM_INFO[c].severity : SEV_LOW; }

const char *severityName(Severity s) {
  switch (s) {
    case SEV_CRITICAL: return "critical";
    case SEV_HIGH:     return "high";
    case SEV_MEDIUM:   return "medium";
    default:           return "low";
  }
}

const char *alarmStateName(AlarmState st) {
  switch (st) {
    case ALARM_STATE_ACTIVE:  return "active";
    case ALARM_STATE_PENDING: return "pending";
    default:                  return "cleared";
  }
}

// ================================================================ Slots ====
struct AlarmSlot {
  AlarmState state = ALARM_STATE_CLEARED;
  bool       acked = false;
  uint32_t   since = 0;       // time it became active / pending
  uint32_t   condSince = 0;   // start of the condition (for "lasts N seconds" rules)
  uint32_t   lastReminder = 0;
  float      value = 0;
};

static AlarmSlot s_slots[ALARM_COUNT];
static HelmetState s_snap;           // state copy used for evaluation
static uint8_t s_lastCountdown = 0;

static void pushEvent(AlarmCode code, AlarmState st, float value, uint8_t countdown,
                      bool toServer = true) {
  AlarmEvent e;
  e.toServer = toServer;
  e.code = code;
  e.severity = alarmSeverity(code);
  e.state = st;
  e.countdown = countdown;
  e.value = value;
  e.uptimeMs = millis();
  e.epoch = currentEpoch();
  e.lat = s_snap.lat;
  e.lon = s_snap.lon;
  e.gpsFix = s_snap.gpsFix;
  if (xQueueSend(g_alarmQueue, &e, 0) != pdTRUE) {
    LOG_PRINTLN("[ALARM] queue full, event dropped");
  }
}

static void setAlarm(AlarmCode code, AlarmState st, float value, uint32_t now, uint8_t countdown = 0) {
  AlarmSlot &s = s_slots[code];
  if (s.state == st) return;
  s.state = st;
  s.value = value;
  s.since = now;
  s.lastReminder = now;
  if (st != ALARM_STATE_CLEARED) s.acked = false;
  LOG_PRINTF("[ALARM] %s -> %s (value %.2f)\n", alarmCodeName(code), alarmStateName(st), value);
  pushEvent(code, st, value, countdown);
  if (st == ALARM_STATE_ACTIVE && alarmSeverity(code) == SEV_MEDIUM) buzzerBeep(1);
}

static inline void clearAlarm(AlarmCode code, uint32_t now) { setAlarm(code, ALARM_STATE_CLEARED, 0, now); }
static inline bool isOn(AlarmCode code) { return s_slots[code].state != ALARM_STATE_CLEARED; }

// Condition must last sustainMs before the alarm activates; clears as soon as it is false.
static void sustained(AlarmCode code, bool cond, uint32_t sustainMs, float value, uint32_t now) {
  AlarmSlot &s = s_slots[code];
  if (cond) {
    if (s.condSince == 0) s.condSince = now;
    if (!isOn(code) && now - s.condSince >= sustainMs) setAlarm(code, ALARM_STATE_ACTIVE, value, now);
  } else {
    s.condSince = 0;
    if (isOn(code)) clearAlarm(code, now);
  }
}

// ============================================================= Public =======
void alarmsBegin() {
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);
}

void alarmsHandleFallEvent(const FallEvent &evt, uint32_t now) {
  if (evt.type == FALL_EVT_FALL) {
    if (s_slots[ALARM_FALL_DETECTED].state == ALARM_STATE_CLEARED) {
      s_lastCountdown = FALL_CONFIRM_TIMEOUT_MS / 1000;
      setAlarm(ALARM_FALL_DETECTED, ALARM_STATE_PENDING, evt.peakG, now, s_lastCountdown);
    }
  } else if (evt.type == FALL_EVT_IMPACT) {
    if (!isOn(ALARM_IMPACT)) setAlarm(ALARM_IMPACT, ALARM_STATE_ACTIVE, evt.peakG, now);
  }
}

void alarmsUpdate(uint32_t now) {
  bool sos, sosCancel, fallCancel, ack;
  uint32_t wristAckMask;
  bool buzzStop;
  uint16_t buzzSec;
  {
    StateLock lock;
    s_snap = g_state;
    sos = g_state.sosRequest;               g_state.sosRequest = false;
    sosCancel = g_state.sosCancelRequest;   g_state.sosCancelRequest = false;
    wristAckMask = g_state.alarmAckMask;    g_state.alarmAckMask = 0;
    fallCancel = g_state.fallCancelRequest; g_state.fallCancelRequest = false;
    ack = g_state.ackRequest;               g_state.ackRequest = false;
    buzzSec = g_state.buzzRequestSec;       g_state.buzzRequestSec = 0;
    buzzStop = g_state.buzzStopRequest;     g_state.buzzStopRequest = false;
  }
  if (buzzSec) buzzerLocate(buzzSec);
  if (buzzStop) { buzzerLocate(0); buzzerHold(false); }     // Control Room: stop the locate sound

  // ---- SOS from the wrist
  if (sos) {
    if (!isOn(ALARM_SOS)) setAlarm(ALARM_SOS, ALARM_STATE_ACTIVE, 0, now);
    else s_slots[ALARM_SOS].acked = false;   // repeated SOS -> sound again
  }

  // ---- SOS cancelled by the wearer (hold on the watch): close it and tell the Control Room
  if (sosCancel && isOn(ALARM_SOS)) {
    LOG_PRINTLN("[ALARM] SOS cancelled by the wearer");
    clearAlarm(ALARM_SOS, now);
  }

  // ---- Fall: pending -> active / cancelled
  AlarmSlot &fall = s_slots[ALARM_FALL_DETECTED];
  if (fall.state == ALARM_STATE_PENDING) {
    if (fallCancel) {
      LOG_PRINTLN("[ALARM] Fall cancelled by the worker (I'm OK)");
      clearAlarm(ALARM_FALL_DETECTED, now);
    } else {
      uint32_t elapsed = now - fall.since;
      if (elapsed >= FALL_CONFIRM_TIMEOUT_MS) {
        setAlarm(ALARM_FALL_DETECTED, ALARM_STATE_ACTIVE, fall.value, now);
      } else {
        uint8_t cd = (FALL_CONFIRM_TIMEOUT_MS - elapsed + 999) / 1000;
        if (cd != s_lastCountdown) {           // countdown update for the wrist screen
          s_lastCountdown = cd;
          pushEvent(ALARM_FALL_DETECTED, ALARM_STATE_PENDING, fall.value, cd, false);
        }
      }
    }
  }

  // ---- Impact: clears automatically
  if (isOn(ALARM_IMPACT) && now - s_slots[ALARM_IMPACT].since >= IMPACT_AUTOCLEAR_MS) {
    clearAlarm(ALARM_IMPACT, now);
  }

  // ---- Gas (with hysteresis)
  if (s_snap.gasLevel == GAS_WARMUP || isnan(s_snap.gasRatio)) {
    s_slots[ALARM_GAS_WARNING].condSince = 0;
    s_slots[ALARM_GAS_DANGER].condSince = 0;
    if (isOn(ALARM_GAS_WARNING)) clearAlarm(ALARM_GAS_WARNING, now);
    if (isOn(ALARM_GAS_DANGER))  clearAlarm(ALARM_GAS_DANGER, now);
  } else {
    float r = s_snap.gasRatio;
    float dangerLim = GAS_DANGER_RATIO  * (isOn(ALARM_GAS_DANGER)  ? GAS_CLEAR_HYSTERESIS : 1.0f);
    float warnLim   = GAS_WARNING_RATIO * (isOn(ALARM_GAS_WARNING) ? GAS_CLEAR_HYSTERESIS : 1.0f);
    sustained(ALARM_GAS_DANGER, r <= dangerLim, GAS_SUSTAIN_MS, r, now);
    bool warnCond = (r <= warnLim) && !isOn(ALARM_GAS_DANGER);
    sustained(ALARM_GAS_WARNING, warnCond, GAS_SUSTAIN_MS, r, now);
  }

  // ---- Heat stress
  if (!isnan(s_snap.heatIndexC)) {
    float lim = HEAT_INDEX_LIMIT_C - (isOn(ALARM_HEAT_STRESS) ? 1.0f : 0.0f);
    sustained(ALARM_HEAT_STRESS, s_snap.heatIndexC >= lim, HEAT_SUSTAIN_MS, s_snap.heatIndexC, now);
  }

  // ---- Vitals from the wrist (only valid readings taken while still)
  bool vitalUsable = s_snap.wristLink &&
                     (s_snap.vitalFlags & VITAL_FLAG_VALID) &&
                     (s_snap.vitalFlags & VITAL_FLAG_STILL) &&
                     (now - s_snap.vitalLastValid < VITAL_STALE_MS);
  if (vitalUsable) {
    bool hrBad = s_snap.bpm > 0 && (s_snap.bpm < HR_MIN_BPM || s_snap.bpm > HR_MAX_BPM);
    bool spo2Bad = s_snap.spo2 > 0 && s_snap.spo2 < SPO2_MIN_PCT;
    sustained(ALARM_HR_ABNORMAL, hrBad, VITAL_SUSTAIN_MS, s_snap.bpm, now);
    sustained(ALARM_SPO2_LOW, spo2Bad, VITAL_SUSTAIN_MS, s_snap.spo2, now);
  } else {
    // Data unusable: stop counting, but alarms already active stay active
    s_slots[ALARM_HR_ABNORMAL].condSince = 0;
    s_slots[ALARM_SPO2_LOW].condSince = 0;
  }

  // ---- Wrist link (30 s grace period after boot)
  if (now > 30000) {
    if (!s_snap.wristLink && !isOn(ALARM_WRIST_DISCONNECTED))
      setAlarm(ALARM_WRIST_DISCONNECTED, ALARM_STATE_ACTIVE, 0, now);
    else if (s_snap.wristLink && isOn(ALARM_WRIST_DISCONNECTED))
      clearAlarm(ALARM_WRIST_DISCONNECTED, now);
  }

  // ---- Helmet & wrist battery (3 % hysteresis)
  auto battery = [&](uint8_t pct, AlarmCode low, AlarmCode crit) {
    if (pct == 255) return;
    if (pct <= BATTERY_CRITICAL_PCT) {
      if (isOn(low)) clearAlarm(low, now);
      if (!isOn(crit)) setAlarm(crit, ALARM_STATE_ACTIVE, pct, now);
    } else if (pct <= BATTERY_LOW_PCT) {
      if (isOn(crit) && pct > BATTERY_CRITICAL_PCT + 3) clearAlarm(crit, now);
      if (!isOn(crit) && !isOn(low)) setAlarm(low, ALARM_STATE_ACTIVE, pct, now);
    } else if (pct > BATTERY_LOW_PCT + 3) {
      if (isOn(low))  clearAlarm(low, now);
      if (isOn(crit)) clearAlarm(crit, now);
    }
  };
  battery(s_snap.batteryPct, ALARM_BATTERY_LOW, ALARM_BATTERY_CRITICAL);
  if (s_snap.wristLink) battery(s_snap.wristBattery, ALARM_WRIST_BATTERY_LOW, ALARM_WRIST_BATTERY_CRITICAL);

  // ---- OK pressed on the watch for one alarm: same effect as the Control Room acknowledge, for that alarm only
  for (int c = 1; c < ALARM_COUNT; c++) {
    if (!(wristAckMask & (1u << c)) || !isOn((AlarmCode)c)) continue;
    LOG_PRINTF("[ALARM] %s acknowledged by the wearer\n", ALARM_INFO[c].name);
    if (ALARM_INFO[c].latched) clearAlarm((AlarmCode)c, now);
    else s_slots[c].acked = true;
  }

  // ---- Acknowledge from the Control Room
  if (ack) {
    LOG_PRINTLN("[ALARM] Acknowledge from the Control Room");
    for (int c = 1; c < ALARM_COUNT; c++) {
      if (!isOn((AlarmCode)c)) continue;
      if (ALARM_INFO[c].latched) clearAlarm((AlarmCode)c, now);
      else s_slots[c].acked = true;
    }
  }

  // ---- Periodic battery reminder (every 60 s while not acknowledged)
  const AlarmCode reminders[] = {ALARM_BATTERY_LOW, ALARM_BATTERY_CRITICAL,
                                 ALARM_WRIST_BATTERY_LOW, ALARM_WRIST_BATTERY_CRITICAL};
  for (AlarmCode c : reminders) {
    AlarmSlot &s = s_slots[c];
    if (s.state == ALARM_STATE_ACTIVE && !s.acked && now - s.lastReminder >= 60000) {
      s.lastReminder = now;
      buzzerBeep(alarmSeverity(c) == SEV_MEDIUM ? 3 : 2);
    }
  }

  // ---- Summary into the shared state
  uint8_t active = 0;
  for (int c = 1; c < ALARM_COUNT; c++) if (s_slots[c].state == ALARM_STATE_ACTIVE) active++;
  StateLock lock;
  g_state.activeAlarms = active;
  g_state.fallPending = (fall.state == ALARM_STATE_PENDING);
  g_state.fallCountdown = g_state.fallPending ? s_lastCountdown : 0;
}

// ============================================================== Buzzer =====
static uint8_t  s_beepsLeft = 0;
static uint32_t s_beepStart = 0;
static uint32_t s_locateUntil = 0;

void buzzerBeep(uint8_t count) {
  if (s_beepsLeft == 0) s_beepStart = millis();
  s_beepsLeft += count;
}

// Bench test (serial `hold` / `release`): GPIO10 stays HIGH for measuring the buzzer circuit.
// Safety limit 10 min so it can never stay on by accident.
static uint32_t s_holdUntil = 0;
void buzzerHold(bool on) { s_holdUntil = on ? millis() + 600000UL : 0; }

void buzzerLocate(uint16_t seconds) { s_locateUntil = millis() + seconds * 1000UL; }

void buzzerUpdate(uint32_t now) {
  bool critical = false, high = false;
  for (int c = 1; c < ALARM_COUNT; c++) {
    const AlarmSlot &s = s_slots[c];
    if (s.state != ALARM_STATE_ACTIVE || s.acked) continue;
    if (ALARM_INFO[c].severity == SEV_CRITICAL) critical = true;
    else if (ALARM_INFO[c].severity == SEV_HIGH) high = true;
  }
  bool pending = s_slots[ALARM_FALL_DETECTED].state == ALARM_STATE_PENDING;

  // Every pattern starts the moment its mode begins (not on a global clock), so the first beep is
  // immediate. HIGH is "tit tit ... tit tit", the same as the watch.
  enum Mode : uint8_t { M_OFF, M_CRITICAL, M_PENDING, M_LOCATE, M_HIGH, M_INFO };
  static Mode s_mode = M_OFF;
  static uint32_t s_modeStart = 0;
  Mode mode = M_OFF;
  if (critical)                     mode = M_CRITICAL;
  else if (pending)                 mode = M_PENDING;
  else if (now < s_locateUntil)     mode = M_LOCATE;
  else if (high)                    mode = M_HIGH;
  else if (s_beepsLeft)             mode = M_INFO;
  if (mode != s_mode) { s_mode = mode; s_modeStart = now; }
  const uint32_t mt = now - s_modeStart;

  bool on = false;
  switch (mode) {
    case M_CRITICAL: on = (mt % 200) < 100; break;          // emergency: 100 ms on / 100 ms off
    case M_PENDING:  on = (mt % 1000) < 200; break;         // fall countdown: one beep per second
    case M_LOCATE:   on = (mt % 500) < 250; break;          // locate helmet (Control Room command)
    case M_HIGH: {                                          // warning: 2 beeps, pause 0.9 s, repeat
      const uint32_t t = mt % 1600;
      on = (t < 200) || (t >= 350 && t < 550);
      break;
    }
    case M_INFO: {                                          // info: 150 ms beeps
      uint32_t t = now - s_beepStart;
      if (t >= 300) { s_beepsLeft--; s_beepStart = now; t = 0; }
      on = s_beepsLeft && t < 150;
      break;
    }
    default: break;
  }
  if (s_holdUntil && (int32_t)(s_holdUntil - now) > 0) on = true;
  digitalWrite(PIN_BUZZER, on ? HIGH : LOW);
}
