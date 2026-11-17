// End-to-end test against a RUNNING server (npm start) using the default example config.
// Run: node tools/e2e-test.mjs   (from the server folder)

import { spawn } from 'node:child_process'
import { createRequire } from 'node:module'
import { fileURLToPath } from 'node:url'
import { dirname, join } from 'node:path'
const SERVER = process.argv[2] || join(dirname(fileURLToPath(import.meta.url)), '..')
const require = createRequire(SERVER + '/package.json')
const WebSocket = require('ws')
process.env.NODE_TLS_REJECT_UNAUTHORIZED = '0'
const BASE = 'https://127.0.0.1:8443'
const results = []
const check = (name, ok, info = '') => { results.push(ok); console.log(`${ok ? 'PASS' : 'FAIL'}  ${name} ${info}`) }

async function api (path, opts = {}, token) {
  const r = await fetch(BASE + path, { method: opts.method || 'GET', headers: { 'Content-Type': 'application/json', ...(token ? { Authorization: 'Bearer ' + token } : {}) }, body: opts.body ? JSON.stringify(opts.body) : undefined })
  return { status: r.status, data: await r.json().catch(() => null) }
}

const bad = await api('/api/login', { method: 'POST', body: { role: 'control', password: 'wrong' } })
check('wrong login is rejected', bad.status === 401)
const ctl = await api('/api/login', { method: 'POST', body: { role: 'control', password: 'ganti-password-control-room' } })
check('login control room', ctl.status === 200 && ctl.data.token)
const wk = await api('/api/login', { method: 'POST', body: { role: 'worker', helmet: 'h001', pin: '1234' } })
check('worker login H001', wk.status === 200 && wk.data.helmet === 'H001')
const noAuth = await api('/api/helmets')
check('API without a token is rejected', noAuth.status === 401)
const wkH = await api('/api/helmets', {}, wk.data.token)
check('worker sees only their own helmet', wkH.data.length === 1 && wkH.data[0].id === 'H001')
const wkAck = await api('/api/helmets/H001/ack', { method: 'POST' }, wk.data.token)
check('worker may not acknowledge', wkAck.status === 403)

// WebSocket control room
const events = []
const ws = new WebSocket(`wss://127.0.0.1:8443/ws?token=${ctl.data.token}`, { rejectUnauthorized: false })
ws.on('message', m => events.push(JSON.parse(m.toString())))
await new Promise(r => ws.on('open', r))
const wsW = new WebSocket(`wss://127.0.0.1:8443/ws?token=${wk.data.token}`, { rejectUnauthorized: false })
const wEvents = []
wsW.on('message', m => wEvents.push(JSON.parse(m.toString())))

// MQTT ACL: H002 credentials cannot publish H001 topic
const mqtt = require('mqtt')
const intruder = mqtt.connect({ host: '127.0.0.1', port: 1883, username: 'H002', password: 'ganti_password_mqtt2', clientId: 'intruder' })
await new Promise(r => intruder.on('connect', r))
intruder.publish('ssh/helmet/H001/alarm', JSON.stringify({ code: 'SOS', state: 'active', severity: 'critical' }))
const wrongPw = mqtt.connect({ host: '127.0.0.1', port: 1883, username: 'H001', password: 'x', clientId: 'wrongpw', reconnectPeriod: 0 })
const wrongRes = await new Promise(r => { wrongPw.on('connect', () => r('connected')); wrongPw.on('error', e => r(e.message)) })
check('wrong MQTT password is rejected', wrongRes !== 'connected', `(${wrongRes})`)

// Simulator scenario; ack when fall becomes active
const sim = spawn(process.execPath, ['tools/simulate.js', '--scenario'], { cwd: SERVER })
let simOut = ''
sim.stdout.on('data', d => { simOut += d; process.stdout.write('   sim> ' + d) })
let acked = false
const timer = setInterval(async () => {
  const fall = events.find(e => e.type === 'alarm' && e.alarm.code === 'FALL_DETECTED' && e.alarm.state === 'active')
  if (fall && !acked) {
    acked = true
    const r = await api('/api/helmets/H001/ack', { method: 'POST' }, ctl.data.token)
    check('ack from the Control Room is delivered to the online helmet', r.status === 200 && r.data.delivered === true)
  }
}, 200)
const code = await new Promise(r => sim.on('exit', r))
clearInterval(timer)

const seq = events.filter(e => e.type === 'alarm' && e.alarm.code === 'FALL_DETECTED').map(e => e.alarm.state)
check('fall sequence pending -> active -> cleared via WS', JSON.stringify(seq) === '["pending","active","cleared"]', JSON.stringify(seq))
check('telemetry received via WS', events.some(e => e.type === 'telemetry' && e.helmet === 'H001'))
check('gas warning appears and clears', events.filter(e => e.type === 'alarm' && e.alarm.code === 'GAS_WARNING').map(e => e.alarm.state).join() === 'active,cleared')
check('simulator received the ack', code === 0 && simOut.includes('acknowledge received'))
check('ACL: H002 cannot forge an H001 alarm', !events.some(e => e.type === 'alarm' && e.alarm.code === 'SOS'))
check('worker receives events of their own helmet', wEvents.some(e => e.type === 'alarm'))
const log = await api('/api/alarms?limit=20', {}, ctl.data.token)
check('alarm history stored (including ack)', log.data.some(r => r.state === 'ack') && log.data.some(r => r.code === 'FALL_DETECTED'))
const hist = await api('/api/helmets/H001/history?minutes=5', {}, ctl.data.token)
check('telemetry history stored', hist.data.length > 3, `(${hist.data.length} rows)`)
const ca = await fetch('http://127.0.0.1:8090/ca.crt')
check('CA certificate can be downloaded over HTTP', ca.status === 200 && (await ca.arrayBuffer()).byteLength > 500)
const page = await fetch(BASE + '/control.html')
check('Control Room page is served', page.status === 200)
const leaflet = await fetch(BASE + '/vendor/leaflet/leaflet.js')
check('local Leaflet is served', leaflet.status === 200)
const trav = await fetch(BASE + '/..%2f..%2fconfig.json')
check('path traversal is rejected', trav.status === 403 || trav.status === 404)

ws.close(); wsW.close(); intruder.end(); wrongPw.end()
console.log(`\n${results.filter(Boolean).length}/${results.length} passed`)
process.exit(results.every(Boolean) ? 0 : 1)
