// Web server: HTTPS (app + API + WebSocket) and HTTP (certificate install page).
import { createServer as createHttps } from 'node:https'
import { createServer as createHttp } from 'node:http'
import { readFile, stat } from 'node:fs/promises'
import { join, normalize, extname } from 'node:path'
import { randomBytes, timingSafeEqual } from 'node:crypto'
import { networkInterfaces } from 'node:os'
import { execFile } from 'node:child_process'
import { WebSocketServer } from 'ws'
import { config, ROOT } from './config.js'
import { hub } from './hub.js'
import { store } from './db.js'
import { vapidPublicKey } from './push.js'
import { caToDer } from './certs.js'

const PUBLIC = join(ROOT, 'public')
const STATIC_ALIASES = {
  '/vendor/leaflet/': join(ROOT, 'node_modules', 'leaflet', 'dist')
}
const MIME = {
  '.html': 'text/html; charset=utf-8', '.js': 'text/javascript; charset=utf-8',
  '.css': 'text/css; charset=utf-8', '.json': 'application/json', '.png': 'image/png',
  '.svg': 'image/svg+xml', '.webmanifest': 'application/manifest+json', '.ico': 'image/x-icon'
}
const SESSION_DAYS = 30

// ------------------------------------------------------------------ Helper --
function send (res, status, body, headers = {}) {
  const isObj = typeof body === 'object' && !Buffer.isBuffer(body)
  res.writeHead(status, {
    'Content-Type': isObj ? 'application/json' : 'text/plain; charset=utf-8',
    'Cache-Control': 'no-store',
    ...headers
  })
  res.end(isObj ? JSON.stringify(body) : body)
}

// Wi-Fi names on this PC (Windows `netsh`): the network it is connected to and the saved ones.
// Only names are read, never passwords.
function runNetsh (args) {
  return new Promise((resolve) => {
    execFile('netsh', args, { windowsHide: true, timeout: 5000 }, (err, stdout) => resolve(err ? '' : String(stdout)))
  })
}
async function pcWifiNames () {
  if (process.platform !== 'win32') return { current: [], saved: [] }
  const [ifaces, profiles] = await Promise.all([runNetsh(['wlan', 'show', 'interfaces']), runNetsh(['wlan', 'show', 'profiles'])])
  const current = [...ifaces.matchAll(/^\s*SSID\s*:\s*(.+?)\s*$/gm)].map((m) => m[1])
  const saved = [...profiles.matchAll(/^\s*All User Profile\s*:\s*(.+?)\s*$/gm)].map((m) => m[1])
  return { current: [...new Set(current)], saved: [...new Set(saved)] }
}

async function readJson (req) {
  const chunks = []
  let size = 0
  for await (const c of req) {
    size += c.length
    if (size > 64 * 1024) throw new Error('body too large')
    chunks.push(c)
  }
  return chunks.length ? JSON.parse(Buffer.concat(chunks).toString()) : {}
}

function safeEqual (a, b) {
  const x = Buffer.from(String(a)), y = Buffer.from(String(b))
  return x.length === y.length && timingSafeEqual(x, y)
}

function tokenFrom (req, url) {
  const auth = req.headers.authorization || ''
  if (auth.startsWith('Bearer ')) return auth.slice(7)
  return url.searchParams.get('token')
}

function sessionFor (req, url) {
  const token = tokenFrom(req, url)
  return token ? store.getSession(token) : null
}

async function serveStatic (res, pathname) {
  let base = PUBLIC
  let rel = pathname
  for (const [prefix, dir] of Object.entries(STATIC_ALIASES)) {
    if (pathname.startsWith(prefix)) { base = dir; rel = pathname.slice(prefix.length - 1) }
  }
  if (rel === '/') rel = '/index.html'
  const file = normalize(join(base, rel))
  if (!file.startsWith(base)) return send(res, 403, 'Forbidden')
  try {
    const st = await stat(file)
    if (!st.isFile()) throw new Error('not a file')
    const ext = extname(file)
    res.writeHead(200, {
      'Content-Type': MIME[ext] || 'application/octet-stream',
      'Cache-Control': ext === '.html' || file.endsWith('sw.js') ? 'no-cache' : 'max-age=300'
    })
    res.end(await readFile(file))
  } catch {
    send(res, 404, 'Not found')
  }
}

