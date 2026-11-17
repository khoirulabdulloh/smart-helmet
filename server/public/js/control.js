// Control Room dashboard
import { ALARMS, SEVERITY, STATE_LABEL, alarmLabel, alarmText } from './labels.js'
import {
  api, requireSession, logout, connectLive, AlarmSound, registerSW, enablePush, pushEnabled,
  pushSupported, highestSeverity, timeAgo, clock, esc, GAS_LABEL
} from './common.js'

const session = requireSession('control')
const $ = (id) => document.getElementById(id)
const helmets = new Map()     // id -> snapshot helm
const sound = new AlarmSound()
let soundOn = true

// --------------------------------------------------------------- Map --------
let map = null
const markers = new Map()
try {
  map = L.map('map', { zoomControl: true }).setView([24.4539, 54.3773], 15)
  L.tileLayer('https://{s}.tile.openstreetmap.org/{z}/{x}/{y}.png', {
    maxZoom: 19, attribution: '© OpenStreetMap'
  }).addTo(map)
} catch (e) { console.warn('Map not available', e) }
let mapFitted = false

function updateMarker (h) {
  if (!map) return
  const t = h.telemetry
  if (!t?.gps_fix || typeof t.lat !== 'number') return
  const sev = highestSeverity(h.alarms)
  const color = sev === 'critical' ? '#ff5a5f' : sev ? '#ffb547' : (h.online ? '#3ccf7a' : '#9aa3b2')
  let m = markers.get(h.id)
  if (!m) {
    m = L.circleMarker([t.lat, t.lon], { radius: 10, weight: 3, fillOpacity: 0.8 }).addTo(map)
    markers.set(h.id, m)
  }
  m.setLatLng([t.lat, t.lon]).setStyle({ color, fillColor: color })
  m.bindTooltip(`${esc(h.name)} · ${esc(h.worker)}`)
  if (!mapFitted) { map.setView([t.lat, t.lon], 17); mapFitted = true }
}

function focusOnMap (id) {
  const m = markers.get(id)
  if (m && map) { map.setView(m.getLatLng(), 18); m.openTooltip() }
}

// ------------------------------------------------------------ Render --------
function renderAlarms () {
  const list = []
  for (const h of helmets.values()) for (const a of h.alarms) list.push({ ...a, h })
  list.sort((a, b) => (SEVERITY[b.severity].rank - SEVERITY[a.severity].rank) || (b.ts - a.ts))

  $('alarm-count').textContent = list.length
  $('alarm-count').className = 'badge count ' + (list.some(a => a.severity === 'critical' && !a.acked) ? 'critical' : list.length ? 'high' : 'ok')

  if (!list.length) {
    $('alarms').innerHTML = '<div class="card empty">No active alarms. All workers are safe.</div>'
    return
  }
  $('alarms').innerHTML = list.map(a => {
    const pending = a.state === 'pending'
    const extra = alarmText(a.code, a.value)
    const flash = a.severity === 'critical' && !a.acked ? 'flash' : ''
    return `
      <article class="card alarm ${a.severity} ${a.acked ? 'acked' : ''} ${flash}">
        <div class="stripe"></div>
        <div>
          <div class="title">${esc(alarmLabel(a.code))}${pending ? ' — waiting for the worker to confirm' : ''}</div>
          <div class="meta">
            <b>${esc(a.h.name)}</b> · ${esc(a.h.worker)} · ${esc(clock(a.since || a.ts))}
            ${extra ? ' · ' + esc(extra) : ''}
          </div>
          <div class="meta">${esc(ALARMS[a.code]?.advice ?? '')}</div>
          <div class="meta">
            <span class="badge ${a.severity}">${SEVERITY[a.severity].label}</span>
            ${a.acked ? '<span class="badge ok">Acknowledged</span>' : ''}
          </div>
        </div>
        <div class="actions">
          ${a.acked ? '' : `<button class="btn small ${a.severity === 'critical' ? 'danger' : ''}" data-ack="${a.h.id}">Acknowledge</button>`}
          <button class="btn small" data-buzz="${a.h.id}">Sound helmet</button>
          <button class="btn small" data-buzzstop="${a.h.id}">Stop sound</button>
          ${typeof a.lat === 'number' ? `<button class="btn small" data-map="${a.h.id}">Show on map</button>` : ''}
        </div>
      </article>`
  }).join('')
}

