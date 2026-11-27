// Game state for Red Dead Redemption (PC), read every frame on the ScriptHookRDR script thread and published as a
// snapshot for the controller thread. Read-only towards the game.
#include "world.h"

#include "config.h"
#include "footsteps.h"
#include "worldfx.h"
#include "log.h"
#include "natives.h"

#include <cmath>

namespace dsr1 {

namespace {

// RDR1 weapon enum (GET_WEAPON_IN_HAND) -> its trigger profile (weapons.json, generated from the game's weapon data by
// tools/weapons/make_weapons.py) and its group
struct WeaponMap { const char* profile; const char* group; };
const WeaponMap kWeapons[] = {
    {"RDR1_PISTOL_Volcanic", "GROUP_PISTOL"},               // 0  Volcanic
    {"RDR1_PISTOL_SemiAuto", "GROUP_PISTOL"},               // 1  Semi-Auto
    {"RDR1_PISTOL_HighPower", "GROUP_PISTOL"},              // 2  High Power
    {"RDR1_PISTOL_Mauser", "GROUP_PISTOL"},                 // 3  Mauser
    {"RDR1_REVOLVER_Cattleman", "GROUP_REVOLVER"},          // 4  Cattleman
    {"RDR1_REVOLVER_Schofield", "GROUP_REVOLVER"},          // 5  Schofield
    {"RDR1_REVOLVER_DoubleAction", "GROUP_REVOLVER"},       // 6  Double-Action
    {"RDR1_REVOLVER_LeMat", "GROUP_REVOLVER"},              // 7  LeMat
    {"RDR1_REPEATER_Carbine", "GROUP_REPEATER"},            // 8  Carbine
    {"RDR1_REPEATER_Winchester", "GROUP_REPEATER"},         // 9  Winchester
    {"RDR1_REPEATER_Henry", "GROUP_REPEATER"},              // 10 Henry
    {"RDR1_REPEATER_Evans", "GROUP_REPEATER"},              // 11 Evans
    {"RDR1_RIFLE_Springfield", "GROUP_RIFLE"},              // 12 Springfield
    {"RDR1_RIFLE_BoltAction", "GROUP_RIFLE"},               // 13 Bolt Action
    {"RDR1_RIFLE_Buffalo", "GROUP_RIFLE"},                  // 14 Buffalo (single shot)
    {"RDR1_SHOTGUN_SawedOff", "GROUP_SHOTGUN"},             // 15 Sawed-Off
    {"RDR1_SHOTGUN_DoubleBarrel", "GROUP_SHOTGUN"},         // 16 Double-Barrel
    {"RDR1_SHOTGUN_PumpAction", "GROUP_SHOTGUN"},           // 17 Pump-Action
    {"RDR1_SHOTGUN_SemiAuto", "GROUP_SHOTGUN"},             // 18 Semi-Auto shotgun
    {"RDR1_SNIPERRIFLE_RollingBlock", "GROUP_SNIPER"},      // 19 Rolling Block
    {"RDR1_SNIPERRIFLE_Carcano", "GROUP_SNIPER"},           // 20 Carcano
    {"RDR1_LASSO_lasso", "GROUP_LASSO"},                    // 21 Lasso
    {"RDR1_MELEE_Knife", "GROUP_MELEE"},                    // 22 Knife
    {"RDR1_THROWN_FireBottle", "GROUP_THROWN"},             // 23 Fire Bottle
    {"RDR1_THROWN_Dynamite", "GROUP_THROWN"},               // 24 Dynamite
    {"RDR1_THROWN_ThrowingKnife", "GROUP_THROWN"},          // 25 Throwing Knives
    {"RDR1_TURRET_Gatling", "GROUP_HEAVY"},                 // 26 Gatling
    {"RDR1_TURRET_Browning", "GROUP_HEAVY"},                // 27 Browning
    {"RDR1_DEFAULT_Cannon", "GROUP_HEAVY"},                 // 28 Cannon
    {"RDR1_THROWN_Tomahawk", "GROUP_THROWN"},               // 29 Tomahawk
    {"RDR1_BOW_Shortbow", "GROUP_BOW"},                     // 30 Bow (Undead Nightmare)
    {"RDR1_RIFLE_Antitank", "GROUP_RIFLE"},                 // 31 Explosive Rifle
    {nullptr, nullptr},                                     // 32 zombie spit
    {"RDR1_MELEE_TORCH", "GROUP_MELEE"},                    // 33 Torch
    {"RDR1_SHOTGUN_Blunderbuss", "GROUP_SHOTGUN"},          // 34 Blunderbuss
    {"RDR1_THROWN_HolyWater", "GROUP_THROWN"},              // 35 Holy Water
    {"RDR1_THROWN_ZombieBait", "GROUP_THROWN"},             // 36 Zombie Bait
    {"RDR1_THROWN_ZombieBoomBait", "GROUP_THROWN"},         // 37 Zombie Boom Bait
};

// The ground under a step: the game's surface materials (low 8 bits of the packed ground material id), each with the
// footstep sound group the game plays on it, and the feel that group gets (tools/surfaces/make_surface_table.py).
struct Surface { const char* material; const char* sound_group; const char* feel; };
const Surface kSurfaces[] = {
#include "rdr1_surfaces.inc"
};
const Surface& surface_of(uint32_t packed_material) {
    const uint32_t i = packed_material & 0xFF;
    return i < std::size(kSurfaces) ? kSurfaces[i] : kSurfaces[0];
}

// ---- what the game keeps in memory (rdr1-research/re/snapshot_sources.md) ----
// The addresses are those of the exe build they were read from; any other build reads nothing from them.
constexpr uint32_t kBuildStamp = 0x673783F3;      // RDR.exe PE time stamp
constexpr uintptr_t kScriptPool = 0x2C45808;      // script handles: 16-byte entries {object, u16 generation}
constexpr uintptr_t kActorPool = 0x2C457F8;       // the game's own actor objects, same layout
constexpr uintptr_t kWeatherMgr = 0x2AC5148;      // -> +0xB8 float[23]: how much of each weather type is in the sky
constexpr uintptr_t kRainOverride = 0x22E5800;    // SET_RAIN_AMOUNT by a script, -1 none
uintptr_t g_base = 0;

bool build_known() {
    static int known = -1;
    if (known < 0) {
        auto* b = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(b + reinterpret_cast<IMAGE_DOS_HEADER*>(b)->e_lfanew);
        g_base = uintptr_t(b);
        known = nt->FileHeader.TimeDateStamp == kBuildStamp ? 1 : 0;
        if (known) LOGI("game memory: known build - water, bushes, lock-on, Dead Eye marks and rain read from the game");
        else LOGI("game memory: unknown game build (0x%08lX) - water, bushes, lock-on, Dead Eye marks and rain amount not read",
                  (unsigned long)nt->FileHeader.TimeDateStamp);
    }
    return known == 1;
}

// a read that fails instead of crashing when the address is not there
template <typename T> bool rd(uintptr_t a, T& v) {
    SIZE_T got = 0;
    return a > 0x10000 && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(a), &v, sizeof(T), &got) &&
           got == sizeof(T);
}

uintptr_t pool_obj(uintptr_t pool_rva, uint32_t id) {   // id: generation << 16 | index
    uintptr_t pool = 0, obj = 0;
    uint16_t gen = 0;
    if (!rd(g_base + pool_rva, pool) || !pool) return 0;
    const uintptr_t e = pool + uintptr_t(id & 0xFFFF) * 16;
    return rd(e, obj) && rd(e + 8, gen) && gen == uint16_t(id >> 16) ? obj : 0;
}

// The game's actor object behind a script handle (as its footstep code sees it: +0x88 ground and water, +0xB0 actor
// info, +0xB8 targeting), checked by the handle it stores back at +0x188.
uintptr_t actor_object(uint32_t h) {
    if (!h || !build_known()) return 0;
    const uintptr_t so = pool_obj(kScriptPool, h);
    uint8_t type = 0;
    uint32_t guid = 0, back = 0;
    if (!so || !rd(so + 0x2C, type) || type != 0xF || !rd(so + 0xB0, guid)) return 0;
    const uintptr_t x = pool_obj(kActorPool, guid);
    return x && rd(x + 0x188, back) && back == h ? x : 0;
}

// how deep in water: the game's water depth over the body height, while it has the actor in water
float wade_of(uintptr_t x) {
    uintptr_t g = 0;
    uint8_t flags = 0;
    float depth = 0, height = 0;
    if (!x || !rd(x + 0x88, g) || !rd(g + 0x85D, flags) || !(flags & 0x20)) return 0;
    if (!rd(g + 0x824, depth) || !rd(g + 0xB24, height) || !std::isfinite(depth) || !(height > 0.1f)) return 0;
    return clampv(depth / height, 0.0f, 1.0f);
}

bool in_bush(uintptr_t x) {   // the bush bit the game's bush rustle sound uses
    uintptr_t ai = 0;
    uint8_t b = 0;
    return x && rd(x + 0xB0, ai) && rd(ai + 0xA20, b) && (b & 1);
}

int list_count(uintptr_t head) {   // nodes {entry*, next}
    int n = 0;
    for (uintptr_t node = head; node && n < 64; ++n)
        if (!rd(node + 8, node)) break;
    return n;
}

// script globals (Rockstar's scripts' own variables): dword index; ScriptHookRDR points odd ones 4 bytes early
template <typename T> T global(int idx) {
    T v{};
    uint64_t* p = shv_getGlobalPtr(idx);
    return p && rd(uintptr_t(p) + ((idx & 1) ? 4 : 0), v) ? v : T{};
}
constexpr int kGlobalWanted = 6646;        // SET_PLAYER_WANTED: 1 while the law is after you
constexpr int kGlobalLawRegion = 40002;    // the region whose law it is, 0..2
constexpr int kGlobalBounty = 40062;       // int[3]: the bounty in each region, whole dollars (+2 per element)
constexpr int kGlobalHonor = 54090;        // stat 1, honor (float)

// the script name of the interactive object the player uses (its script info: +0x70)
std::string gringo_script(int gringo) {
    uintptr_t so = gringo ? pool_obj(kScriptPool, uint32_t(gringo)) : 0, inst = 0, info = 0;
    char name[96] = {};
    if (!so || !rd(so + 0xB0, inst) || !rd(inst + 0x20, info) || !rd(info + 0x70, name)) return {};
    auto text = [&] {
        name[sizeof(name) - 1] = 0;
        for (const char* c = name; *c; ++c)
            if (*c < 0x20 || *c > 0x7E) return false;
        return name[0] != 0;
    };
    if (!text()) {   // a pointer to the name rather than the name
        uintptr_t at = 0;
        std::memcpy(&at, name, sizeof(at));
        if (!rd(at, name) || !text()) return {};
    }
    return name;
}

bool is_gun(int w) { return (w >= 0 && w <= 20) || w == 31 || w == 34 || (w >= 26 && w <= 28); }

float len2(float x, float y) { return std::sqrt(x * x + y * y); }

}  // namespace

