// =============================================================================
//  Helmet simulator: imitates the helmet firmware (MQTT telemetry, alarms, command replies)
//  so the server and web apps can be tested without hardware.
//
//  npm run simulate                       -> helmet H001, interactive mode (keyboard)
//  npm run simulate -- --id H002          -> another helmet
//  npm run simulate -- --scenario         -> automatic scenario for testing
//  Opsi: --host 127.0.0.1 --port 1883 --password <mqttPassword from config.json>
// =============================================================================
import mqtt from 'mqtt'
import { readFileSync, existsSync } from 'node:fs'
import { join, dirname } from 'node:path'
import { fileURLToPath } from 'node:url'
import readline from 'node:readline'

const ROOT = join(dirname(fileURLToPath(import.meta.url)), '..')
const arg = (name, def) => {
  const i = process.argv.indexOf(`--${name}`)
  return i > 0 && process.argv[i + 1] && !process.argv[i + 1].startsWith('--') ? process.argv[i + 1] : def
}
const cfgPath = existsSync(join(ROOT, 'config.json')) ? join(ROOT, 'config.json') : join(ROOT, 'config.example.json')
const cfg = JSON.parse(readFileSync(cfgPath, 'utf8'))

const ID = arg('id', 'H001')
const HOST = arg('host', '127.0.0.1')
const PORT = Number(arg('port', cfg.mqttPort ?? 1883))
const PASSWORD = arg('password', cfg.helmets[ID]?.mqttPassword)
const SCENARIO = process.argv.includes('--scenario')
const T = `ssh/helmet/${ID}`
const LATCHED = new Set(['FALL_DETECTED', 'SOS', 'IMPACT'])
const SEV = {
  FALL_DETECTED: 'critical', IMPACT: 'high', SOS: 'critical', GAS_WARNING: 'high', GAS_DANGER: 'critical',
  HEAT_STRESS: 'high', HR_ABNORMAL: 'high', SPO2_LOW: 'critical', WRIST_DISCONNECTED: 'medium',
  BATTERY_LOW: 'low', BATTERY_CRITICAL: 'medium'
}

// Start location: around Abu Dhabi, slightly different per helmet
const base = { lat: 24.4539 + (ID.charCodeAt(3) % 5) * 0.0004, lon: 54.3773 + (ID.charCodeAt(3) % 3) * 0.0005 }
const s = { temp: 32, hum: 55, gasRatio: 0.95, bpm: 82, spo2: 97, bat: 86, batW: 71, lat: base.lat, lon: base.lon }
const active = new Map()
const start = Date.now()

const client = mqtt.connect({ host: HOST, port: PORT, clientId: ID, username: ID, password: PASSWORD,
  will: { topic: `${T}/status`, payload: 'offline', qos: 1, retain: true }, reconnectPeriod: 2000 })

function log (...a) { console.log(`[sim ${ID}]`, ...a) }

function gasLevel () {
  if (s.gasRatio <= 0.2) return 'danger'
  if (s.gasRatio <= 0.4) return 'warning'
  return 'normal'
}

function telemetry () {
  // Small variations so the charts and numbers look alive
  s.temp += (Math.random() - 0.5) * 0.2
  s.bpm = Math.round(Math.min(Math.max(s.bpm + (Math.random() - 0.5) * 4, 55), 150))
  s.lat += (Math.random() - 0.5) * 0.00004
  s.lon += (Math.random() - 0.5) * 0.00004
  const msg = {
    id: ID, ts: Math.floor(Date.now() / 1000), uptime_ms: Date.now() - start,
    temp: +s.temp.toFixed(1), hum: s.hum, heat_index: +(s.temp + 1.5).toFixed(1),
    gas_mv: Math.round(5000 / (1 + s.gasRatio * 4)), gas_ratio: +s.gasRatio.toFixed(3), gas_level: gasLevel(),
    gps_fix: true, sats: 9, lat: +s.lat.toFixed(6), lon: +s.lon.toFixed(6),
    wrist_link: true, bpm: s.bpm, spo2: s.spo2, vital_valid: true, vital_still: true, bat_wrist: s.batW,
    bat_helmet: s.bat, bat_v: 3.95, mpu_ok: true,
    active_alarms: [...active.values()].filter(a => a === 'active').length,
    fall_pending: active.get('FALL_DETECTED') === 'pending', rssi: -58
  }
  client.publish(`${T}/telemetry`, JSON.stringify(msg))
}

function alarm (code, state, value = 0) {
  if (state === 'cleared') active.delete(code)
  else active.set(code, state)
  client.publish(`${T}/alarm`, JSON.stringify({
    id: ID, ts: Math.floor(Date.now() / 1000), uptime_ms: Date.now() - start,
    code, severity: SEV[code] ?? 'low', state, value, gps_fix: true, lat: s.lat, lon: s.lon
  }))
  log(`alarm ${code} -> ${state}`)
}

