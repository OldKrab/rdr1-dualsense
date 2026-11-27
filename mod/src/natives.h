// The RDR1 game functions the mod reads (hashes from TheRouletteBoi's rdr-nativedb-data / the ScriptHookRDR SDK).
// Read-only. Only call from the ScriptHook script thread.
#pragma once

#include "shv.h"

namespace dsr1::nat {

using namespace dsr1::shv;

inline Player GET_LOCAL_SLOT() { return invoke<int>(0xAD68A22Eull); }
inline Actor GET_PLAYER_ACTOR(Player p) { return invoke<int>(0xE8CFDD53ull, p); }
inline bool IS_PLAYER_CONTROLLABLE(Player p) { return invoke<int>(0x9613C2D0ull, p) != 0; }
inline int GET_PLAYER_ZOOM_STATE(Player p) { return invoke<int>(0xBC521A38ull, p); }
inline bool IS_PLAYER_DEADEYE(Actor a) { return invoke<int>(0x6148423Aull, a) != 0; }
inline float GET_PLAYER_DEADEYE_POINTS(Actor a) { return invoke<float>(0x86B5C9E1ull, a); }
inline bool IS_PLAYER_IN_COMBAT(Player p) { return invoke<int>(0x6576AD43ull, p) != 0; }

inline bool IS_ACTOR_VALID(Actor a) { return invoke<int>(0xBA6C3E92ull, a) != 0; }
inline bool IS_ACTOR_DEAD(Actor a) { return invoke<int>(0x0D798FFEull, a) != 0; }
inline float GET_ACTOR_HEALTH(Actor a) { return invoke<float>(0xF246F15Dull, a); }
inline float GET_ACTOR_MAX_HEALTH(Actor a) { return invoke<float>(0xB69A84AFull, a); }
inline int GET_LAST_HIT_TIME(Actor a) { return invoke<int>(0x3A207AF2ull, a); }
inline int GET_LAST_HIT_WEAPON(Actor a) { return invoke<int>(0x07B7AA6Bull, a); }
inline void GET_POSITION(Actor a, Vector3* v) { invoke<void>(0x99BD9D6Full, a, v); }
inline float GET_HEADING(Actor a) { return invoke<float>(0x42DE39F0ull, a); }
inline void GET_ACTOR_VELOCITY(Actor a, Vector3* v) { invoke<int>(0xAD6AF65Cull, a, v); }
inline bool IS_ACTOR_SHOOTING(Actor a) { return invoke<int>(0x4B441DC4ull, a) != 0; }
inline bool IS_ACTOR_RELOADING(Actor a) { return invoke<int>(0x39C518DBull, a) != 0; }
inline bool IS_ACTOR_IN_WATER(Actor a) { return invoke<int>(0x7D65D9C7ull, a) != 0; }
inline bool IS_ACTOR_JUMPING(Actor a) { return invoke<int>(0xDFF96719ull, a) != 0; }
inline bool IS_ACTOR_RAGDOLL(Actor a) { return invoke<int>(0x3918D335ull, a) != 0; }
inline bool IS_ACTOR_RIDING(Actor a) { return invoke<int>(0xA6BBE769ull, a) != 0; }
inline bool IS_ACTOR_RIDING_VEHICLE(Actor a) { return invoke<int>(0xDE19A1F9ull, a) != 0; }
inline bool IS_ACTOR_DRIVING_VEHICLE(Actor a) { return invoke<int>(0xDC99C124ull, a) != 0; }
inline bool IS_ACTOR_USING_COVER(Actor a) { return invoke<int>(0xD39C4A9Eull, a) != 0; }
inline Actor GET_MOUNT(Actor a) { return invoke<int>(0xDD31EC4Eull, a); }
inline int GET_VEHICLE(Actor a) { return invoke<int>(0xA0936EB6ull, a); }
inline int GET_VEHICLE_BUMP_COUNT(int v) { return invoke<int>(0x04CF7C3Eull, v); }
inline Actor GET_LASSO_TARGET(Actor a) { return invoke<int>(0xAA364907ull, a); }
inline bool IS_ACTOR_HOGTIED(Actor a) { return invoke<int>(0xA610DC79ull, a) != 0; }

inline int GET_WEAPON_IN_HAND(Actor a) { return invoke<int>(0xA4B2016Dull, a); }
inline const char* GET_WEAPON_ENUM_STRING_FROM_ENUM(int w) { return invoke<const char*>(0x6A9CFA2Aull, w); }
inline int GET_WEAPON_CATEGORY_FROM_ENUM(int w) { return invoke<int>(0xDB679ED9ull, w); }
inline float ACTOR_GET_WEAPON_AMMO(Actor a, int w) { return invoke<float>(0x43DEDFAEull, a, w); }

inline bool IS_GAME_PAUSED() { return invoke<int>(0x57246C02ull) != 0; }
inline bool HUD_IS_FADED() { return invoke<int>(0x4EFFFC06ull) != 0; }
inline bool CUTSCENE_PLAYING() { return invoke<int>(0xA61FA36Bull) != 0; }
inline bool IS_PLAYER_WEAPON_ZOOMED(Actor a) { return invoke<int>(0x0A842786ull, a) != 0; }
inline bool IS_ACTOR_ON_FOOT(Actor a) { return invoke<int>(0x63D6551Cull, a) != 0; }
inline int GET_ACTOR_GAIT_TYPE(Actor a) { return invoke<int>(0xAC232F6Eull, a); }
inline int GET_ACTOR_GROUND_MATERIAL(Actor a) { return invoke<int>(0x451A8EF2ull, a); }
inline bool GET_OBJECT_NAMED_BONE_POSITION(int obj, const char* bone, Vector3* out) { return invoke<int>(0x30516389ull, obj, bone, out) != 0; }
inline int GET_GAME_CAMERA() { return invoke<int>(0x6B7677BFull); }
inline void GET_CAMERA_POSITION(int cam, Vector3* v) { invoke<void>(0x4A65F0B7ull, cam, v); }
inline void GET_CAMERA_DIRECTION(int cam, Vector3* v) { invoke<void>(0xBBD1078Aull, cam, v); }
// A vector the game reads (not writes): its handlers take x, y, z packed (+0 +4 +8), unlike the vectors it fills in
// (Vector3, 8 bytes apart). 24 bytes, so the game's copy back of the vector after the call stays inside it.
struct InVec { float x, y, z, pad[3]; };
inline int TRANSFORM_WORLD_TO_SCREEN(InVec* p, float* sx, float* sy) { return invoke<int>(0xBB3CDF72ull, p, sx, sy); }
// test keys ([General] TestKeys=1): the game's own explosion, weather and lightning commands
inline void CREATE_EXPLOSION(InVec* pos, const char* name, Actor owner, InVec* velocity, int p4) { invoke<void>(0xE7023D23ull, pos, name, owner, velocity, p4); }
inline int MAKE_TIME_OF_DAY(int h, int m, int s) { return invoke<int>(0xC09EAB6Eull, h, m, s); }
inline void SET_WEATHER(int type, int transition) { invoke<void>(0x456D7F38ull, type, transition); }
inline void TRIGGER_LIGHTNING_SEQUENCE() { invoke<void>(0x9B390724ull); }
inline int GET_HOUR(int time_of_day) { return invoke<int>(0x2765C37Eull, time_of_day); }
// diagnostics
inline float GET_TIME_PLAYER_SHOT_CLOSE(Actor a) { return invoke<float>(0x7F454A92ull, a); }
inline int GET_LAST_HIT_ZONE(Actor a, int* out) { return invoke<int>(0x855F9A3Bull, a, out); }
inline int GET_LAST_HIT_FLAGS(Actor a) { return invoke<int>(0x08308EBAull, a); }
inline int GET_NUM_KILLS_LAST_DEADEYE() { return invoke<int>(0xBBF4F7E4ull); }
inline int GET_AMMO_ENUM(int w) { return invoke<int>(0xD3E16075ull, w); }
inline float ACTOR_GET_INV_AMMO(Actor a, int ammo, bool p2) { return invoke<float>(0xE224AC6Full, a, ammo, int(p2)); }
inline float GET_WEAPON_MAX_AMMO(int w) { return invoke<float>(0xA677B204ull, w); }
inline bool IS_ACTOR_RIDING_AND_IN_SADDLE(Actor a) { return invoke<int>(0xF270EAC1ull, a) != 0; }
inline bool IS_ACTOR_BLINDFIRING(Actor a) { return invoke<int>(0x6396ABB7ull, a) != 0; }
inline bool IS_ACTOR_CROUCHING(Actor a) { return invoke<int>(0xF6BF4242ull, a) != 0; }
inline bool IS_ACTOR_DRUNK(Actor a) { return invoke<int>(0xFF07D58Cull, a) != 0; }
inline bool IS_ACTOR_HANDSUP(Actor a) { return invoke<int>(0xA5A24484ull, a) != 0; }
inline bool IS_ACTOR_IN_HOGTIE(Actor a) { return invoke<int>(0xB24ADC7Cull, a) != 0; }
inline bool FIRE_IS_ACTOR_ON_FIRE(Actor a) { return invoke<int>(0x30C4CA99ull, a) != 0; }
inline bool IS_ACTOR_ON_BOAT(Actor a) { return invoke<int>(0x9EE8AB59ull, a) != 0; }
inline bool IS_ACTOR_ON_TRAIN(Actor a) { return invoke<int>(0xD36E2D54ull, a, 0) != 0; }
inline bool IS_PLAYER_USING_COVER(Actor a) { return invoke<int>(0x724A2931ull, a) != 0; }
inline int GET_ACTOR_HOGTIE_STATE(Actor a) { return invoke<int>(0xF45D9723ull, a); }
inline bool IS_ACTOR_INSIDE_VEHICLE(Actor a) { return invoke<int>(0x12325AE7ull, a) != 0; }
inline int GET_ACTOR_MOST_RECENT_VEHICLE(Actor a) { return invoke<int>(0x58745E4Bull, a); }
inline bool IS_ACTOR_JACKING_VEHICLE(Actor a) { return invoke<int>(0x1BA90C92ull, a) != 0; }
inline int GET_ATTACHED_HOGTIE_VICTIM(Actor a) { return invoke<int>(0xF68C926Full, a); }
inline Actor GET_ACTORS_HORSE(Actor a) { return invoke<int>(0x8DDE894Full, a); }
inline Actor GET_MOST_RECENT_MOUNT(Actor a) { return invoke<int>(0x708E450Full, a); }
inline float HORSE_GET_CURR_FRESHNESS(Actor m) { return invoke<float>(0xB8665D8Aull, m); }
inline float GET_ACTOR_MAX_FRESHNESS(Actor m) { return invoke<float>(0xF1D2A13Eull, m); }
inline void GET_OBJECT_ORIENTATION(int obj, Vector3* v) { invoke<int>(0x27B7D6D6ull, obj, v); }   // degrees: x pitch
inline bool IS_ACTOR_IN_ROOM(Actor a) { return invoke<int>(0x22558E3Full, a) != 0; }
inline Actor GET_ACTOR_MELEE_TARGETED_BY(Actor a) { return invoke<int>(0x02365961ull, a); }   // my melee target
inline float GET_LAST_ATTACK_TIME(Actor a) { return invoke<float>(0x69FA5315ull, a); }
inline Actor GET_LAST_ATTACK_TARGET(Actor a) { return invoke<int>(0xEB40C2FCull, a); }
inline bool GET_ACTOR_INCAPACITATED(Actor a) { return invoke<int>(0xEE4E2461ull, a) != 0; }
inline int GET_CURRENT_GRINGO(Actor a) { return invoke<int>(0x5D9DB7A5ull, a); }   // the interactive object in use
inline bool UI_ISACTIVE(const char* layer) { return invoke<int>(0xB1FDB70Dull, layer) != 0; }
inline bool UI_ISFOCUSED(const char* layer) { return invoke<int>(0x6F2509E8ull, layer) != 0; }
inline int GET_TARGET_ACTOR() { return invoke<int>(0x0EF7427Bull); }
inline int UI_IS_SHOWING_DIALOG() { return invoke<int>(0xC64DF45Dull); }

inline int GET_WEATHER() { return invoke<int>(0xEA026ED9ull); }
inline int GET_TIME_OF_DAY() { return invoke<int>(0x4E1DE7A5ull); }
inline float GET_CURRENT_GAME_TIME() { return invoke<float>(0x5842B9D1ull); }

}  // namespace dsr1::nat
