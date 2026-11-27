// Hides the mouse cursor over the game while the DualSense is connected ([General] HideMouseCursor, default on).
#pragma once

namespace dsr1::cursor {

void install();     // once, early (DllMain): takes over the game's SetCursor import

}  // namespace dsr1::cursor
