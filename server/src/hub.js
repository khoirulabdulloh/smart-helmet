// Core: latest status of each helmet, active alarms, logging, and events for WebSocket/push.
import { EventEmitter } from 'node:events'
import { config, helmetInfo } from './config.js'
import { store } from './db.js'

const LATCHED = new Set(['FALL_DETECTED', 'SOS', 'IMPACT'])

class Hub extends EventEmitter {
  constructor () {
    super()
    this.helmets = new Map()   // id -> { info, online, lastSeen, telemetry, alarms: Map(code -> alarm) }
    for (const id of Object.keys(config.helmets)) this.#ensure(id)
    this.publishCommand = () => false   // set by the broker
  }

  #ensure (id) {
    if (!this.helmets.has(id)) {
      this.helmets.set(id, { info: helmetInfo(id) ?? { id, name: id, worker: '' },
        online: false, lastSeen: 0, telemetry: null, alarms: new Map() })
    }
    return this.helmets.get(id)
  }

  #setOnline (id, online) {
    const h = this.#ensure(id)
    if (h.online === online) return
    h.online = online
    console.log(`[hub] ${id} ${online ? 'ONLINE' : 'OFFLINE'}`)
    this.emit('status', { helmet: id, online, lastSeen: h.lastSeen })
  }

  // ---- Messages from helmets (via MQTT)
  onTelemetry (id, data) {
    const h = this.#ensure(id)
    const now = Date.now()
    h.lastSeen = now
    h.telemetry = { ...data, received: now }
    this.#setOnline(id, true)
    this.#dropStaleAlarms(id, h, data, now)
    store.addTelemetry(id, now, data)
    this.emit('telemetry', { helmet: id, data: h.telemetry })
  }

  // A helmet that restarts forgets its alarms without sending "cleared", so the server would keep them
  // forever. The helmet's telemetry says how many alarms it has: zero for a while means they are gone.
  #dropStaleAlarms (id, h, data, now) {
    if (data.active_alarms !== 0 || data.fall_pending) return
    for (const [code, a] of h.alarms) {
      if (a.state !== 'active' || now - a.ts < 15000) continue
      h.alarms.delete(code)
      const cleared = { ...a, state: 'cleared', ts: now }
      store.addAlarm(cleared)
      console.log(`[hub] ${id} ${code} -> cleared (the helmet reports no active alarm)`)
      this.emit('alarm', { helmet: id, alarm: cleared, active: this.activeAlarms(id) })
    }
  }

  onStatus (id, text) {
    const h = this.#ensure(id)
    if (text === 'online') h.lastSeen = Date.now()
    this.#setOnline(id, text === 'online')
  }

  onAlarm (id, ev) {
    const h = this.#ensure(id)
    const now = Date.now()
    h.lastSeen = now
    this.#setOnline(id, true)

    const code = String(ev.code)
    const alarm = {
      helmet: id,
      code,
      severity: ev.severity ?? 'low',
      state: ev.state ?? 'active',
      value: typeof ev.value === 'number' ? ev.value : null,
      lat: ev.gps_fix ? ev.lat : (h.telemetry?.lat ?? null),
      lon: ev.gps_fix ? ev.lon : (h.telemetry?.lon ?? null),
      ts: now
    }

    const prev = h.alarms.get(code)
    if (alarm.state === 'cleared') {
      h.alarms.delete(code)
    } else {
      alarm.since = prev && prev.state !== 'cleared' ? prev.since : now
      // The "acked" flag is reset when an alarm escalates from pending to active
      alarm.acked = prev?.acked && prev.state === alarm.state ? true : false
      h.alarms.set(code, alarm)
    }
    store.addAlarm(alarm)
    console.log(`[hub] ${id} ${code} -> ${alarm.state}`)
    this.emit('alarm', { helmet: id, alarm, active: this.activeAlarms(id) })
  }

  // ---- Control Room actions
  acknowledge (id, actor = 'Control Room') {
    const h = this.#ensure(id)
    for (const a of h.alarms.values()) a.acked = true
    store.addAlarm({ helmet: id, ts: Date.now(), code: 'ALL', state: 'ack', actor })
    const sent = this.publishCommand(id, { cmd: 'ack' })
    this.emit('ack', { helmet: id, active: this.activeAlarms(id), actor })
    // Latched alarms disappear once the helmet replies "cleared"; others stay until their condition is normal
    return sent
  }

  command (id, cmd) {
    return this.publishCommand(id, cmd)
  }

  // ---- Query
  activeAlarms (id) {
    const h = this.helmets.get(id)
    return h ? [...h.alarms.values()] : []
  }

  snapshot (onlyHelmet = null) {
    const list = []
    for (const [id, h] of this.helmets) {
      if (onlyHelmet && id !== onlyHelmet) continue
      list.push({ ...h.info, online: h.online, lastSeen: h.lastSeen, telemetry: h.telemetry,
        alarms: [...h.alarms.values()] })
    }
    return list
  }

  isLatched (code) { return LATCHED.has(code) }

  // Mark offline when no data arrives for a while (e.g. helmet died before its Last Will)
  checkStale () {
    const limit = (config.offlineAfterSeconds ?? 20) * 1000
    for (const [id, h] of this.helmets) {
      if (h.online && Date.now() - h.lastSeen > limit) this.#setOnline(id, false)
    }
  }
}

export const hub = new Hub()