float World::pan_to(float x, float y, float cam_heading, float px, float py) const {
    float dx = x - px, dy = y - py;
    float d = len2(dx, dy);
    if (d < 0.01f) return 0;
    float h = cam_heading * 3.14159265f / 180.0f;
    float rx = std::cos(h), ry = std::sin(h);        // the camera's right
    return clampv((dx * rx + dy * ry) / d, -1.0f, 1.0f);
}

// The camera's forward and right on the ground. Right is (-fz, fx) or (fz, -fx) - which one, the game's own screen
// says (checked once): a point to that side ahead of the camera lands right of the screen centre.
void World::camera_axes(double now, float& fx, float& fz, float& rx, float& rz) {
    using namespace nat;
    const int cam = GET_GAME_CAMERA();
    Vector3 cp{}, cd{};
    GET_CAMERA_POSITION(cam, &cp);
    GET_CAMERA_DIRECTION(cam, &cd);
    const float fl = len2(cd.x, cd.z);
    fx = fl > 0.01f ? cd.x / fl : 0.0f;
    fz = fl > 0.01f ? cd.z / fl : 1.0f;
    if (cam_hand_ == 0 && now >= cam_hand_t_ && fl > 0.01f) {
        cam_hand_t_ = now + 1.0;
        InVec a{}, b{};
        a.x = cp.x + fx * 10 - fz * 3; a.y = cp.y; a.z = cp.z + fz * 10 + fx * 3;
        b.x = cp.x + fx * 10 + fz * 3; b.y = cp.y; b.z = cp.z + fz * 10 - fx * 3;
        float ax = -9, ay = -9, bx = -9, by = -9;
        const int ra = TRANSFORM_WORLD_TO_SCREEN(&a, &ax, &ay), rb = TRANSFORM_WORLD_TO_SCREEN(&b, &bx, &by);
        if (std::isfinite(ax) && std::isfinite(bx) && ax != -9 && bx != -9 && std::fabs(ax - bx) > 0.02f) {
            cam_hand_ = ax > bx ? 1 : -1;
            LOGI("world events: the camera's right is %s (screen x %.2f / %.2f)", cam_hand_ > 0 ? "(-fz, fx)" : "(fz, -fx)", ax, bx);
        } else if (cam_hand_tries_++ < 5) {
            LOGI("world events: camera side not found yet (screen %d %.2f,%.2f / %d %.2f,%.2f, camera dir %.2f %.2f %.2f)",
                 ra, ax, ay, rb, bx, by, cd.x, cd.y, cd.z);
        }
    }
    rx = cam_hand_ >= 0 ? -fz : fz;
    rz = cam_hand_ >= 0 ? fx : -fx;
}

