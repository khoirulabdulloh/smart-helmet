// =============================================================================
//  Smart Safety Helmet — local Control Room server
//  One process: MQTT broker (helmets) + HTTPS web (dashboard & web app) + push.
// =============================================================================
import { config, DATA_DIR } from './config.js'
import { ensureCerts } from './certs.js'
import { store } from './db.js'
import { hub } from './hub.js'
import { startBroker } from './broker.js'
import { startWeb } from './web.js'
import { pushAlarm } from './push.js'

const certs = ensureCerts(DATA_DIR, config.publicHosts ?? [])

await startBroker()
startWeb(certs)

hub.on('alarm', ({ helmet, alarm }) => {
  const h = hub.helmets.get(helmet)
  pushAlarm(h.info, alarm).catch(e => console.log('[push] error:', e.message))
})

setInterval(() => hub.checkStale(), 5000).unref()
setInterval(() => {
  store.pruneTelemetry(Date.now() - (config.keepTelemetryDays ?? 30) * 86400e3)
  store.pruneSessions()
}, 3600e3).unref()

const ips = certs.hosts.filter(h => /^\d+\.\d+\.\d+\.\d+$/.test(h) && h !== '127.0.0.1')
console.log('\n=====================================================')
console.log(' Smart Safety Helmet server ready')
console.log(` Helmets (MQTT)  : ${ips[0] ?? '<PC-IP>'}:${config.mqttPort}`)
for (const ip of ips) {
  console.log(` Dashboard       : https://${ip}:${config.httpsPort}`)
  console.log(` Phone certificate setup: http://${ip}:${config.httpPort}`)
}
console.log('=====================================================\n')
