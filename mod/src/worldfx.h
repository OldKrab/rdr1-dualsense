// Gunshots, explosions and lightning strikes as the game itself decides them: hooks on its bullet firing
// (RDR.exe+0x302A50, once per discharge of any gun of any actor), its explosion start (+0x329220, every explosion) and
// its lightning strike (+0x61CEB0, every strike). Research: rdr1-research/re/world_events.md. Reads only; the game's
// calls go on unchanged. Only on the exe build the research was done on (its offsets are that build's).
#pragma once

#include <cstdint>

namespace dsr1::worldfx {

struct Event {
    enum Kind { Shot, Blast, Lightning } kind;
    double time;          // now_s() when the game decided it
    float x, y, z;        // world position (Y up); lightning: the direction from the camera to the strike (unit)
    uint32_t owner;       // shot: the shooter's internal actor id (generation << 16 | index), 0 unknown
    int blast_type;       // blast: the definition's BlastType (0 undefined, 1 vertical large, 2 radial large,
                          //        3 gas cloud, 4 fire)
    float radius;         // blast: outer damage radius (m); shot: the gun's noise range (m)
    uintptr_t name;       // blast: the definition's name (char*, the game's static data), 0 none
};

// Call once from DllMain.
void install();

// The hooks are in place (false on another game version).
bool active();

// Events since the last call, oldest first; returns how many were written to out.
int take(Event* out, int max);

}  // namespace dsr1::worldfx
