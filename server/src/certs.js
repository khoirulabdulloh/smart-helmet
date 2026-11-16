// Local HTTPS certificates: one local CA (installed once on each phone) plus a server
// certificate signed by it. The server certificate is regenerated automatically when
// the PC's IP address changes; the CA stays the same, so phones need no reinstall.
import forge from 'node-forge'
import { existsSync, readFileSync, writeFileSync } from 'node:fs'
import { join } from 'node:path'
import { networkInterfaces, hostname } from 'node:os'

const { pki, md } = forge

export function localAddresses () {
  const ips = []
  for (const list of Object.values(networkInterfaces())) {
    for (const a of list || []) {
      if (a.family === 'IPv4' && !a.internal) ips.push(a.address)
    }
  }
  return ips
}

function randomSerial () {
  return '01' + forge.util.bytesToHex(forge.random.getBytesSync(15))
}

function createCA () {
  const keys = pki.rsa.generateKeyPair(2048)
  const cert = pki.createCertificate()
  cert.publicKey = keys.publicKey
  cert.serialNumber = randomSerial()
  cert.validity.notBefore = new Date(Date.now() - 86400e3)
  cert.validity.notAfter = new Date(Date.now() + 10 * 365 * 86400e3)
  const attrs = [{ name: 'commonName', value: 'Smart Safety Helmet Local CA' },
    { name: 'organizationName', value: 'Smart Safety Helmet' }]
  cert.setSubject(attrs)
  cert.setIssuer(attrs)
  cert.setExtensions([
    { name: 'basicConstraints', cA: true, critical: true },
    { name: 'keyUsage', keyCertSign: true, cRLSign: true, critical: true },
    { name: 'subjectKeyIdentifier' }
  ])
  cert.sign(keys.privateKey, md.sha256.create())
  return { key: pki.privateKeyToPem(keys.privateKey), cert: pki.certificateToPem(cert) }
}

function createServerCert (ca, hosts) {
  const caKey = pki.privateKeyFromPem(ca.key)
  const caCert = pki.certificateFromPem(ca.cert)
  const keys = pki.rsa.generateKeyPair(2048)
  const cert = pki.createCertificate()
  cert.publicKey = keys.publicKey
  cert.serialNumber = randomSerial()
  cert.validity.notBefore = new Date(Date.now() - 86400e3)
  // At most 825 days so iOS/Android accept it
  cert.validity.notAfter = new Date(Date.now() + 820 * 86400e3)
  cert.setSubject([{ name: 'commonName', value: 'Smart Safety Helmet Server' }])
  cert.setIssuer(caCert.subject.attributes)
  const altNames = hosts.map(h => /^\d+\.\d+\.\d+\.\d+$/.test(h) ? { type: 7, ip: h } : { type: 2, value: h })
  cert.setExtensions([
    { name: 'basicConstraints', cA: false },
    { name: 'keyUsage', digitalSignature: true, keyEncipherment: true, critical: true },
    { name: 'extKeyUsage', serverAuth: true },
    { name: 'subjectAltName', altNames }
  ])
  cert.sign(caKey, md.sha256.create())
  return { key: pki.privateKeyToPem(keys.privateKey), cert: pki.certificateToPem(cert) }
}

export function ensureCerts (dataDir, extraHosts = []) {
  const caPath = join(dataDir, 'ca.json')
  const srvPath = join(dataDir, 'server-cert.json')

  let ca
  if (existsSync(caPath)) {
    ca = JSON.parse(readFileSync(caPath, 'utf8'))
  } else {
    console.log('[cert] creating the local CA (one time only)...')
    ca = createCA()
    writeFileSync(caPath, JSON.stringify(ca))
  }

  const hosts = [...new Set(['localhost', '127.0.0.1', hostname(), ...localAddresses(), ...extraHosts])]
  let srv = existsSync(srvPath) ? JSON.parse(readFileSync(srvPath, 'utf8')) : null
  const covered = srv && hosts.every(h => srv.hosts.includes(h))
  if (!covered) {
    console.log('[cert] creating the server certificate for:', hosts.join(', '))
    srv = { ...createServerCert(ca, hosts), hosts }
    writeFileSync(srvPath, JSON.stringify(srv))
  }
  return { key: srv.key, cert: srv.cert, caCert: ca.cert, hosts }
}

// DER format (.crt) is easier to install on Android/iOS
export function caToDer (caPem) {
  const asn1 = pki.certificateToAsn1(pki.certificateFromPem(caPem))
  return Buffer.from(forge.asn1.toDer(asn1).getBytes(), 'binary')
}