function metric (k, v, unit = '') {
  return `<div class="metric"><div class="k">${k}</div><div class="v num">${v}${unit ? ` <small>${unit}</small>` : ''}</div></div>`
}

function renderHelmets () {
  const list = [...helmets.values()].sort((a, b) => a.id.localeCompare(b.id))
  $('online-count').textContent = `${list.filter(h => h.online).length} / ${list.length} online`
  $('helmets').innerHTML = list.map(h => {
    const t = h.telemetry || {}
    const fresh = h.online
    const gas = t.gas_level ? GAS_LABEL[t.gas_level] ?? t.gas_level : '—'
    const gasCls = t.gas_level === 'danger' ? 'critical' : t.gas_level === 'warning' ? 'high' : ''
    const vital = t.wrist_link ? (t.vital_valid ? '' : '<small>?</small>') : ''
    return `
      <article class="card helmet ${fresh ? '' : 'offline'}">
        <div class="helmet-head">
          <span class="dot ${fresh ? 'ok' : 'bad'}"></span>
          <div class="who"><div class="name">${esc(h.name)}</div><div class="muted" style="font-size:13px">${esc(h.worker)} · ${esc(h.id)}</div></div>
          ${typeof t.bat_helmet === 'number' ? `<span class="badge ${t.bat_helmet <= 20 ? 'high' : ''}">🪖 ${t.bat_helmet}%</span>` : ''}
          ${typeof t.bat_wrist === 'number' ? `<span class="badge ${t.bat_wrist <= 20 ? 'high' : ''}">⌚ ${t.bat_wrist}%</span>` : ''}
        </div>
        <div class="metrics">
          ${metric('BPM', t.wrist_link && t.bpm ? t.bpm + vital : '—')}
          ${metric('SpO2', t.wrist_link && t.spo2 ? t.spo2 : '—', t.spo2 ? '%' : '')}
          ${metric('Temp', typeof t.temp === 'number' ? t.temp.toFixed(1) : '—', '°C')}
          ${metric('Humidity', typeof t.hum === 'number' ? Math.round(t.hum) : '—', '%')}
          <div class="metric"><div class="k">Gas</div><div class="v"><span class="badge ${gasCls}">${esc(gas)}</span></div></div>
          ${metric('GPS', t.gps_fix ? `${t.sats ?? 0}` : '—', t.gps_fix ? 'sat' : '')}
        </div>
        <div class="chips">
          ${h.alarms.map(a => `<span class="badge ${a.severity}">${esc(alarmLabel(a.code))}</span>`).join('') ||
            (fresh ? '<span class="badge ok">Safe</span>' : '<span class="badge">Offline</span>')}
          ${t.wrist_link === false && fresh ? '<span class="badge">Watch not connected</span>' : ''}
        </div>
        <div class="helmet-foot">
          <span>Last data: ${esc(timeAgo(h.lastSeen))}</span>
          <span><button class="btn small" data-buzz="${h.id}" ${fresh ? '' : 'disabled'}>Sound</button>
          <button class="btn small" data-buzzstop="${h.id}" ${fresh ? '' : 'disabled'}>Stop</button></span>
        </div>
      </article>`
  }).join('')
  for (const h of list) updateMarker(h)
}

function updateSound () {
  let worst = null
  for (const h of helmets.values()) {
    const s = highestSeverity(h.alarms, true)
    if (s && (!worst || SEVERITY[s].rank > SEVERITY[worst].rank)) worst = s
  }
  sound.set(soundOn ? (worst === 'critical' ? 'critical' : worst === 'high' ? 'high' : null) : null)
  document.title = worst ? `(${worst === 'critical' ? '!!' : '!'}) Control Room` : 'Control Room'
}

let renderQueued = false
function render () {
  if (renderQueued) return
  renderQueued = true
  requestAnimationFrame(() => {
    renderQueued = false
    renderAlarms()
    renderHelmets()
    updateSound()
  })
}

