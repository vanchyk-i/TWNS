#pragma once

namespace twns::sound_output {

/// Whether the sound goes to headphones: wired, Bluetooth (a loudspeaker too) or USB.
/// False for the console's own speakers and for the TV. The console is asked twice a second on a
/// thread of its own, so that a slow answer never holds the screen; the first call asks at once.
bool headphones();

}  // namespace twns::sound_output