// Test keys ([General] TestKeys=1 - not in the default file): the game's own commands set off what a player early in
// the story has not got yet. F8: an explosion near John, in turn dynamite 10 m left, a fire bottle 15 m right,
// dynamite 40 m ahead, a cannonball 80 m behind (all outside their damage radius). F11: a storm and a lightning
// strike; Shift+F11: clear weather.
void World::test_keys(int me, double now) {
    using namespace nat;
    if (now >= test_keys_t_) {
        test_keys_t_ = now + 1.0;
        test_keys_ = config().flag("General", "TestKeys", false);
        trace_feet_ = config().flag("General", "TraceFeet", false);
    }
    if (!test_keys_) return;
    const bool f10 = (GetAsyncKeyState(VK_F8) & 0x8000) != 0, f11 = (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
    const bool f10_hit = f10 && !f10_was_, f11_hit = f11 && !f11_was_;
    f10_was_ = f10;
    f11_was_ = f11;
    if (f10_hit) {
        float fx = 0, fz = 1, rx = 1, rz = 0;
        camera_axes(now, fx, fz, rx, rz);
        struct Blast { const char* name; float right, ahead; const char* where; };
        const Blast k[] = {{"DynamiteExplosion", -10, 0, "dynamite 10 m left"},
                           {"FireBottleExplosion", 15, 0, "fire bottle 15 m right"},
                           {"DynamiteExplosion", 0, 40, "dynamite 40 m ahead"},
                           {"CannonballExplosion", 0, -80, "cannonball 80 m behind"}};
        const Blast& t = k[test_blast_++ % 4];
        Vector3 p{};
        GET_POSITION(me, &p);
        InVec at{}, vel{};
        at.x = p.x + rx * t.right + fx * t.ahead;
        at.y = p.y;
        at.z = p.z + rz * t.right + fz * t.ahead;
        CREATE_EXPLOSION(&at, t.name, -1, &vel, 1);   // -1: nobody's (not John's - no crime)
        LOGI("test: %s", t.where);
    }
    if (f11_hit) {
        const bool shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;
        SET_WEATHER(shift ? 1 : 4, MAKE_TIME_OF_DAY(0, 0, 0));
        if (!shift) TRIGGER_LIGHTNING_SEQUENCE();
        LOGI("test: %s", shift ? "clear weather" : "storm and a lightning strike");
    }
}

void World::tick() {
    using namespace nat;
    const double now = now_s();
    frame_time_ = last_tick_ > 0 ? float(now - last_tick_) : 0.0f;
    const float dt = clampv(frame_time_, 0.0f, 0.1f);
    last_tick_ = now;

    GameSnapshot s;
    s.time = now;
    std::vector<WorldEvent> ev;

    const Player pl = GET_LOCAL_SLOT();
    const Actor me = GET_PLAYER_ACTOR(pl);
    if (me == 0 || !IS_ACTOR_VALID(me)) {
        honor_ok_ = false;          // a new game / save: its honor is the start, not a change
        last_attack_t_ = -1;
        std::lock_guard<std::mutex> l(mu_);
        snap_ = s;
        return;
    }
    s.valid = true;
    const bool paused = IS_GAME_PAUSED();
    const bool faded = HUD_IS_FADED();
    const bool cut = CUTSCENE_PLAYING();
    const bool control = IS_PLAYER_CONTROLLABLE(pl);
    s.halted = paused || faded;
    s.menu = paused;
    s.cutscene = !s.halted && (cut || !control);
    s.blocked = s.halted || s.cutscene;

    // weapon
    const int w = GET_WEAPON_IN_HAND(me);
    if (w != weapon_enum_) {
        const char* nm = (w >= 0) ? GET_WEAPON_ENUM_STRING_FROM_ENUM(w) : nullptr;
        LOGI("weapon in hand: %d (%s)", w, nm ? nm : "-");
        weapon_enum_ = w;
        last_ammo_ = -1;
    }
    const WeaponMap* wm = (w >= 0 && w < int(std::size(kWeapons)) && kWeapons[w].profile) ? &kWeapons[w] : nullptr;
    if (wm) {
        s.weapon = joaat(wm->profile);
        s.group = joaat(wm->group);
        s.weapon_index = w;
        s.armed = is_gun(w) || w == 30;
        s.attach_point = 0;
    } else {
        s.weapon = joaat("WEAPON_UNARMED");
        s.group = joaat("GROUP_UNARMED");
    }
    s.reloading = IS_ACTOR_RELOADING(me);
    s.shooting = IS_ACTOR_SHOOTING(me);
    const int zoom = GET_PLAYER_ZOOM_STATE(pl);
    s.aiming = IS_PLAYER_WEAPON_ZOOMED(me);
    s.dead_eye = IS_PLAYER_DEADEYE(me);
    if (wm && s.armed) {
        float ammo = ACTOR_GET_WEAPON_AMMO(me, w);
        if (last_ammo_ >= 0 && ammo < last_ammo_ && !s.reloading) shot_t_ = now;
        last_ammo_ = ammo;
        if (ammo >= 0 && ammo < 200) s.clip = int(ammo);           // rounds loaded (verified: 2..6 of 6 while reloading)
        const float cap = GET_WEAPON_MAX_AMMO(w);                   // the gun's own clip / cylinder size
        if (cap >= 1 && cap < 200) s.clip_max = int(cap);
    }
    if (now - shot_t_ < 0.1) s.shooting = true;

    // health and hits
    float hp = GET_ACTOR_HEALTH(me), hmax = GET_ACTOR_MAX_HEALTH(me);
    s.health_core = hmax > 0 ? clampv(int(std::lround(hp * 100 / hmax)), 0, 100) : 100;
    int hit_t = GET_LAST_HIT_TIME(me);
    if (last_health_ >= 0 && hp < last_health_ - 0.5f && !s.halted) {
        const bool new_hit = hit_t != last_hit_time_;
        float drop = (last_health_ - hp) / std::max(1.0f, hmax);
        if (new_hit) {
            int hw = GET_LAST_HIT_WEAPON(me);
            std::string cause = (hw >= 0 && hw <= 20) ? "bullet" : hw == 22 || hw == 33 ? "melee" : hw < 0 ? "melee" : "bullet";
            ev.push_back({WorldEvent::Damage, 0.0f, clampv(0.4f + drop * 3, 0.3f, 1.0f), cause});
            LOGD("hit: -%.1f health, weapon %d (%s)", last_health_ - hp, hw, cause.c_str());
        }
    }
    last_health_ = hp;
    last_hit_time_ = hit_t;

    // moving: on foot, on a horse, in a wagon or a train
    Vector3 vel{};
    GET_ACTOR_VELOCITY(me, &vel);
    s.speed = up_axis_ == 1 ? len2(vel.x, vel.z) : up_axis_ == 0 ? len2(vel.y, vel.z) : len2(vel.x, vel.y);
    const Actor mount = GET_MOUNT(me);
    s.on_mount = mount != 0 && IS_ACTOR_VALID(mount) && IS_ACTOR_RIDING(me);
    if (s.on_mount) {
        Vector3 mv{};
        GET_ACTOR_VELOCITY(mount, &mv);
        s.mount_speed = up_axis_ == 1 ? len2(mv.x, mv.z) : up_axis_ == 0 ? len2(mv.y, mv.z) : len2(mv.x, mv.y);
    }
    s.in_vehicle = IS_ACTOR_RIDING_VEHICLE(me) || IS_ACTOR_DRIVING_VEHICLE(me);
    s.swimming = false;   // John can't swim (deep water drowns him): in water he wades (s.wade)
    if (!s.blocked) {
        if (s.on_mount && !was_mounted_) ev.push_back({WorldEvent::Horse, 0, 1, "mount"});
        if (!s.on_mount && was_mounted_) ev.push_back({WorldEvent::Horse, 0, 1, "dismount"});
    }
    was_mounted_ = s.on_mount;
    if (s.in_vehicle) {
        int v = GET_VEHICLE(me);
        int bumps = v ? GET_VEHICLE_BUMP_COUNT(v) : -1;
        if (last_bumps_ >= 0 && bumps > last_bumps_ && !s.blocked)
            ev.push_back({WorldEvent::Land, 0, 0.6f, "dirt"});
        last_bumps_ = bumps;
    } else {
        last_bumps_ = -1;
    }
    const bool jumping = IS_ACTOR_JUMPING(me);
    if (was_jumping_ && !jumping && !s.on_mount && !s.swimming && !s.blocked) ev.push_back({WorldEvent::Land, 0, 0.7f, "dirt"});
    was_jumping_ = jumping;

    const bool on_foot = IS_ACTOR_ON_FOOT(me) && !s.on_mount && !s.in_vehicle && !s.swimming;
    // the game's own steps since the last tick (footsteps.cpp), for the player and the horse being ridden
    footsteps::watch(uint32_t(me), s.on_mount ? uint32_t(mount) : 0);
    footsteps::Step st[64];
    int nst = 0;
    for (int n = footsteps::take(st, 64), k = 0; k < n; ++k)
        if (now - st[k].time < 0.25) st[nst++] = st[k];
    if (!s.halted) feet(me, s.speed, now, dt, on_foot, st, nst, ev);
    if (!s.halted) hooves(s.on_mount ? mount : 0, s.mount_speed, now, dt, st, nst, ev);

    // --- what the game keeps for the player and the horse in memory (known exe build only) ---
    const uintptr_t me_x = actor_object(uint32_t(me));
    const uintptr_t mount_x = s.on_mount ? actor_object(uint32_t(mount)) : 0;
    if (!s.on_mount && !s.in_vehicle) s.wade = wade_of(me_x);
    s.horse_wade = wade_of(mount_x);
    s.foliage = in_bush(me_x);
    s.horse_foliage = in_bush(mount_x);
    uintptr_t aim = 0, marks = 0;
    int lock = 0;
    if (me_x && rd(me_x + 0xB8, aim)) {
        rd(aim + 0x5818, lock);                              // the aim assist: 0 none, 1 acquiring, 2 locked
        rd(aim + 0x6050, marks);                             // the targets painted in Dead Eye
    }
    s.lock_on = s.aiming && lock == 2;
    s.free_aim = s.aiming && !s.lock_on;
    s.deadeye_marks = s.dead_eye ? list_count(marks) : 0;

    // --- the horse: its stamina (freshness 0..1) and pitch (rearing) ---
    if (s.on_mount) {
        const float fresh = HORSE_GET_CURR_FRESHNESS(mount);
        if (fresh >= 0 && fresh <= 1.01f) s.mount_stamina = clampv(int(std::lround(fresh * 100)), 0, 100);
        Vector3 o{};
        GET_OBJECT_ORIENTATION(mount, &o);
        s.mount_pitch = std::isfinite(o.x) ? (o.x > 180 ? o.x - 360 : o.x) : 0;
    }
    s.in_train = IS_ACTOR_ON_TRAIN(me);
    s.in_boat = IS_ACTOR_ON_BOAT(me);
    const Actor victim = GET_ATTACHED_HOGTIE_VICTIM(me);   // a hogtied person on the shoulder
    s.carrying = victim != 0 && IS_ACTOR_VALID(victim);
    s.indoors = IS_ACTOR_IN_ROOM(me);
    s.tremor = IS_ACTOR_DRUNK(me) ? 1.0f : 0.0f;           // the game keeps drunk as yes / no only
    s.lantern = w == 33;                                    // the torch (Undead Nightmare); no carried lantern otherwise

    // --- weapon wheel: open, and which part of it is highlighted ---
    s.wheel = UI_ISACTIVE("RadialWeaponQuickPick");
    if (s.wheel) {
        static const char* const kRadial[] = {"Melee_Radial", "Thrown_Radial", "Longarm_Radial", "Shotgun_Radial",
                                              "Pistol_Radial", "Sniper_Radial", "Lasso_Radial", "Fist_Radial"};
        for (const char* r : kRadial)
            if (UI_ISFOCUSED(r)) {
                s.wheel_item = joaat(r);
                break;
            }
    }

    // --- melee: the target in reach, every blow the game lands, and the ones that put the target down ---
    const Actor mt = GET_ACTOR_MELEE_TARGETED_BY(me);
    Vector3 my_pos{};
    GET_POSITION(me, &my_pos);
    auto dist_to = [&](Actor a) {
        Vector3 p{};
        GET_POSITION(a, &p);
        return std::sqrt((p.x - my_pos.x) * (p.x - my_pos.x) + (p.y - my_pos.y) * (p.y - my_pos.y) +
                         (p.z - my_pos.z) * (p.z - my_pos.z));
    };
    s.melee_target_near = mt != 0 && IS_ACTOR_VALID(mt) && dist_to(mt) < 2.6f;
    const float attack_t = GET_LAST_ATTACK_TIME(me);
    const bool melee_hand = w < 0 || w == 22 || w == 33;
    if (last_attack_t_ >= 0 && attack_t != last_attack_t_ && melee_hand) {
        const Actor t = GET_LAST_ATTACK_TARGET(me);
        if (t != 0 && IS_ACTOR_VALID(t) && dist_to(t) < 3.0f) {
            ++melee_hits_;
            const bool down = IS_ACTOR_DEAD(t) || GET_ACTOR_INCAPACITATED(t);
            if (down) ++melee_ko_;
            melee_victim_ = down ? 0 : t;
            melee_hit_t_ = now;
            LOGD("melee: hit %d at %.1f m%s", t, dist_to(t), down ? " - down" : "");
        }
    }
    last_attack_t_ = attack_t;
    if (melee_victim_ && now - melee_hit_t_ < 1.5) {   // goes down from the blow just landed
        if (!IS_ACTOR_VALID(melee_victim_)) melee_victim_ = 0;
        else if (IS_ACTOR_DEAD(melee_victim_) || GET_ACTOR_INCAPACITATED(melee_victim_)) {
            ++melee_ko_;
            melee_victim_ = 0;
            LOGD("melee: knocked down");
        }
    } else {
        melee_victim_ = 0;
    }
    s.melee_hits = melee_hits_;
    s.melee_ko = melee_ko_;

    if (!s.halted) test_keys(me, now);

    // --- gunfire, explosions and lightning around John, as the game decides them (worldfx.cpp) ---
    worldfx::Event fx[64];
    const int nfx = worldfx::take(fx, 64);
    if ((nfx > 0 || cam_hand_ == 0) && !s.halted) {
        float fx_ = 0, fz_ = 1, rx = 1, rz = 0;
        camera_axes(now, fx_, fz_, rx, rz);
        auto side = [&](float dx, float dz) {
            const float d = len2(dx, dz);
            return d < 0.01f ? 0.0f : clampv((dx * rx + dz * rz) / d, -1.0f, 1.0f);
        };
        const uintptr_t me_obj = actor_object(uint32_t(me));
        for (int i = 0; i < nfx; ++i) {
            const worldfx::Event& e = fx[i];
            if (now - e.time > 0.5) continue;
            const float dx = e.x - my_pos.x, dy = e.y - my_pos.y, dz = e.z - my_pos.z;
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (e.kind == worldfx::Event::Shot) {
                // someone else's gun within 75 m: stronger the closer, from its side (John's own shots are the triggers')
                if (d > 75.0f || (me_obj && pool_obj(kActorPool, e.owner) == me_obj)) continue;
                double& last = shot_from_t_[e.owner];
                if (now - last < 0.08) continue;
                last = now;
                const float pan = side(dx, dz);
                ev.push_back({WorldEvent::Gunfire, pan, 1.0f / (1.0f + d / 12.0f), ""});
                LOGD("gunfire: %.0f m, side %+.1f", d, pan);
            } else if (e.kind == worldfx::Event::Blast) {
                // the explosion's kind from its definition (fire, gas cloud, the small ones), its strength by distance -
                // inside its own damage radius at full force
                if (d > 150.0f) continue;
                const char* kind = e.blast_type == 4 ? "fire" : (e.blast_type == 3 || e.radius < 3.0f) ? "small" : "blast";
                const float strength = d <= std::max(6.0f, e.radius) ? 1.0f : d <= 15 ? 0.8f : d <= 35 ? 0.55f : d <= 80 ? 0.35f : 0.2f;
                const float pan = d <= 6.0f ? 0.0f : side(dx, dz);
                ev.push_back({WorldEvent::Explosion, pan, strength, kind});
                char name[40] = "";
                SIZE_T got = 0;
                if (e.name) ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(e.name), name, sizeof name - 1, &got);
                name[sizeof name - 1] = 0;
                LOGD("explosion: %s (%s, radius %.0f) at %.0f m, side %+.1f", name, kind, e.radius, d, pan);
            } else {
                // lightning: 1000 m away in the direction the game picked; the higher in the sky, the closer it feels.
                // Its thunder comes when the game's thunder sound does: measured on the game's own audio output,
                // 0.9 - 1.5 s after the strike (5 strikes), so 1.1 s
                constexpr double kThunderDelay = 1.1;
                const float pan = clampv(e.x * rx + e.z * rz, -1.0f, 1.0f);
                const float strength = clampv(0.6f + 0.3f * e.y, 0.5f, 0.9f);
                thunder_due_.push_back({e.time + kThunderDelay, {WorldEvent::Explosion, pan, strength, "thunder"}});
                LOGD("lightning: up %.2f, side %+.1f, thunder in %.1f s", e.y, pan, kThunderDelay);
            }
        }
        if (shot_from_t_.size() > 256) shot_from_t_.clear();
    }
    for (auto it = thunder_due_.begin(); it != thunder_due_.end();) {
        if (now < it->first) { ++it; continue; }
        if (!s.halted && now - it->first < 1.0) ev.push_back(it->second);
        it = thunder_due_.erase(it);
    }

    // --- what the player is doing with an object (the game's interactive object and its script) ---
    const int gringo = GET_CURRENT_GRINGO(me);
    const std::string gs = gringo ? gringo_script(gringo) : std::string();
    if (gs != gringo_script_) {
        if (!gs.empty()) LOGI("using: %s", gs.c_str());
        gringo_script_ = gs;
    }
    if (gs.find("SkinAnimal") != std::string::npos) s.activity = "skin";

    // --- the law and honor (Rockstar's scripts' own variables) ---
    s.wanted = global<int32_t>(kGlobalWanted) != 0;
    const int region = global<int32_t>(kGlobalLawRegion);
    const int bounty = region >= 0 && region <= 2 ? global<int32_t>(kGlobalBounty + 2 * region) : 0;
    s.wanted_score = s.wanted ? clampv(bounty, 0, 100000) * 4 : 0;   // a posse comes at $150 = 600, the fastest flash
    if (now - honor_poll_t_ > 0.2) {
        honor_poll_t_ = now;
        const float h = global<float>(kGlobalHonor);
        const bool ok = std::isfinite(h) && std::fabs(h) <= 5000.5f;
        if (ok && honor_ok_ && h != honor_) {
            const float d = h - honor_;
            LOGI("honor %s %+.0f (now %.0f)", d > 0 ? "up" : "down", d, h);
            ev.push_back({WorldEvent::Honor, 0, clampv(std::fabs(d) / 20.0f, 0.4f, 1.0f), d > 0 ? "up" : "down"});
        } else if (ok && !honor_ok_) {
            LOGI("honor: %.0f", h);
        }
        honor_ = ok ? h : honor_;
        honor_ok_ = ok;
    }

    // lasso
    const Actor lt = (w == 21) ? GET_LASSO_TARGET(me) : 0;
    s.lasso_attached = lt != 0 && IS_ACTOR_VALID(lt);
    s.lasso_pull = s.lasso_attached ? 0.5f : 0.0f;

    // world
    const int weather = GET_WEATHER();
    s.weather = uint32_t(weather);
    // rain: the amount a script set, else how much of the sky is rainy / stormy weather (the game's own blend)
    float rain_set = -1, rainy = 0, stormy = 0;
    uintptr_t wx = 0;
    if (build_known() && rd(g_base + kRainOverride, rain_set) && rain_set >= 0 && rain_set <= 1) s.rain = rain_set;
    else if (build_known() && rd(g_base + kWeatherMgr, wx) && rd(wx + 0xB8 + 3 * 4, rainy) &&
             rd(wx + 0xB8 + 4 * 4, stormy) && std::isfinite(rainy) && std::isfinite(stormy))
        s.rain = clampv(std::max(rainy, stormy), 0.0f, 1.0f);
    else s.rain = weather == 3 ? 0.6f : weather == 4 ? 1.0f : 0.0f;   // another build: from the weather type
    s.hour = clampv(GET_HOUR(GET_TIME_OF_DAY()), 0, 23);

    // state line in the debug log when it changes
    if (log::debug_enabled()) {
        char line[256];
        snprintf(line, sizeof(line), "state: paused %d faded %d cut %d ctrl %d weapon %d armed %d zoom %d aim %d reload %d clip %d deadeye %d mount %d vehicle %d water %d hour %d weather %d",
                 int(paused), int(faded), int(cut), int(control), w, int(s.armed), zoom, int(s.aiming), int(s.reloading), s.clip,
                 int(s.dead_eye), int(s.on_mount), int(s.in_vehicle), int(s.swimming), s.hour, weather);
        if (last_state_log_ != line) {
            last_state_log_ = line;
            LOGD("%s", line);
        }
        diag(me, pl, w, s, now, lock, bounty);
    }

    std::lock_guard<std::mutex> l(mu_);
    snap_ = s;
    for (auto& e : ev) events_.push_back(std::move(e));
}

