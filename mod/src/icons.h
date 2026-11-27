// PlayStation button icons from Rockstar's own PS4 art, which ships with the PC game unused. Changes the running game
// in memory only (no game files are touched).
#pragma once

namespace dsr1::icons {

// Call once, as early as possible (DllMain): the game picks its prompt art when its UI starts.
void install();

// The game's input thread read our pad (XInputGetState hook): the first time, the game is switched to the controller.
void on_pad_read();

}  // namespace dsr1::icons
