// Alarm texts. Used by the server (push notifications) and the browser.
export const ALARMS = {
  FALL_DETECTED:          { label: 'Fall detected',             advice: 'Check on the worker at their location now.' },
  IMPACT:                 { label: 'Hard impact on helmet',     advice: 'Contact the worker and confirm they are OK.' },
  SOS:                    { label: 'SOS from worker',           advice: 'The worker is asking for help. Send a team.' },
  GAS_WARNING:            { label: 'Gas/smoke: warning',        advice: 'Gas level rising. Ask the worker to move away.' },
  GAS_DANGER:             { label: 'Gas/smoke: DANGER',         advice: 'Evacuate the area immediately.' },
  HEAT_STRESS:            { label: 'Heat stress',               advice: 'Have the worker rest in the shade and drink water.' },
  HR_ABNORMAL:            { label: 'Abnormal heart rate',       advice: 'Ask the worker to stop and sit down; monitor them.' },
  SPO2_LOW:               { label: 'Low blood oxygen',          advice: 'Move the worker to fresh air; prepare first aid.' },
  WRIST_DISCONNECTED:     { label: 'Watch disconnected',        advice: 'Vital signs are not available.' },
  BATTERY_LOW:            { label: 'Helmet battery low',        advice: 'Charge the helmet after the shift.' },
  BATTERY_CRITICAL:       { label: 'Helmet battery critical',   advice: 'The helmet will shut down soon. Charge it now.' },
  WRIST_BATTERY_LOW:      { label: 'Watch battery low',         advice: 'Charge the watch after the shift.' },
  WRIST_BATTERY_CRITICAL: { label: 'Watch battery critical',    advice: 'The watch will shut down soon.' }
}

export const SEVERITY = {
  critical: { label: 'Critical', rank: 3 },
  high:     { label: 'High', rank: 2 },
  medium:   { label: 'Medium', rank: 1 },
  low:      { label: 'Low', rank: 0 }
}

export const STATE_LABEL = {
  pending: 'Awaiting confirmation',
  active: 'Active',
  cleared: 'Cleared',
  ack: 'Acknowledged'
}

export function alarmLabel (code) {
  return ALARMS[code]?.label ?? code
}

export function alarmText (code, value) {
  switch (code) {
    case 'FALL_DETECTED':
    case 'IMPACT': return value ? `${Number(value).toFixed(1)} g` : ''
    case 'HEAT_STRESS': return value ? `Heat index ${Number(value).toFixed(1)} °C` : ''
    case 'HR_ABNORMAL': return value ? `${Math.round(value)} BPM` : ''
    case 'SPO2_LOW': return value ? `SpO2 ${Math.round(value)} %` : ''
    case 'GAS_WARNING':
    case 'GAS_DANGER': return value ? `Rs/R0 ratio ${Number(value).toFixed(2)}` : ''
    case 'BATTERY_LOW':
    case 'BATTERY_CRITICAL':
    case 'WRIST_BATTERY_LOW':
    case 'WRIST_BATTERY_CRITICAL': return value ? `${Math.round(value)} %` : ''
    default: return ''
  }
}
