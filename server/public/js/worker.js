// Worker web app (phone)
import { ALARMS, SEVERITY, alarmLabel, alarmText } from './labels.js'
import {
  requireSession, logout, connectLive, AlarmSound, registerSW, enablePush, pushEnabled,
  pushSupported, highestSeverity, timeAgo, esc, vibrate, keepScreenOn, GAS_LABEL
} from './common.js'

const session = requireSession('worker')
const $ = (id) => document.getElementById(id)
const sound = new AlarmSound()
let helmet = null
const seen = new Set()   // alarms that already triggered vibration

function render () {
  if (!helmet) return
  $('title').textContent = helmet.name
  $('subtitle').textContent = `${helmet.worker} · ${helmet.id}`
  const t = helmet.telemetry || {}

  // ---- Status banner
  const active = helmet.alarms.filter(a => a.state !== 'cleared')
  const sev = highestSeverity(active)
  const st = $('status')
  if (!helmet.online) {
    st.className = 'status offline'
    $('status-big').textContent = 'Helmet offline'
    $('status-sub').textContent = 'The helmet is not sending data. Make sure it is switched on and Wi-Fi is available.'
  } else if (sev) {
    const top = [...active].sort((a, b) => SEVERITY[b.severity].rank - SEVERITY[a.severity].rank)[0]
    st.className = 'status ' + (sev === 'critical' ? 'critical' : 'high')
    $('status-big').textContent = sev === 'critical' ? 'DANGER' : 'WARNING'
    $('status-sub').textContent = alarmLabel(top.code)
  } else {
    st.className = 'status'
    $('status-big').textContent = 'SAFE'
    $('status-sub').textContent = 'All sensors normal'
  }

  // ---- Alarm list
  $('alarm-list').innerHTML = active.map(a => {
    const extra = alarmText(a.code, a.value)
    const pending = a.state === 'pending'
    return `<div class="card alarm-item ${a.severity}">
      <div class="t">${esc(alarmLabel(a.code))}${pending ? ' — press "I\'M OK" on your watch if you are fine' : ''}</div>
      <div class="d">${extra ? esc(extra) + ' · ' : ''}${esc(ALARMS[a.code]?.advice ?? '')}</div>
      ${a.acked ? '<div class="d">The Control Room has received this alarm.</div>' : ''}
    </div>`
  }).join('')

  // ---- Values
  const wrist = t.wrist_link
  $('bpm').innerHTML = wrist && t.bpm ? `${t.bpm} <small>bpm</small>` : '—'
  $('spo2').innerHTML = wrist && t.spo2 ? `${t.spo2} <small>%</small>` : '—'
  $('vital-note').textContent = !wrist ? 'Watch not connected' : (t.vital_valid ? 'Valid' : (t.vital_still === false ? 'Hand moving' : 'Measuring…'))
  $('temp').innerHTML = typeof t.temp === 'number' ? `${t.temp.toFixed(1)} <small>°C</small>` : '—'
  $('hi').textContent = t.heat_index ? `Feels like ${Number(t.heat_index).toFixed(1)} °C` : ''
  const gasCls = t.gas_level === 'danger' ? 'critical' : t.gas_level === 'warning' ? 'high' : t.gas_level === 'normal' ? 'ok' : ''
  $('gas').innerHTML = t.gas_level ? `<span class="badge ${gasCls}" style="font-size:16px">${esc(GAS_LABEL[t.gas_level] ?? t.gas_level)}</span>` : '—'
  $('bat-h').innerHTML = typeof t.bat_helmet === 'number' ? `${t.bat_helmet} <small>%</small>` : '—'
  $('bat-w').innerHTML = typeof t.bat_wrist === 'number' ? `${t.bat_wrist} <small>%</small>` : '—'
  $('last-seen').textContent = `Last data: ${timeAgo(helmet.lastSeen)}`

  // ---- Sound & vibration
  sound.set(sev === 'critical' && helmet.alarms.some(a => !a.acked) ? 'critical' : sev === 'high' ? 'high' : null)
  for (const a of active) {
    const key = `${a.code}:${a.state}:${a.since}`
    if (!seen.has(key)) {
      seen.add(key)
      vibrate(a.severity === 'critical' ? [400, 150, 400, 150, 400] : [200, 100, 200])
    }
  }
}

connectLive((msg) => {
  if (msg.type === 'snapshot') helmet = msg.helmets[0] ?? null
  else if (!helmet || msg.helmet !== helmet.id) return
  else if (msg.type === 'telemetry') { helmet.telemetry = msg.data; helmet.lastSeen = msg.data.received; helmet.online = true }
  else if (msg.type === 'status') helmet.online = msg.online
  else if (msg.type === 'alarm' || msg.type === 'ack') helmet.alarms = msg.active
  render()
}, (ok) => { $('conn-dot').className = 'dot ' + (ok ? 'ok' : 'bad') })

setInterval(render, 5000)

$('btn-logout').onclick = logout

async function unlockSound () {
  if (await sound.unlock()) { $('sound-banner').classList.add('hidden'); sound.mode = undefined; render() }
  keepScreenOn()
}
if (!sound.ready) $('sound-banner').classList.remove('hidden')
$('btn-unlock').onclick = unlockSound
document.addEventListener('pointerdown', unlockSound, { once: true })

registerSW()
async function refreshPush () {
  if (!pushSupported()) {
    $('push-text').textContent = 'This browser cannot receive push notifications yet. Make sure the server certificate is installed and the page is opened over https.'
    $('btn-push').classList.add('hidden')
  } else if (await pushEnabled()) {
    $('push-text').textContent = 'Notifications are on. Alarms will appear even when the app is closed.'
    $('btn-push').classList.add('hidden')
  }
}
$('btn-push').onclick = async () => {
  try { await enablePush(); refreshPush() } catch (e) { alert(e.message) }
}
refreshPush()
void session