// A limb touches down when its lowest bone stops travelling over the ground: a planted foot or hoof stands still in
// the world while the body moves on, a swinging one moves fastest mid-swing. Independent of the ground's height
// (slopes, steps, boardwalks) and of the slow walk's mid-swing dip.
bool World::limb(Limb& L, float gx, float gz, float h, float speed, bool moving, double now, float dt, const LimbTol& t,
                 float& lift) {
    if (!L.init || dt <= 0) {
        L = Limb{};
        L.init = true;
        L.px = gx;
        L.pz = gz;
        L.low = L.peak = h;
        return false;
    }
    const float hs_now = std::sqrt((gx - L.px) * (gx - L.px) + (gz - L.pz) * (gz - L.pz)) / dt;
    L.px = gx;
    L.pz = gz;
    L.hs = hs_now;
    if (!moving) {
        L.up = false;
        L.still = 0;
        L.fast = 0;
        L.low = h;
        return false;
    }
    const float swing = std::max(t.swing_min, t.swing_k * speed), plant = std::max(t.plant_min, t.plant_k * speed);
    if (!L.up) {
        L.low = std::min(L.low, h);
        L.fast = hs_now > swing ? L.fast + 1 : 0;
        if (L.fast >= t.swing_frames) {
            L.up = true;
            L.peak = h;
            L.still = 0;
            L.fast = 0;
        }
        return false;
    }
    L.peak = std::max(L.peak, h);
    L.still = hs_now < plant ? L.still + 1 : 0;
    if (L.still >= t.plant_frames && now - L.last > t.min_gap) {
        lift = L.peak - L.low;
        L.up = false;
        L.last = now;
        L.low = h;
        return true;
    }
    return false;
}

