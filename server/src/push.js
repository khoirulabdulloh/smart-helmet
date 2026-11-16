// Web Push notifications to the Control Room and worker phones.
// Note: Web Push goes through the browser vendor's push service (Google/Apple/Mozilla),
// so the server PC AND the phones need internet access for push delivery.
import * as webpush from 'web-push'
import { existsSync, readFileSync, writeFileSync } from 'node:fs'
import { join } from 'node:path'
import { config, DATA_DIR } from './config.js'
import { store } from './db.js'
import { alarmLabel, alarmText, ALARMS } from '../public/js/labels.js'

const vapidPath = join(DATA_DIR, 'vapid.json')
let vapid
if (existsSync(vapidPath)) {
  vapid = JSON.parse(readFileSync(vapidPath, 'utf8'))
} else {
  vapid = webpush.generateVAPIDKeys()
  writeFileSync(vapidPath, JSON.stringify(vapid))
}
webpush.setVapidDetails(config.vapidSubject || 'mailto:admin@example.com', vapid.publicKey, vapid.privateKey)

export const vapidPublicKey = vapid.publicKey

const PUSH_SEVERITIES = new Set(['critical', 'high'])

export async function pushAlarm (helmet, alarm) {
  const isFallPending = alarm.code === 'FALL_DETECTED' && alarm.state === 'pending'
  if (alarm.state === 'cleared') return
  if (!PUSH_SEVERITIES.has(alarm.severity) && !isFallPending) return

  const extra = alarmText(alarm.code, alarm.value)
  const payload = JSON.stringify({
    title: `${alarm.severity === 'critical' ? '🚨' : '⚠️'} ${alarmLabel(alarm.code)}${isFallPending ? ' (awaiting confirmation)' : ''}`,
    body: `${helmet.name} · ${helmet.worker}${extra ? ' · ' + extra : ''}\n${ALARMS[alarm.code]?.advice ?? ''}`,
    tag: `${helmet.id}-${alarm.code}`,
    critical: alarm.severity === 'critical',
    helmet: helmet.id,
    ts: alarm.ts
  })

  const subs = store.subsFor(helmet.id)
  await Promise.all(subs.map(async ({ endpoint, sub }) => {
    try {
      await webpush.sendNotification(sub, payload, { TTL: 300, urgency: 'high' })
    } catch (e) {
      if (e.statusCode === 404 || e.statusCode === 410) store.deleteSub(endpoint)   // subscription expired
      else console.log(`[push] send failed: ${e.statusCode ?? ''} ${e.message}`)
    }
  }))
}