// --------------------------------------------------------------------- API --
async function handleApi (req, res, url, ctx) {
  const path = url.pathname
  const method = req.method

  if (path === '/api/login' && method === 'POST') {
    const body = await readJson(req)
    let role = null, helmet = null
    if (body.role === 'control' && safeEqual(body.password ?? '', config.controlRoomPassword)) {
      role = 'control'
    } else if (body.role === 'worker') {
      const id = String(body.helmet ?? '').trim().toUpperCase()
      const h = config.helmets[id]
      if (h && safeEqual(body.pin ?? '', h.pin)) { role = 'worker'; helmet = id }
    }
    if (!role) return send(res, 401, { error: 'Login failed. Check the helmet ID / PIN / password.' })
    const token = randomBytes(24).toString('base64url')
    store.addSession(token, role, helmet, Date.now() + SESSION_DAYS * 86400e3)
    return send(res, 200, { token, role, helmet })
  }

  if (path === '/api/push/key') return send(res, 200, { key: vapidPublicKey })

  const session = sessionFor(req, url)
  if (!session) return send(res, 401, { error: 'Please log in' })
  const isControl = session.role === 'control'
  const canSee = (id) => isControl || id === session.helmet

  if (path === '/api/logout' && method === 'POST') {
    store.deleteSession(tokenFrom(req, url))
    return send(res, 200, { ok: true })
  }
  if (path === '/api/me') return send(res, 200, { role: session.role, helmet: session.helmet })

  if (path === '/api/helmets' && method === 'GET') {
    return send(res, 200, hub.snapshot(isControl ? null : session.helmet))
  }

  let m = path.match(/^\/api\/helmets\/([A-Za-z0-9_-]+)\/history$/)
  if (m && method === 'GET') {
    if (!canSee(m[1])) return send(res, 403, { error: 'Not allowed' })
    const minutes = Math.min(Number(url.searchParams.get('minutes')) || 60, 24 * 60)
    return send(res, 200, store.telemetryHistory(m[1], Date.now() - minutes * 60e3))
  }

  m = path.match(/^\/api\/helmets\/([A-Za-z0-9_-]+)\/(ack|cmd)$/)
  if (m && method === 'POST') {
    if (!isControl) return send(res, 403, { error: 'Control Room only' })
    const id = m[1]
    if (!config.helmets[id]) return send(res, 404, { error: 'Unknown helmet' })
    if (m[2] === 'ack') return send(res, 200, { ok: true, delivered: hub.acknowledge(id) })
    const body = await readJson(req)
    const allowed = { buzz: { cmd: 'buzz', seconds: Math.min(Math.max(Number(body.seconds) || 5, 1), 60) },
      buzz_stop: { cmd: 'buzz_stop' },
      calibrate_gas: { cmd: 'calibrate_gas' } }
    const cmd = allowed[body.cmd]
    if (!cmd) return send(res, 400, { error: 'Unknown command' })
    return send(res, 200, { ok: true, delivered: hub.command(id, cmd) })
  }

  if (path === '/api/server-info' && method === 'GET') {          // for the USB setup page
    if (!isControl) return send(res, 403, { error: 'Control Room only' })
    const addresses = []
    const items = []
    for (const [name, list] of Object.entries(networkInterfaces())) {
      for (const a of list || []) {
        if (a.family === 'IPv4' && !a.internal) { addresses.push(a.address); items.push({ name, address: a.address }) }
      }
    }
    return send(res, 200, { addresses, items, mqttPort: config.mqttPort })
  }

  if (path === '/api/pc-wifi' && method === 'GET') {              // Wi-Fi names known to this PC (names only)
    if (!isControl) return send(res, 403, { error: 'Control Room only' })
    return send(res, 200, await pcWifiNames())
  }

  if (path === '/api/alarms' && method === 'GET') {
    const limit = Math.min(Number(url.searchParams.get('limit')) || 100, 1000)
    const helmet = isControl ? url.searchParams.get('helmet') : session.helmet
    return send(res, 200, store.alarms(limit, helmet || null))
  }

  if (path === '/api/push/subscribe' && method === 'POST') {
    const body = await readJson(req)
    if (!body?.endpoint || !body?.keys) return send(res, 400, { error: 'Invalid subscription' })
    store.saveSub(body, session.role, session.helmet)
    return send(res, 200, { ok: true })
  }

  send(res, 404, { error: 'Not found' })
}