// With the game's own steps the bone only tells how high the foot or hoof was lifted since its last step.
float World::lift_track(Limb& L, bool ok, float h, bool step) {
    if (!ok) {
        L.init = false;
        return 0;
    }
    if (!L.init) {
        L = Limb{};
        L.init = true;
        L.low = L.peak = h;
    }
    L.peak = std::max(L.peak, h);
    L.low = std::min(L.low, h);
    if (!step) return 0;
    const float lift = L.peak - L.low;
    L.peak = L.low = h;
    return lift;
}

// Steps: the game's own (footsteps.cpp), or on another game version from the real feet (ball_l/_r). The probe
// confirms the bones and which way is up.
void World::feet(int me, float speed, double now, float dt, bool on_foot, const footsteps::Step* st, int nst,
                 std::vector<WorldEvent>& ev) {
    using namespace nat;
    static const char* kLo[2] = {"ball_l", "ball_r"};
    if (!foot_probe_done_) {
        if (now < foot_probe_t_) return;
        foot_probe_t_ = now + 2.0;
        Vector3 me_pos{}, a{}, b{}, hd{};
        GET_POSITION(me, &me_pos);
        const bool ok = GET_OBJECT_NAMED_BONE_POSITION(me, kLo[0], &a) && GET_OBJECT_NAMED_BONE_POSITION(me, kLo[1], &b) &&
                        GET_OBJECT_NAMED_BONE_POSITION(me, "head", &hd);
        if (!ok || (a.x == b.x && a.y == b.y && a.z == b.z)) {
            LOGI("feet: foot bones not readable yet - trying again");
            return;
        }
        const float d[3] = {hd.x - a.x, hd.y - a.y, hd.z - a.z};
        int k_up = 0;
        for (int k = 1; k < 3; ++k) if (std::fabs(d[k]) > std::fabs(d[k_up])) k_up = k;
        // only from John standing upright (a save can start with him lying in bed): head well above the foot, along
        // one axis
        const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (!on_foot || IS_ACTOR_RAGDOLL(me) || std::fabs(d[k_up]) < 1.2f || std::fabs(d[k_up]) < 0.9f * len) {
            LOGD("feet: John is not standing upright - the probe waits");
            return;
        }
        up_axis_ = k_up;
        up_sign_ = d[up_axis_] < 0 ? -1.0f : 1.0f;
        LOGI("feet: ball_l %.2f %.2f %.2f, head %.2f %.2f %.2f, body %.2f %.2f %.2f - up is %s%c", a.x, a.y, a.z, hd.x, hd.y,
             hd.z, me_pos.x, me_pos.y, me_pos.z, up_sign_ < 0 ? "-" : "+", "XYZ"[up_axis_]);
        foot_probe_done_ = true;
        return;
    }
    Vector3 body{};
    GET_POSITION(me, &body);
    const int mat = GET_ACTOR_GROUND_MATERIAL(me);
    if (mat != last_material_) {
        LOGD("ground material: %d", mat);
        last_material_ = mat;
    }
    const bool moving = on_foot && speed > 0.3f;
    Vector3 p[2] = {};
    bool ok[2] = {};
    for (int i = 0; i < 2; ++i) ok[i] = GET_OBJECT_NAMED_BONE_POSITION(me, kLo[i], &p[i]);
    float gx[2], gz[2], h[2];
    for (int i = 0; i < 2; ++i) {
        ground_xz(p[i], gx[i], gz[i]);
        h[i] = up_of(p[i].x - body.x, p[i].y - body.y, p[i].z - body.z);
    }
    static const LimbTol kFoot{0.6f, 0.5f, 0.2f, 0.25f, 0.2, 1, 2};
    const bool game = footsteps::active();
    bool hit[2] = {};
    float lifted[2] = {};
    const footsteps::Step* gs[2] = {};
    double held[2] = {};
    if (game) {
        for (int k = 0; k < nst; ++k)
            if (st[k].actor == uint32_t(me) && st[k].foot >= 0 && st[k].foot < 2) {
                hit[st[k].foot] = true;
                gs[st[k].foot] = &st[k];
            }
        if (log::debug_enabled() && moving && trace_feet_)   // trace: the bones every frame next to the game's steps
            LOGD("trace feet: t %.3f body %.3f %.3f %.3f ball L %.3f %.3f %.3f R %.3f %.3f %.3f speed %.2f%s%s", now, body.x,
                 body.y, body.z, p[0].x, p[0].y, p[0].z, p[1].x, p[1].y, p[1].z, speed,
                 hit[0] ? " STEP L" : "", hit[1] ? " STEP R" : "");
        // a step whose foot is still swinging waits until the foot lands (at most 0.6 s); a step of a foot that has not
        // moved since its last step is a double. Without readable bones the game's steps go as they are.
        for (int i = 0; i < 2; ++i) {
            GameFoot& F = gfeet_[i];
            if (!ok[i] || !on_foot) {
                F = GameFoot{};
                continue;
            }
            if (F.have && dt > 0) F.hs = std::hypot(gx[i] - F.px, gz[i] - F.pz) / dt;
            F.have = true;
            F.px = gx[i];
            F.pz = gz[i];
            if (hit[i]) {
                hit[i] = false;
                const float moved = F.anchored ? std::hypot(gx[i] - F.ax, gz[i] - F.az) : 1.0f;
                if (F.pending) {
                    F.step = *gs[i];          // still in the air: the newest report, wait on
                } else if (moved < 0.12f) {
                    LOGD("step %c (game) dropped: the foot moved %.2f m since its last step", "LR"[i], moved);
                } else {
                    F.pending = true;
                    F.step = *gs[i];
                    F.since = now;
                }
            }
            if (F.pending && (F.hs < 0.6f || now - F.since > 0.6)) {
                F.pending = false;
                F.anchored = true;
                F.ax = gx[i];
                F.az = gz[i];
                hit[i] = true;
                gs[i] = &F.step;
                held[i] = now - F.since;
            }
        }
        for (int i = 0; i < 2; ++i) lifted[i] = lift_track(feet_[i], ok[i], h[i], hit[i]);
    } else {
        for (int i = 0; i < 2; ++i) {
            if (!ok[i] || !on_foot) {
                feet_[i].init = false;
                continue;
            }
            hit[i] = limb(feet_[i], gx[i], gz[i], h[i], speed, moving, now, dt, kFoot, lifted[i]);
        }
        if (log::debug_enabled() && moving)      // trace: every frame while walking (development)
            LOGD("trace feet: body %.3f %.3f %.3f ball L %.3f %.3f %.3f R %.3f %.3f %.3f hs L %.2f R %.2f up %d%d speed %.2f%s%s",
                 body.x, body.y, body.z, p[0].x, p[0].y, p[0].z, p[1].x, p[1].y, p[1].z, feet_[0].hs, feet_[1].hs,
                 int(feet_[0].up), int(feet_[1].up), speed, hit[0] ? " STEP L" : "", hit[1] ? " STEP R" : "");
    }
    for (int i = 0; i < 2; ++i) {
        if (!hit[i] || (!game && now - last_any_step_ < 0.1)) continue;
        const float lift = clampv(lifted[i] / 0.15f, 0.3f, 1.0f);
        const float pace = clampv(speed / 4.0f, 0.4f, 1.0f);
        const float slow = clampv(speed / 1.5f, 0.35f, 1.0f);   // slower than the normal walk (1.5 m/s): lighter steps
        const Surface* sf = gs[i] ? &surface_of(gs[i]->material) : nullptr;
        ev.push_back({WorldEvent::Footstep, i == 0 ? -0.6f : 0.6f, std::max(lift, pace) * slow, sf ? sf->feel : "ground"});
        if (gs[i])
            LOGD("step %c (game): gait %d, actor type %d, lift %.1f cm, %.2f s after the last, speed %.1f, on %s (%s) = %s, "
                 "at t %.3f, held %.2f s until the foot landed",
                 "LR"[i], gs[i]->type, gs[i]->kind, lifted[i] * 100, now - last_any_step_, speed, sf->material,
                 sf->sound_group, sf->feel, gs[i]->time, held[i]);
        else
            LOGD("step %c: lift %.1f cm, %.2f s after the last, speed %.1f, ground %d", "LR"[i], lifted[i] * 100,
                 now - last_any_step_, speed, mat);
        last_any_step_ = now;
    }
}

