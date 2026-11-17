#pragma once

namespace ssh {

// Pulse the panel/touch reset lines (I/O expander) so every boot starts with a clean screen.
// Call first in app_main, before the display is started.
void panelHardwareReset();

} // namespace ssh
