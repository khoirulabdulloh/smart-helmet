// SQLite storage (built into Node.js >= 22.5, no native dependencies).
import { DatabaseSync } from 'node:sqlite'
import { join } from 'node:path'
import { DATA_DIR } from './config.js'

const db = new DatabaseSync(join(DATA_DIR, 'helmet.db'))
db.exec(`
  PRAGMA journal_mode = WAL;
  CREATE TABLE IF NOT EXISTS telemetry (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    helmet TEXT NOT NULL,
    ts INTEGER NOT NULL,
    data TEXT NOT NULL
  );
  CREATE INDEX IF NOT EXISTS idx_tel_helmet_ts ON telemetry(helmet, ts);

  CREATE TABLE IF NOT EXISTS alarm_log (
    id INTEGER PRIMARY KEY AUTOINCREMENT,
    helmet TEXT NOT NULL,
    ts INTEGER NOT NULL,
    code TEXT NOT NULL,
    severity TEXT,
    state TEXT NOT NULL,
    value REAL,
    lat REAL,
    lon REAL,
    actor TEXT
  );
  CREATE INDEX IF NOT EXISTS idx_alarm_ts ON alarm_log(ts);

  CREATE TABLE IF NOT EXISTS sessions (
    token TEXT PRIMARY KEY,
    role TEXT NOT NULL,
    helmet TEXT,
    expires INTEGER NOT NULL
  );

  CREATE TABLE IF NOT EXISTS push_subs (
    endpoint TEXT PRIMARY KEY,
    role TEXT NOT NULL,
    helmet TEXT,
    sub TEXT NOT NULL,
    created INTEGER NOT NULL
  );
`)

const q = {
  insTel: db.prepare('INSERT INTO telemetry (helmet, ts, data) VALUES (?, ?, ?)'),
  telHistory: db.prepare('SELECT ts, data FROM telemetry WHERE helmet = ? AND ts >= ? ORDER BY ts'),
  pruneTel: db.prepare('DELETE FROM telemetry WHERE ts < ?'),
  insAlarm: db.prepare(`INSERT INTO alarm_log (helmet, ts, code, severity, state, value, lat, lon, actor)
                        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)`),
  alarmsAll: db.prepare('SELECT * FROM alarm_log ORDER BY id DESC LIMIT ?'),
  alarmsHelmet: db.prepare('SELECT * FROM alarm_log WHERE helmet = ? ORDER BY id DESC LIMIT ?'),
  insSession: db.prepare('INSERT INTO sessions (token, role, helmet, expires) VALUES (?, ?, ?, ?)'),
  getSession: db.prepare('SELECT * FROM sessions WHERE token = ? AND expires > ?'),
  delSession: db.prepare('DELETE FROM sessions WHERE token = ?'),
  pruneSessions: db.prepare('DELETE FROM sessions WHERE expires <= ?'),
  upsertSub: db.prepare(`INSERT INTO push_subs (endpoint, role, helmet, sub, created) VALUES (?, ?, ?, ?, ?)
                         ON CONFLICT(endpoint) DO UPDATE SET role = excluded.role, helmet = excluded.helmet,
                         sub = excluded.sub`),
  subsFor: db.prepare("SELECT endpoint, sub FROM push_subs WHERE role = 'control' OR helmet = ?"),
  delSub: db.prepare('DELETE FROM push_subs WHERE endpoint = ?')
}

export const store = {
  addTelemetry: (helmet, ts, data) => q.insTel.run(helmet, ts, JSON.stringify(data)),
  telemetryHistory: (helmet, sinceMs) =>
    q.telHistory.all(helmet, sinceMs).map(r => ({ ts: r.ts, ...JSON.parse(r.data) })),
  pruneTelemetry: (beforeMs) => q.pruneTel.run(beforeMs),

  addAlarm: (e) => q.insAlarm.run(e.helmet, e.ts, e.code, e.severity ?? null, e.state,
    e.value ?? null, e.lat ?? null, e.lon ?? null, e.actor ?? null),
  alarms: (limit, helmet) => helmet ? q.alarmsHelmet.all(helmet, limit) : q.alarmsAll.all(limit),

  addSession: (token, role, helmet, expires) => q.insSession.run(token, role, helmet ?? null, expires),
  getSession: (token) => q.getSession.get(token, Date.now()),
  deleteSession: (token) => q.delSession.run(token),
  pruneSessions: () => q.pruneSessions.run(Date.now()),

  saveSub: (sub, role, helmet) =>
    q.upsertSub.run(sub.endpoint, role, helmet ?? null, JSON.stringify(sub), Date.now()),
  subsFor: (helmet) => q.subsFor.all(helmet).map(r => ({ endpoint: r.endpoint, sub: JSON.parse(r.sub) })),
  deleteSub: (endpoint) => q.delSub.run(endpoint)
}
