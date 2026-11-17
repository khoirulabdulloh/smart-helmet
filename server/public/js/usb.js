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
  for (const id of ['btn-save', 'btn-show', 'btn-forget', 'btn-send', 'btn-scan', 'cmd']) $(id).disabled = !on
  $('btn-connect').disabled = on
  $('btn-disconnect').disabled = !on
  $('kind').disabled = on
}

async function send (line) {
  if (!writer) return
  log('> ' + line + '\n')
  await writer.write(new TextEncoder().encode(line + '\n'))
}

// ---------------------------------------------------------- Networks --
let scanNames = [] // seen by the device
let pcCurrent = [] // the PC is connected to
let pcSaved = [] // saved on the PC

function esc (t) {
  return String(t).replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]))
}

function renderPick () {
  const opts = ['<option value="">- pick a network, or type the name below -</option>']
  const group = (title, items) => {
    if (!items.length) return
    opts.push('<optgroup label="' + esc(title) + '">' +
      items.map((n) => '<option value="' + esc(n.value) + '">' + esc(n.label) + '</option>').join('') + '</optgroup>')
  }
  group('Seen by the device (scan)', scanNames.map((n) => ({
    value: n.ssid,
    label: n.ssid + '  (' + n.rssi + ' dBm' + (n.open ? ', open' : '') + ')'
  })))
  group('This PC is connected to', pcCurrent.map((n) => ({ value: n, label: n })))
  group('Saved on this PC', pcSaved.filter((n) => !pcCurrent.includes(n)).map((n) => ({ value: n, label: n })))
  $('pick').innerHTML = opts.join('')
}
let pcItems = [] // this PC's addresses with the adapter name

// The helmet must reach this PC: use the PC's Wi-Fi address when the chosen network is the one the PC is on
function updateHostHint () {
  const ssid = $('ssid').value.trim()
  const wifiItem = pcItems.find((i) => /wi-?fi|wireless|wlan/i.test(i.name))
  const note = $('host-note')
  if (!ssid || !pcCurrent.length) { note.textContent = ''; return }
  if (pcCurrent.includes(ssid)) {
    if (wifiItem) $('host').value = wifiItem.address
    note.textContent = 'This PC is on "' + ssid + '"' + (wifiItem ? ' with address ' + wifiItem.address + ': filled in.' : '.')
  } else {
    note.textContent = 'Warning: this PC is on "' + pcCurrent[0] + '", not "' + ssid +
      '". The device can only reach the server if the PC joins the same network: then enter the PC address on that network.'
  }
}
$('pick').addEventListener('change', () => { if ($('pick').value) { $('ssid').value = $('pick').value; updateHostHint() } })
$('ssid').addEventListener('input', updateHostHint)

function handleScanLine (line) {
  if (!line.startsWith('{"scan"')) return
  try {
    const seen = new Map()
    for (const n of JSON.parse(line).scan) {
      if (!seen.has(n.ssid) || seen.get(n.ssid).rssi < n.rssi) seen.set(n.ssid, n)
    }
    scanNames = [...seen.values()].sort((a, b) => b.rssi - a.rssi)
    renderPick()
    log('\n[' + scanNames.length + ' networks found: see the list in "Choose a network"]\n')
  } catch { /* partial line */ }
}

async function loadPcNetworks () {
  try {
    const r = await api('/api/pc-wifi')
    pcCurrent = r.current || []
    pcSaved = r.saved || []
    renderPick()
    updateHostHint()
  } catch { /* not a Windows server, or no Wi-Fi adapter */ }
}
$('btn-pc').addEventListener('click', loadPcNetworks)
$('btn-scan').addEventListener('click', () => { log('(scanning, about 5 seconds)\n'); send('wifiscan') })
loadPcNetworks()

// ------------------------------------------------------------ Serial --
async function readLoop () {
  let pending = ''
  const decoder = new TextDecoder()
  try {
    while (port && port.readable) {
      const reader = port.readable.getReader()
      try {
        for (;;) {
          const { value, done } = await reader.read()
          if (done) break
          if (value) {
            const text = decoder.decode(value, { stream: true })
            log(text)
            pending += text
            const lines = pending.split(/\r?\n/)
            pending = lines.pop()
            lines.forEach((l) => handleScanLine(l.trim()))
          }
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
$('btn-forget').addEventListener('click', () => { if (confirm('Erase the Wi-Fi saved on the device?')) send($('kind').value === 'watch' ? 'wififorget' : 'wifireset') })
$('btn-send').addEventListener('click', () => { const c = $('cmd').value.trim(); if (c) { send(c); $('cmd').value = '' } })
$('cmd').addEventListener('keydown', (e) => { if (e.key === 'Enter') $('btn-send').click() })
$('btn-clear').addEventListener('click', () => { $('log').value = '' })

// Offer this PC's addresses as the server IP
api('/api/server-info').then((info) => {
  $('hosts').innerHTML = info.addresses.map((a) => '<option value="' + a + '">').join('')
  pcItems = info.items || []
  if (!$('host').value && info.addresses.length) $('host').value = info.addresses[0]
  updateHostHint()
  if (info.mqttPort) $('port').value = info.mqttPort
}).catch(() => {})
