// The game's own footsteps and hoofbeats: a hook on audCreature::TriggerFootstep (RDR.exe+0xDECC60), the call the
// game makes when its per-foot contact check decides a foot or hoof has been planted (it then plays the step sound
// and the dust). Research: rdr1-research/re/footstep_event.md. Reads only; the game's call goes on unchanged.
#pragma once

#include <cstdint>

namespace dsr1::footsteps {

struct Step {
    double time;          // now_s() when the game decided the step
    uint32_t actor;       // script handle (GET_PLAYER_ACTOR / GET_MOUNT values)
    int foot;             // biped: 0 ball_l, 1 ball_r; hoofed: 0 toe_l, 1 toe_r (hind), 2 nail_l, 3 nail_r (front)
    int type;             // 0..3 = foot plant, by gait (walk .. fastest)
    int kind;             // the game's actor type (0 human, 1 horse)
    uint32_t material;    // the ground's physics material id (packed) under the actor
};

// Call once from DllMain.
void install();

// The hook is in place (false on another game version: the mod then reads steps from the skeleton).
bool active();

// Which actors to report (0 = none); set every script tick.
void watch(uint32_t player, uint32_t mount);

// Steps decided since the last call, oldest first; returns how many were written to out.
int take(Step* out, int max);

}  // namespace dsr1::footsteps
