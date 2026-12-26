#pragma once

// Call once from setup(), after identity and all control services are ready.
// On failure the control firmware continues without a display.
bool displayServiceStart();
