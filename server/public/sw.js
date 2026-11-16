// Service worker: receives push notifications and opens the app when one is tapped.
self.addEventListener('install', () => self.skipWaiting())
self.addEventListener('activate', (e) => e.waitUntil(self.clients.claim()))

// Needed so the web app can be installed; every request still goes to the network.
self.addEventListener('fetch', () => {})

self.addEventListener('push', (event) => {
  let data = {}
  try { data = event.data ? event.data.json() : {} } catch { data = { title: 'Smart Safety Helmet', body: event.data?.text() } }
  event.waitUntil(self.registration.showNotification(data.title || 'Smart Safety Helmet', {
    body: data.body || '',
    tag: data.tag,
    renotify: true,
    requireInteraction: !!data.critical,
    icon: '/icons/icon-192.png',
    badge: '/icons/icon-192.png',
    vibrate: data.critical ? [500, 200, 500, 200, 500] : [200, 100, 200],
    timestamp: data.ts || Date.now(),
    data: { helmet: data.helmet }
  }))
})

self.addEventListener('notificationclick', (event) => {
  event.notification.close()
  event.waitUntil((async () => {
    const all = await self.clients.matchAll({ type: 'window', includeUncontrolled: true })
    const existing = all.find(c => new URL(c.url).origin === self.location.origin)
    if (existing) return existing.focus()
    return self.clients.openWindow('/')
  })())
})