let fallTimer = null
function startFall () {
  alarm('FALL_DETECTED', 'pending', 3.4)
  clearTimeout(fallTimer)
  fallTimer = setTimeout(() => {
    if (active.get('FALL_DETECTED') === 'pending') alarm('FALL_DETECTED', 'active', 3.4)
  }, SCENARIO ? 3000 : 15000)
}

client.on('connect', () => {
  log(`connected to ${HOST}:${PORT}`)
  client.publish(`${T}/status`, 'online', { qos: 1, retain: true })
  client.subscribe(`${T}/cmd`, { qos: 1 })
  telemetry()
})
client.on('error', e => log('error:', e.message))

client.on('message', (topic, payload) => {
  const cmd = JSON.parse(payload.toString())
  log('command received:', JSON.stringify(cmd))
  if (cmd.cmd === 'ack') {
    // Same as the firmware: latched alarms are closed, the buzzer stops
    for (const [code] of active) if (LATCHED.has(code)) alarm(code, 'cleared')
    if (SCENARIO) scenarioAcked()
  }
})

setInterval(telemetry, SCENARIO ? 1000 : 5000)

// ------------------------------------------------------- Interactive mode ----
if (!SCENARIO) {
  console.log(`
Helmet simulator ${ID}. Press a key:
  f = fall (pending 15 s, then active)      o = "I'm OK" (cancel the fall)
  s = SOS                                   i = hard impact
  g = gas warning   G = gas danger          n = gas normal
  h = heat stress   b = high heart rate     x = low SpO2   v = vitals normal
  l = helmet battery low                   c = clear all condition alarms
  q = quit
`)
  readline.emitKeypressEvents(process.stdin)
  if (process.stdin.isTTY) process.stdin.setRawMode(true)
  process.stdin.on('keypress', (str, key) => {
    if (key?.ctrl && key.name === 'c') process.exit()
    switch (str) {
      case 'f': startFall(); break
      case 'o': if (active.get('FALL_DETECTED') === 'pending') { clearTimeout(fallTimer); alarm('FALL_DETECTED', 'cleared') } break
      case 's': alarm('SOS', 'active'); break
      case 'i': alarm('IMPACT', 'active', 4.6); break
      case 'g': s.gasRatio = 0.35; alarm('GAS_WARNING', 'active', 0.35); break
      case 'G': s.gasRatio = 0.15; if (active.has('GAS_WARNING')) alarm('GAS_WARNING', 'cleared'); alarm('GAS_DANGER', 'active', 0.15); break
      case 'n': s.gasRatio = 0.95; for (const c of ['GAS_WARNING', 'GAS_DANGER']) if (active.has(c)) alarm(c, 'cleared'); break
      case 'h': s.temp = 39; alarm('HEAT_STRESS', 'active', 42.5); break
      case 'b': s.bpm = 135; alarm('HR_ABNORMAL', 'active', 135); break
      case 'x': s.spo2 = 86; alarm('SPO2_LOW', 'active', 86); break
      case 'v': s.bpm = 82; s.spo2 = 97; for (const c of ['HR_ABNORMAL', 'SPO2_LOW']) if (active.has(c)) alarm(c, 'cleared'); break
      case 'l': s.bat = 15; alarm('BATTERY_LOW', 'active', 15); break
      case 'c': for (const [c] of active) if (!LATCHED.has(c)) alarm(c, 'cleared'); s.gasRatio = 0.95; s.temp = 32; break
      case 'q': client.end(false, () => process.exit()); break
    }
  })
}

// ------------------------------------------------------ Automatic scenario ---
let scenarioAcked = () => {}
if (SCENARIO) {
  const wait = ms => new Promise(r => setTimeout(r, ms))
  ;(async () => {
    await new Promise(r => client.once('connect', r))
    await wait(1500)
    log('SCENARIO 1: gas warning, then back to normal')
    s.gasRatio = 0.35; alarm('GAS_WARNING', 'active', 0.35)
    await wait(2000)
    s.gasRatio = 0.95; alarm('GAS_WARNING', 'cleared')
    await wait(1000)
    log('SCENARIO 2: fall -> pending -> active, waiting for an acknowledge from the Control Room (max 60 s)')
    startFall()
    const acked = await Promise.race([
      new Promise(r => { scenarioAcked = () => r(true) }),
      wait(60000).then(() => false)
    ])
    log(acked ? 'RESULT: acknowledge received, fall alarm closed' : 'RESULT: no acknowledge within 60 s')
    await wait(1500)
    client.end(false, () => process.exit(acked ? 0 : 1))
  })()
}
