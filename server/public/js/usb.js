// USB setup page: talks to the helmet or the watch over USB with the Web Serial API.
import { requireSession, api } from './common.js'

const $ = (id) => document.getElementById(id)
if (!requireSession('control')) throw new Error('not logged in')
if (!('serial' in navigator)) $('unsupported').classList.remove('hidden')

let port = null
let writer = null

const NOTES = {
  helmet: 'The helmet saves the Wi-Fi in its flash and reconnects at once. The watch can then take this Wi-Fi from the helmet (the wearer confirms on the watch).',
  watch: 'The watch joins this Wi-Fi at once and keeps it (it is also used to share the Wi-Fi with the helmet).'
}
function updateNote () { $('kind-note').textContent = NOTES[$('kind').value] }
$('kind').addEventListener('change', updateNote)
updateNote()

function log (text) {
  const el = $('log')
  el.value += text
  if (el.value.length > 60000) el.value = el.value.slice(-40000)
  el.scrollTop = el.scrollHeight
}

function setConnected (on, text) {
  $('conn-dot').className = on ? 'dot ok' : 'dot'
  $('conn-text').textContent = text
  for (const id of ['btn-save', 'btn-show', 'btn-forget', 'btn-send', 'cmd']) $(id).disabled = !on
  $('btn-connect').disabled = on
  $('btn-disconnect').disabled = !on
  $('kind').disabled = on
}

async function send (line) {
  if (!writer) return
  log('> ' + line + '\n')
  await writer.write(new TextEncoder().encode(line + '\n'))
}

async function readLoop () {
  const decoder = new TextDecoder()
  try {
    while (port && port.readable) {
      const reader = port.readable.getReader()
      try {
        for (;;) {
          const { value, done } = await reader.read()
          if (done) break
          if (value) log(decoder.decode(value, { stream: true }))
        }
      } finally { reader.releaseLock() }
    }
  } catch (err) { log('\n[read error] ' + err.message + '\n') }
}

$('btn-connect').addEventListener('click', async () => {
  try {
    port = await navigator.serial.requestPort()
    await port.open({ baudRate: 115200 })
    try { await port.setSignals({ dataTerminalReady: false, requestToSend: false }) } catch {}
    writer = port.writable.getWriter()
    setConnected(true, 'Connected (' + $('kind').value + ')')
    log('--- connected, ' + $('kind').value + ' ---\n')
    readLoop()
  } catch (err) {
    port = null
    setConnected(false, 'Not connected')
    log('[connect failed] ' + err.message + '\n')
  }
})

$('btn-disconnect').addEventListener('click', async () => {
  try { writer?.releaseLock() } catch {}
  writer = null
  try { await port?.close() } catch {}
  port = null
  setConnected(false, 'Not connected')
  log('--- disconnected ---\n')
})

$('btn-save').addEventListener('click', async () => {
  const ssid = $('ssid').value.trim()
  if (!ssid) { alert('Enter the Wi-Fi name.'); return }
  const cfg = { ssid, pass: $('pass').value, host: $('host').value.trim(), port: Number($('port').value) || 1883 }
  await send('wifiset ' + JSON.stringify(cfg))
})
$('btn-show').addEventListener('click', () => send('wifi'))
$('btn-forget').addEventListener('click', () => { if (confirm('Erase the Wi-Fi saved on the device?')) send('wifireset') })
$('btn-send').addEventListener('click', () => { const c = $('cmd').value.trim(); if (c) { send(c); $('cmd').value = '' } })
$('cmd').addEventListener('keydown', (e) => { if (e.key === 'Enter') $('btn-send').click() })
$('btn-clear').addEventListener('click', () => { $('log').value = '' })

// Offer this PC's addresses as the server IP
api('/api/server-info').then((info) => {
  $('hosts').innerHTML = info.addresses.map((a) => '<option value="' + a + '">').join('')
  if (!$('host').value && info.addresses.length) $('host').value = info.addresses[0]
  if (info.mqttPort) $('port').value = info.mqttPort
}).catch(() => {})