// Hoofbeats: the game's own (footsteps.cpp), or on another game version from the mount's skeleton. Front hooves
// nail_l/_r, hind toe_l/_r.
void World::hooves(int mount, float speed, double now, float dt, const footsteps::Step* st, int nst,
                   std::vector<WorldEvent>& ev) {
    using namespace nat;
    static const char* kLo[4] = {"nail_l", "nail_r", "toe_l", "toe_r"};
    if (mount != hoof_mount_) {
        hoof_mount_ = mount;
        for (auto& H : hooves_) H = Limb{};
        if (mount) {
            Vector3 p{};
            LOGI("hooves: mount %d, hoof bones %s", mount, GET_OBJECT_NAMED_BONE_POSITION(mount, kLo[0], &p) ? "found" : "not found");
        }
    }
    if (!mount) return;
    Vector3 body{};
    GET_POSITION(mount, &body);
    const bool moving = speed > 0.4f;
    Vector3 p[4] = {};
    bool ok[4] = {};
    for (int i = 0; i < 4; ++i) ok[i] = GET_OBJECT_NAMED_BONE_POSITION(mount, kLo[i], &p[i]);
    // At a gallop a hoof stands only 1-3 frames and its swing peaks at ~1.5x the horse's speed; the hoof bones also
    // show single-frame jumps of about the horse's speed (skeleton and body updated out of step). So a swing must
    // pass the horse's speed for 2 frames and one frame below 0.35x the speed is a touchdown (tuned on logged gallops).
    static const LimbTol kHoof{1.0f, 0.5f, 0.35f, 0.25f, 0.15, 2, 1};
    const bool game = footsteps::active();
    bool hit[4] = {};
    float lifted[4] = {};
    const footsteps::Step* gs[4] = {};
    float h[4] = {};
    for (int i = 0; i < 4; ++i) h[i] = up_of(p[i].x - body.x, p[i].y - body.y, p[i].z - body.z);
    if (game) {
        // the game's hoof index: 0 toe_l, 1 toe_r (hind), 2 nail_l, 3 nail_r (front)
        for (int k = 0; k < nst; ++k)
            if (st[k].actor == uint32_t(mount) && st[k].foot >= 0 && st[k].foot < 4) {
                const int i = st[k].foot >= 2 ? st[k].foot - 2 : st[k].foot + 2;
                hit[i] = true;
                gs[i] = &st[k];
            }
        for (int i = 0; i < 4; ++i) lifted[i] = lift_track(hooves_[i], ok[i], h[i], hit[i]);
    } else {
        for (int i = 0; i < 4; ++i) {
            if (!ok[i]) {
                hooves_[i].init = false;
                continue;
            }
            float gx, gz;
            ground_xz(p[i], gx, gz);
            hit[i] = limb(hooves_[i], gx, gz, h[i], speed, moving, now, dt, kHoof, lifted[i]);
        }
        if (log::debug_enabled() && moving)
            LOGD("trace hooves: hs FL %.2f FR %.2f HL %.2f HR %.2f up %d%d%d%d speed %.2f%s%s%s%s", hooves_[0].hs,
                 hooves_[1].hs, hooves_[2].hs, hooves_[3].hs, int(hooves_[0].up), int(hooves_[1].up), int(hooves_[2].up),
                 int(hooves_[3].up), speed, hit[0] ? " FL" : "", hit[1] ? " FR" : "", hit[2] ? " HL" : "", hit[3] ? " HR" : "");
    }
    for (int i = 0; i < 4; ++i) {
        if (!hit[i]) continue;
        const bool front = i < 2;
        const float lift = clampv(lifted[i] / 0.25f, 0.35f, 1.0f);
        const float pace = clampv(speed / 8.0f, 0.4f, 1.0f);
        const Surface* sf = gs[i] ? &surface_of(gs[i]->material) : nullptr;
        ev.push_back({WorldEvent::Hoof, (i % 2 == 0) ? -0.5f : 0.5f, std::max(lift, pace) * (front ? 1.0f : 0.85f),
                      sf ? sf->feel : "ground"});
        if (gs[i])
            LOGD("hoof %s (game): gait %d, actor type %d, lift %.1f cm, %.2f s after the last hoof, speed %.1f, on %s (%s) = %s",
                 kLo[i], gs[i]->type, gs[i]->kind, lifted[i] * 100, now - last_any_hoof_, speed, sf->material,
                 sf->sound_group, sf->feel);
        else
            LOGD("hoof %s: lift %.1f cm, %.2f s after the last hoof, speed %.1f", kLo[i], lifted[i] * 100,
                 now - last_any_hoof_, speed);
        last_any_hoof_ = now;
    }
}

