// Built-in MQTT broker (Aedes). Helmets connect here; each helmet may only
// publish to its own topics and subscribe to its own command topic.
import { createServer } from 'node:net'
import { Aedes } from 'aedes'
import { config } from './config.js'
import { hub } from './hub.js'

const ROOT = 'ssh/helmet/'

function topicHelmet (topic) {
  if (!topic.startsWith(ROOT)) return null
  const [id, kind] = topic.slice(ROOT.length).split('/')
  return id && kind ? { id, kind } : null
}

export async function startBroker () {
  const broker = await Aedes.createBroker({
    authenticate (client, username, password, cb) {
      const pass = password ? password.toString() : ''
      if (username === config.mqttAdmin?.username && pass === config.mqttAdmin?.password) {
        client.role = 'admin'
        return cb(null, true)
      }
      const h = config.helmets[username]
      if (h && pass === h.mqttPassword) {
        client.role = 'helmet'
        client.helmetId = username
        return cb(null, true)
      }
      console.log(`[mqtt] login rejected: "${username}"`)
      const err = new Error('Bad username or password')
      err.returnCode = 4
      cb(err, false)
    },

    authorizePublish (client, packet, cb) {
      if (packet.topic.startsWith('$SYS')) return cb(new Error('reserved'))
      if (!client || client.role === 'admin') return cb(null)   // null = Last Will
      const t = topicHelmet(packet.topic)
      if (t && t.id === client.helmetId && t.kind !== 'cmd') return cb(null)
      cb(new Error('topic not allowed'))
    },

    authorizeSubscribe (client, sub, cb) {
      if (client.role === 'admin') return cb(null, sub)
      cb(null, sub.topic === `${ROOT}${client.helmetId}/cmd` ? sub : null)
    }
  })

  broker.on('publish', (packet, client) => {
    const t = topicHelmet(packet.topic)
    if (!t || t.kind === 'cmd') return
    const text = packet.payload.toString()
    try {
      if (t.kind === 'telemetry') hub.onTelemetry(t.id, JSON.parse(text))
      else if (t.kind === 'alarm') hub.onAlarm(t.id, JSON.parse(text))
      else if (t.kind === 'status') hub.onStatus(t.id, text.trim())
    } catch (e) {
      console.log(`[mqtt] invalid payload on ${packet.topic}: ${e.message}`)
    }
  })

  broker.on('clientReady', c => console.log(`[mqtt] connected: ${c.id} (${c.role})`))
  broker.on('clientDisconnect', c => console.log(`[mqtt] disconnected: ${c.id}`))

  hub.publishCommand = (id, cmd) => {
    broker.publish({ topic: `${ROOT}${id}/cmd`, payload: Buffer.from(JSON.stringify(cmd)),
      qos: 1, retain: false, cmd: 'publish', dup: false }, () => {})
    console.log(`[mqtt] command to ${id}: ${JSON.stringify(cmd)}`)
    return hub.helmets.get(id)?.online ?? false
  }

  const server = createServer(broker.handle)
  await new Promise(resolve => server.listen(config.mqttPort, resolve))
  console.log(`[mqtt] broker listening on port ${config.mqttPort}`)
  return broker
}
