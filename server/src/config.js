// Loads config.json (created from config.example.json on first run).
import { existsSync, readFileSync, copyFileSync, mkdirSync } from 'node:fs'
import { join, dirname } from 'node:path'
import { fileURLToPath } from 'node:url'

export const ROOT = join(dirname(fileURLToPath(import.meta.url)), '..')
export const DATA_DIR = join(ROOT, 'data')
mkdirSync(DATA_DIR, { recursive: true })

const configPath = join(ROOT, 'config.json')
if (!existsSync(configPath)) {
  copyFileSync(join(ROOT, 'config.example.json'), configPath)
  console.log('[config] config.json created from config.example.json - CHANGE the passwords before use!')
}

export const config = JSON.parse(readFileSync(configPath, 'utf8'))

export function helmetInfo (id) {
  const h = config.helmets[id]
  return h ? { id, name: h.name, worker: h.worker } : null
}
