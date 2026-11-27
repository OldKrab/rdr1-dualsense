// Game state, read every frame on the ScriptHook script thread and published as a snapshot
// for the controller thread. Read-only towards the game, except the gameplay camera (gyro aim)
// and the small on-screen note shown while teaching a surface.
#pragma once

#include "common.h"
#include "footsteps.h"

#include <deque>
#include <fstream>
#include <map>
#include <unordered_map>
#include <set>

namespace dsr1 {

struct GameSnapshot {
    bool valid = false;            // in game, player exists
    bool menu = false;             // a menu is open (pause, satchel, map, catalog...)
    bool blocked = true;           // pause menu, loading, fade, cutscene / no control: no triggers, no actions
    bool halted = true;            // pause menu, loading, fade: no effects at all (cutscenes are NOT halted: the
                                   // world keeps moving - steps, hooves, shots and hits are felt there too)
    bool cutscene = false;         // no control, but the world runs (cutscene / scripted moment)
    uint32_t weapon = 0, group = 0;
    int weapon_index = -1;         // GET_WEAPON_IN_HAND (the game's own weapon), -1 none
    bool armed = false;
    int clip = -1, clip_max = -1;
    bool reloading = false, shooting = false, aiming = false;
    bool free_aim = false, lock_on = false;   // aiming freely / the game's aim assist holds a target
    bool dead_eye = false;
    int health_core = 100, stamina_core = 100;   // health_core: real health in % (100 when fortified)
    float grit = 0, kick_mult = 1, tremor = 0;
    bool on_mount = false;
    float mount_speed = 0, mount_pitch = 0;
    int mount_stamina = 100;
    std::string horse_surface = "ground";
    bool hoof_bones = false;       // the horse's leg bones were found
    float hoof_rate = 0;           // real hoof contacts per second over the last 1.5 s
    bool in_train = false, in_vehicle = false, in_boat = false;
    float speed = 0;
    bool swimming = false;
    float wade = 0, horse_wade = 0;          // how deep in water (0..1 of the body: John / the horse)
    bool foliage = false, horse_foliage = false;   // pushing through bushes (the game's own ped blackboard)
    float foliage_height = 0, horse_foliage_height = 0;
    float temperature = 15;
    bool wanted = false;
    int wanted_score = 0;          // 0..1000+ (scales wanted heartbeat & police LED speed)
    int hour = 12;
    uint32_t weather = 0;
    bool lantern = false;
    bool carrying = false;         // carrying a body, carcass, or heavy load
    float near_train_dist = -1;    // distance (m) to a nearby moving train (< 35 m), -1 = none
    float near_train_speed = 0;
    float near_train_pan = 0;
    bool wheel = false;            // weapon / item wheel open
    uint32_t wheel_item = 0;          // the item highlighted in the wheel (0 when closed)
    bool ready = true;             // the game: the gun in hand can fire right now (cooldown over, cocked)
    bool holstering = false;       // a weapon is going into / coming out of the holster
    int attach_point = -1;         // where the weapon in hand is carried otherwise (GET_DEFAULT_WEAPON_ATTACH_POINT)
    bool dual_wield = false;       // a second gun in the off hand
    FishingState fishing;
    int deadeye_marks = 0;         // targets painted in Dead Eye
    int minigame = 0;              // 1 five finger fillet, 2 poker, 3 blackjack, 4 dominoes
    float rain = 0;                // 0..1
    bool indoors = false;
    std::string activity;          // clean_gun, skin, scrub, craft, cook (a texture while it lasts)
    float activity_pan = 0;
    bool lasso_attached = false;
    float lasso_pull = 0;
    int melee_hits = 0;
    int melee_ko = 0;              // counter: melee knockouts / final blows
    bool melee_target_near = false;
    double time = 0;
};

struct WorldEvent {
    enum Type { Damage, Gunfire, HitConfirm, Footstep, Hoof, Land, Climb, Door, Ack, Honor, Minigame, Horse, Life, Explosion, Swim } type;
    float pan = 0;          // -1 left .. +1 right (relative to the camera / which foot)
    float strength = 1;     // 0..1
    std::string cause;      // damage: bullet melee animal fall; steps/hooves: surface; swim: pull kick paddle dive
};

class World {
public:
    void tick();                                     // script thread, every frame
    void shutdown() {}
    GameSnapshot snapshot();
    std::vector<WorldEvent> take_events();
    void add_gyro(float yaw_deg, float pitch_deg);
    void request_greet() {}
    enum HorseCommand { HorseNone, HorseCalm, HorseStop, HorseSpur };
    void request_horse(HorseCommand) {}
    std::atomic<bool> gyro_wants_always{false};
    std::atomic<bool> gyro_enabled{false};
    std::atomic<bool> gyro_stick_busy{false};
    float frame_time() const { return frame_time_; }

private:
    float pan_to(float x, float y, float cam_heading, float px, float py) const;
    std::mutex mu_;
    GameSnapshot snap_;
    std::vector<WorldEvent> events_;
    std::atomic<float> gyro_yaw_{0}, gyro_pitch_{0};
    double last_tick_ = 0;
    float frame_time_ = 0;
    // change tracking
    int weapon_enum_ = -2;
    float last_ammo_ = -1;
    float last_health_ = -1;
    int last_hit_time_ = 0;
    bool was_mounted_ = false, was_in_vehicle_ = false, was_jumping_ = false;
    int last_bumps_ = -1;
    double shot_t_ = -10;
    std::string last_state_log_;
    // honor (the story scripts' stat), polled; melee hits / knockouts counted from the game's last attack
    float honor_ = 0;
    bool honor_ok_ = false;
    double honor_poll_t_ = 0;
    float last_attack_t_ = -1;
    int melee_hits_ = 0, melee_ko_ = 0, melee_victim_ = 0;
    double melee_hit_t_ = 0;
    std::string gringo_script_;
    // nearby gunfire, explosions and lightning (worldfx.cpp): the last shot of each shooter; which way the camera's
    // right is (+1 / -1, 0 = not yet seen on screen)
    std::unordered_map<uint32_t, double> shot_from_t_;
    std::vector<std::pair<double, WorldEvent>> thunder_due_;   // thunder on its way (when it arrives)
    int cam_hand_ = 0, cam_hand_tries_ = 0;
    double cam_hand_t_ = 0;
    // test keys ([General] TestKeys=1, not in the default file): F8 an explosion near John, F11 a storm and a
    // lightning strike, Shift+F11 clear weather
    bool test_keys_ = false;
    double test_keys_t_ = 0;
    bool f10_was_ = false, f11_was_ = false;
    int test_blast_ = 0;
    void test_keys(int me, double now);
    void camera_axes(double now, float& fx, float& fz, float& rx, float& rz);
    // Feet and hooves from the real skeleton: a touchdown is the lowest bone (ball of the foot / hoof) coming to a
    // stop over the ground after a swing (see World::limb).
    struct Limb {
        bool init = false, up = false;
        int still = 0;                 // frames the bone has stood still since the swing
        int fast = 0;                  // frames the bone has moved at swing speed while planted
        float px = 0, pz = 0, hs = 0;  // last ground position, horizontal speed (m/s)
        float low = 0, peak = 0;       // height above the body while planted / at the top of the swing
        double last = 0;
    };
    // swing / plant: speed thresholds (k x body speed, at least min) held for swing_frames / plant_frames frames
    struct LimbTol { float swing_k, swing_min, plant_k, plant_min; double min_gap; int swing_frames, plant_frames; };
    bool limb(Limb& L, float gx, float gz, float h, float speed, bool moving, double now, float dt, const LimbTol& t,
              float& lift);
    float up_of(float dx, float dy, float dz) const { return up_sign_ * (up_axis_ == 0 ? dx : up_axis_ == 1 ? dy : dz); }
    template <typename V> void ground_xz(const V& p, float& a, float& b) const {
        if (up_axis_ == 0) { a = p.y; b = p.z; } else if (up_axis_ == 1) { a = p.x; b = p.z; } else { a = p.x; b = p.y; }
    }
    Limb feet_[2];
    bool foot_probe_done_ = false;
    double foot_probe_t_ = 0;
    int last_material_ = -999;
    int up_axis_ = 1;          // RDR1 is Y-up; checked from the head and the feet in the probe
    float up_sign_ = 1;
    double last_any_step_ = 0;
    // The game's steps checked against the foot bone: on uneven ground the game counts a foot passing low over it
    // mid-swing (the real landing then gets no step), and now and then reports a foot twice.
    struct GameFoot {
        bool have = false, anchored = false, pending = false;
        float px = 0, pz = 0, hs = 0;   // last ground position, horizontal speed (m/s)
        float ax = 0, az = 0;           // where the foot was at its last step
        footsteps::Step step{};         // the game's step held until the foot lands
        double since = 0;
    };
    GameFoot gfeet_[2];
    bool trace_feet_ = false;   // [General] TraceFeet=1 (not in the default file): the foot bones every frame
    void feet(int me, float speed, double now, float dt, bool on_foot, const footsteps::Step* st, int nst,
              std::vector<WorldEvent>& ev);
    float lift_track(Limb& L, bool ok, float h, bool step);
    Limb hooves_[4];
    int hoof_mount_ = 0;
    double last_any_hoof_ = 0;
    void hooves(int mount, float speed, double now, float dt, const footsteps::Step* st, int nst,
                std::vector<WorldEvent>& ev);
    // debug: every game value the features may need, one line per group, logged when it changes
    std::string diag_last_[5];
    double diag_t_[5] = {0, 0, 0, 0, 0};
    void diag(int me, int pl, int w, const GameSnapshot& s, double now, int lock, int bounty);
};

World& world();

}  // namespace dsr1