async function loadLog () {
  try {
    const rows = await api('/api/alarms?limit=100')
    $('log').innerHTML = rows.map(r => `
      <tr>
        <td class="num">${esc(clock(r.ts))}</td>
        <td>${esc(helmets.get(r.helmet)?.name ?? r.helmet)}</td>
        <td>${r.code === 'ALL' ? '—' : `<span class="badge ${esc(r.severity ?? '')}">${esc(alarmLabel(r.code))}</span>`}</td>
        <td>${esc(STATE_LABEL[r.state] ?? r.state)}${r.actor ? ` <span class="muted">(${esc(r.actor)})</span>` : ''}</td>
      </tr>`).join('') || '<tr><td colspan="4" class="muted">No history yet.</td></tr>'
  } catch (e) { console.warn(e) }
}
let logTimer = null
function refreshLogSoon () { clearTimeout(logTimer); logTimer = setTimeout(loadLog, 400) }

// ------------------------------------------------------------- Live ---------
connectLive((msg) => {
  switch (msg.type) {
    case 'snapshot':
      helmets.clear()
      for (const h of msg.helmets) helmets.set(h.id, h)
      loadLog()
      break
    case 'telemetry': {
      const h = helmets.get(msg.helmet); if (!h) return
      h.telemetry = msg.data; h.lastSeen = msg.data.received; h.online = true
      break
    }
    case 'status': {
      const h = helmets.get(msg.helmet); if (!h) return
      h.online = msg.online
      break
    }
    case 'alarm':
    case 'ack': {
      const h = helmets.get(msg.helmet); if (!h) return
      h.alarms = msg.active
      refreshLogSoon()
      break
    }
  }
  render()
}, (connected) => {
  $('conn-dot').className = 'dot ' + (connected ? 'ok' : 'bad')
  $('conn-text').textContent = connected ? 'Connected' : 'Disconnected — reconnecting…'
})

setInterval(render, 5000)   // refresh "x s ago"

// ----------------------------------------------------------- Buttons --------
document.addEventListener('click', async (e) => {
  const b = e.target.closest('button')
  if (!b) return
  try {
    if (b.dataset.ack) {
      b.disabled = true
      const r = await api(`/api/helmets/${b.dataset.ack}/ack`, { method: 'POST' })
      if (!r.delivered) alert('The helmet is offline: the acknowledge is logged and the helmet buzzer stops when it reconnects.')
    } else if (b.dataset.buzz) {
      await api(`/api/helmets/${b.dataset.buzz}/cmd`, { method: 'POST', body: { cmd: 'buzz', seconds: 5 } })
    } else if (b.dataset.buzzstop) {
      await api(`/api/helmets/${b.dataset.buzzstop}/cmd`, { method: 'POST', body: { cmd: 'buzz_stop' } })
    } else if (b.dataset.map) {
      focusOnMap(b.dataset.map)
    }
  } catch (err) { alert(err.message) }
})

$('btn-logout').onclick = logout
$('btn-sound').onclick = () => {
  soundOn = !soundOn
  $('btn-sound').textContent = soundOn ? '🔊 Sound: on' : '🔇 Sound: off'
  sound.mode = undefined
  updateSound()
}

// Sound needs a user gesture
async function unlockSound () {
  if (await sound.unlock()) {
    $('sound-banner').classList.add('hidden')
    sound.mode = undefined
    updateSound()
  }
}
if (!sound.ready) $('sound-banner').classList.remove('hidden')
$('btn-unlock').onclick = unlockSound
document.addEventListener('pointerdown', unlockSound, { once: true })

// Push notifications
registerSW()
async function refreshPushButton () {
  if (!pushSupported()) { $('btn-push').textContent = '🔕 Push not supported'; $('btn-push').disabled = true; return }
  if (await pushEnabled()) { $('btn-push').textContent = '🔔 Notifications on'; $('btn-push').disabled = true }
}
$('btn-push').onclick = async () => {
  try { await enablePush(); refreshPushButton() } catch (err) { alert(err.message) }
}
refreshPushButton()
void session