// Debug only: the raw game values behind each feature, one line per group, written when a value changes (at most
// 5 times a second per group). Floats are rounded so drifting values don't flood the log.
void World::diag(int me, int pl, int w, const GameSnapshot& s, double now, int lock, int bounty) {
    using namespace nat;
    char line[5][320];
    // player
    int zone[8] = {};
    const int zone_r = GET_LAST_HIT_ZONE(me, zone);
    snprintf(line[0], sizeof(line[0]),
             "diag player: foot %d gait %d crouch %d jump %d ragdoll %d cover %d/%d blind %d combat %d hands %d drunk %d fire %d "
             "health %.0f/%.0f deadeye %d pts %.0f kills %d hit t %d w %d zone %d/%d flags 0x%X shot_close %.1f target %d dialog %d "
             "boat %d train %d speed %.1f",
             int(IS_ACTOR_ON_FOOT(me)), GET_ACTOR_GAIT_TYPE(me), int(IS_ACTOR_CROUCHING(me)), int(IS_ACTOR_JUMPING(me)),
             int(IS_ACTOR_RAGDOLL(me)), int(IS_ACTOR_USING_COVER(me)), int(IS_PLAYER_USING_COVER(me)),
             int(IS_ACTOR_BLINDFIRING(me)), int(IS_PLAYER_IN_COMBAT(pl)), int(IS_ACTOR_HANDSUP(me)), int(IS_ACTOR_DRUNK(me)),
             int(FIRE_IS_ACTOR_ON_FIRE(me)), GET_ACTOR_HEALTH(me), GET_ACTOR_MAX_HEALTH(me), int(IS_PLAYER_DEADEYE(me)),
             GET_PLAYER_DEADEYE_POINTS(me), GET_NUM_KILLS_LAST_DEADEYE(), GET_LAST_HIT_TIME(me), GET_LAST_HIT_WEAPON(me),
             zone_r, zone[0], unsigned(GET_LAST_HIT_FLAGS(me)), std::floor(GET_TIME_PLAYER_SHOT_CLOSE(me) * 2) / 2,
             GET_TARGET_ACTOR(), UI_IS_SHOWING_DIALOG(), int(IS_ACTOR_ON_BOAT(me)), int(IS_ACTOR_ON_TRAIN(me)),
             std::round(s.speed * 2) / 2);
    // weapon
    const int ammo_enum = w >= 0 ? GET_AMMO_ENUM(w) : -1;
    snprintf(line[1], sizeof(line[1]),
             "diag weapon: %d zoom %d zoomed %d reload %d shooting %d weapon_ammo %.0f inv_ammo %.0f (enum %d) max %.0f",
             w, GET_PLAYER_ZOOM_STATE(pl), int(IS_PLAYER_WEAPON_ZOOMED(me)), int(IS_ACTOR_RELOADING(me)),
             int(IS_ACTOR_SHOOTING(me)), w >= 0 ? ACTOR_GET_WEAPON_AMMO(me, w) : -1.0f,
             ammo_enum >= 0 ? ACTOR_GET_INV_AMMO(me, ammo_enum, false) : -1.0f, ammo_enum,
             w >= 0 ? GET_WEAPON_MAX_AMMO(w) : -1.0f);
    // mount
    const Actor mount = GET_MOUNT(me);
    const Actor horse = GET_ACTORS_HORSE(me);
    const Actor recent = GET_MOST_RECENT_MOUNT(me);
    const Actor m = mount ? mount : recent;
    const bool m_ok = m != 0 && IS_ACTOR_VALID(m);
    snprintf(line[2], sizeof(line[2]),
             "diag mount: riding %d saddle %d mount %d horse %d recent %d gait %d fresh %.0f/%.0f speed %.1f",
             int(IS_ACTOR_RIDING(me)), int(IS_ACTOR_RIDING_AND_IN_SADDLE(me)), mount, horse, recent,
             m_ok ? GET_ACTOR_GAIT_TYPE(m) : -1, m_ok ? std::round(HORSE_GET_CURR_FRESHNESS(m)) : -1.0f,
             m_ok ? GET_ACTOR_MAX_FRESHNESS(m) : -1.0f, std::round(s.mount_speed * 2) / 2);
    // vehicle, lasso, hogtie
    const int veh = GET_VEHICLE(me);
    snprintf(line[3], sizeof(line[3]),
             "diag vehicle: riding %d driving %d inside %d jacking %d vehicle %d recent %d bumps %d | lasso target %d hogtie state %d victim %d "
             "in_hogtie %d",
             int(IS_ACTOR_RIDING_VEHICLE(me)), int(IS_ACTOR_DRIVING_VEHICLE(me)), int(IS_ACTOR_INSIDE_VEHICLE(me)),
             int(IS_ACTOR_JACKING_VEHICLE(me)), veh, GET_ACTOR_MOST_RECENT_VEHICLE(me),
             veh ? GET_VEHICLE_BUMP_COUNT(veh) : -1, GET_LASSO_TARGET(me), GET_ACTOR_HOGTIE_STATE(me),
             GET_ATTACHED_HOGTIE_VICTIM(me), int(IS_ACTOR_IN_HOGTIE(me)));
    // the values read from the game's memory and scripts
    snprintf(line[4], sizeof(line[4]),
             "diag world: wanted %d bounty %d honor %.0f | wade %.2f horse %.2f bush %d/%d | lock %d marks %d | stamina %d "
             "pitch %.0f | train %d boat %d room %d carry %d drunk %d | wheel %d %08X | rain %.2f",
             int(s.wanted), bounty, honor_, s.wade, s.horse_wade, int(s.foliage), int(s.horse_foliage), lock,
             s.deadeye_marks, s.mount_stamina, std::round(s.mount_pitch), int(s.in_train), int(s.in_boat), int(s.indoors),
             int(s.carrying), int(s.tremor > 0), int(s.wheel), unsigned(s.wheel_item), s.rain);
    for (int i = 0; i < 5; ++i) {
        if (diag_last_[i] == line[i] || now - diag_t_[i] < 0.2) continue;
        diag_last_[i] = line[i];
        diag_t_[i] = now;
        LOGD("%s", line[i]);
    }
}

GameSnapshot World::snapshot() {
    std::lock_guard<std::mutex> l(mu_);
    return snap_;
}

std::vector<WorldEvent> World::take_events() {
    std::lock_guard<std::mutex> l(mu_);
    std::vector<WorldEvent> out;
    out.swap(events_);
    return out;
}

void World::add_gyro(float yaw, float pitch) {
    gyro_yaw_ = gyro_yaw_.load() + yaw;
    gyro_pitch_ = gyro_pitch_.load() + pitch;
}

World& world() {
    static World w;
    return w;
}

}  // namespace dsr1