// --------------------------------------------------------------- WebSocket --
function attachWebSocket (server) {
  const wss = new WebSocketServer({ server, path: '/ws' })

  wss.on('connection', (ws, req) => {
    const url = new URL(req.url, 'https://x')
    const session = sessionFor(req, url)
    if (!session) return ws.close(4001, 'unauthorized')
    ws.session = session
    ws.isAlive = true
    ws.on('pong', () => { ws.isAlive = true })
    ws.send(JSON.stringify({ type: 'snapshot',
      helmets: hub.snapshot(session.role === 'control' ? null : session.helmet) }))
  })

  const broadcast = (helmetId, msg) => {
    const text = JSON.stringify(msg)
    for (const ws of wss.clients) {
      if (ws.readyState !== 1 || !ws.session) continue
      if (ws.session.role === 'control' || ws.session.helmet === helmetId) ws.send(text)
    }
  }
  hub.on('telemetry', e => broadcast(e.helmet, { type: 'telemetry', ...e }))
  hub.on('status',    e => broadcast(e.helmet, { type: 'status', ...e }))
  hub.on('alarm',     e => broadcast(e.helmet, { type: 'alarm', ...e }))
  hub.on('ack',       e => broadcast(e.helmet, { type: 'ack', ...e }))

  // Drop dead connections (phone asleep, Wi-Fi lost)
  setInterval(() => {
    for (const ws of wss.clients) {
      if (!ws.isAlive) { ws.terminate(); continue }
      ws.isAlive = false
      ws.ping()
    }
  }, 30000).unref()
}

// ------------------------------------------------------------------ Start --
export function startWeb (certs) {
  const appHandler = async (req, res) => {
    const url = new URL(req.url, `https://${req.headers.host || 'localhost'}`)
    try {
      if (url.pathname === '/ca.crt') {
        return send(res, 200, caToDer(certs.caCert), {
          'Content-Type': 'application/x-x509-ca-cert',
          'Content-Disposition': 'attachment; filename="SmartSafetyHelmet-CA.crt"' })
      }
      if (url.pathname.startsWith('/api/')) return await handleApi(req, res, url)
      if (req.method !== 'GET' && req.method !== 'HEAD') return send(res, 405, 'Method not allowed')
      await serveStatic(res, url.pathname)
    } catch (e) {
      console.log('[web] error:', e.message)
      if (!res.headersSent) send(res, 400, { error: 'Invalid request' })
    }
  }
  const https = createHttps({ key: certs.key, cert: certs.cert }, appHandler)
  attachWebSocket(https)

  // Optional: the app over plain HTTP for localhost only (preview/development on the server PC).
  // Not reachable from the network because it only listens on 127.0.0.1.
  if (config.localPreviewPort) {
    const preview = createHttp(appHandler)
    attachWebSocket(preview)
    preview.listen(config.localPreviewPort, '127.0.0.1',
      () => console.log(`[web] local preview: http://localhost:${config.localPreviewPort}`))
  }
  https.listen(config.httpsPort, '0.0.0.0', () => console.log(`[web] HTTPS on port ${config.httpsPort}`))

  // HTTP: only for downloading the CA certificate and the install guide
  const http = createHttp(async (req, res) => {
    const url = new URL(req.url, `http://${req.headers.host || 'localhost'}`)
    if (url.pathname === '/ca.crt') {
      return send(res, 200, caToDer(certs.caCert), {
        'Content-Type': 'application/x-x509-ca-cert',
        'Content-Disposition': 'attachment; filename="SmartSafetyHelmet-CA.crt"' })
    }
    if (url.pathname === '/' || url.pathname === '/setup.html') return serveStatic(res, '/setup.html')
    const host = (req.headers.host || 'localhost').replace(/:\d+$/, '')
    res.writeHead(302, { Location: `https://${host}:${config.httpsPort}${url.pathname}${url.search}` })
    res.end()
  })
  http.listen(config.httpPort, '0.0.0.0', () => console.log(`[web] HTTP (certificate page) on port ${config.httpPort}`))
  for (const [srv, port] of [[https, config.httpsPort], [http, config.httpPort]]) {
    srv.on('error', (e) => {
      console.error(`[web] FAILED to open port ${port}: ${e.code}. Change the port in config.json.`)
      process.exit(1)
    })
  }
}
