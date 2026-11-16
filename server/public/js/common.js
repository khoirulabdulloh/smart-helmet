// Shared helpers for the Control Room dashboard and the worker web app.
import { SEVERITY } from './labels.js'

// ---------------------------------------------------------------- Session --
const KEY = 'ssh-session'
export function getSession () {
  try { return JSON.parse(localStorage.getItem(KEY)) } catch { return null }
}
export function setSession (s) {
  try { s ? localStorage.setItem(KEY, JSON.stringify(s)) : localStorage.removeItem(KEY) } catch {}
}
export function requireSession (role) {
  const s = getSession()
  if (!s || (role && s.role !== role)) { location.replace('/'); return null }
  return s
}

export async function api (path, { method = 'GET', body } = {}) {
  const s = getSession()
  const res = await fetch(path, {
    method,
    headers: { 'Content-Type': 'application/json', ...(s ? { Authorization: `Bearer ${s.token}` } : {}) },
    body: body ? JSON.stringify(body) : undefined
  })
  if (res.status === 401 && path !== '/api/login') { setSession(null); location.replace('/'); return }
  const data = await res.json().catch(() => ({}))
  if (!res.ok) throw new Error(data.error || `HTTP ${res.status}`)
  return data
}

export async function logout () {
  try { await api('/api/logout', { method: 'POST' }) } catch {}
  setSession(null)
  location.replace('/')
}

// ----------------------------------------------------------- WebSocket -----
export function connectLive (onMessage, onState) {
  let ws, retry = 1000
  const open = () => {
    const s = getSession()
    ws = new WebSocket(`${location.protocol === 'https:' ? 'wss' : 'ws'}://${location.host}/ws?token=${encodeURIComponent(s.token)}`)
    ws.onopen = () => { retry = 1000; onState(true) }
    ws.onmessage = (e) => { try { onMessage(JSON.parse(e.data)) } catch (err) { console.error(err) } }
    ws.onclose = (e) => {
      onState(false)
      if (e.code === 4001) { setSession(null); location.replace('/'); return }
      setTimeout(open, retry)
      retry = Math.min(retry * 2, 15000)
    }
  }
  open()
  // Reconnect right away when the phone wakes from the lock screen
  document.addEventListener('visibilitychange', () => {
    if (document.visibilityState === 'visible' && ws.readyState > 1) open()
  })
}

// ---------------------------------------------------------- Alarm sound ----
// Generated with WebAudio (no audio files). Browsers require a user gesture first.
export class AlarmSound {
  constructor () {
    this.ctx = null
    this.timer = null
    this.mode = null
    this.muted = false
  }
  get ready () { return this.ctx?.state === 'running' }
  async unlock () {
    try {
      this.ctx ??= new (window.AudioContext || window.webkitAudioContext)()
      await this.ctx.resume()
    } catch {}
    return this.ready
  }
  #beep (freq, ms) {
    if (!this.ready || this.muted) return
    const o = this.ctx.createOscillator(), g = this.ctx.createGain()
    o.type = 'square'
    o.frequency.value = freq
    g.gain.value = 0.15
    o.connect(g).connect(this.ctx.destination)
    o.start()
    o.stop(this.ctx.currentTime + ms / 1000)
  }
  // mode: 'critical' (continuous), 'high' (beep every 5 s), null (silent)
  set (mode) {
    if (mode === this.mode) return
    this.mode = mode
    clearInterval(this.timer)
    this.timer = null
    if (mode === 'critical') {
      const tick = () => { this.#beep(1100, 180); setTimeout(() => this.#beep(800, 180), 250) }
      tick()
      this.timer = setInterval(tick, 600)
    } else if (mode === 'high') {
      const tick = () => { this.#beep(900, 150); setTimeout(() => this.#beep(900, 150), 300) }
      tick()
      this.timer = setInterval(tick, 5000)
    }
  }
}

// --------------------------------------------------------- Push notifications
function urlB64ToUint8 (b64) {
  const pad = '='.repeat((4 - b64.length % 4) % 4)
  const raw = atob((b64 + pad).replace(/-/g, '+').replace(/_/g, '/'))
  return Uint8Array.from(raw, c => c.charCodeAt(0))
}

export function pushSupported () {
  return 'serviceWorker' in navigator && 'PushManager' in window && window.isSecureContext
}

export async function registerSW () {
  if (!('serviceWorker' in navigator)) return null
  try { return await navigator.serviceWorker.register('/sw.js') } catch (e) { console.warn(e); return null }
}

export async function enablePush () {
  if (!pushSupported()) throw new Error('This browser does not support push notifications (a trusted HTTPS connection is required).')
  const perm = await Notification.requestPermission()
  if (perm !== 'granted') throw new Error('Notification permission was denied.')
  const reg = await navigator.serviceWorker.ready
  const { key } = await api('/api/push/key')
  let sub = await reg.pushManager.getSubscription()
  if (!sub) sub = await reg.pushManager.subscribe({ userVisibleOnly: true, applicationServerKey: urlB64ToUint8(key) })
  await api('/api/push/subscribe', { method: 'POST', body: sub.toJSON() })
  return true
}

export async function pushEnabled () {
  if (!pushSupported() || Notification.permission !== 'granted') return false
  const reg = await navigator.serviceWorker.getRegistration()
  return !!(await reg?.pushManager.getSubscription())
}

// ------------------------------------------------------------- Misc ---------
export async function keepScreenOn () {
  try { await navigator.wakeLock?.request('screen') } catch {}
}

export function vibrate (pattern) {
  try { navigator.vibrate?.(pattern) } catch {}
}

export function highestSeverity (alarms, onlyUnacked = false) {
  let best = null
  for (const a of alarms) {
    if (onlyUnacked && a.acked) continue
    if (a.state !== 'active' && !(a.code === 'FALL_DETECTED' && a.state === 'pending')) continue
    if (!best || SEVERITY[a.severity].rank > SEVERITY[best].rank) best = a.severity
  }
  return best
}

export function timeAgo (ms) {
  if (!ms) return '—'
  const s = Math.max(0, Math.round((Date.now() - ms) / 1000))
  if (s < 60) return `${s} s ago`
  if (s < 3600) return `${Math.floor(s / 60)} min ago`
  return `${Math.floor(s / 3600)} h ago`
}

export function clock (ms) {
  return new Date(ms).toLocaleString('en-GB', { hour: '2-digit', minute: '2-digit', second: '2-digit', day: '2-digit', month: 'short' })
}

export function esc (s) {
  return String(s ?? '').replace(/[&<>"']/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]))
}

export const GAS_LABEL = { warmup: 'Warming up', normal: 'Normal', warning: 'Warning', danger: 'DANGER' }
