// =============================================================================
//  Alarm sound on the watch speaker (ES8311 via the Waveshare bsp_extra codec).
//  The codec is opened once at boot by Waveshare's main.cpp; this module only
//  writes short beep patterns to it from its own small task.
// =============================================================================
#pragma once
#include "ssh_protocol.h"

namespace ssh {

// Start repeating the beep pattern for this severity. CRITICAL/HIGH repeat until
// soundStop() (or a 15 s safety limit); MEDIUM/LOW play once.
void soundStart(Severity severity);
void soundStop();

} // namespace ssh
