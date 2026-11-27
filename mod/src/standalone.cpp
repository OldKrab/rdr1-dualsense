// dsr1_test.exe - runs the whole mod without the game: real controller, triggers, haptics,
// game-audio layer, whistle detector, gyro. Usage: dsr1_test [WEAPON_NAME] [seconds]
// Data is read from <exe dir>/DualSenseRDR1/, log goes to the console.
#include "audio.h"
#include "dsp.h"
#include "common.h"
#include "core.h"
#include "log.h"
#include "world.h"

#include <cstdio>

namespace dsr1 {
fs::path module_dir() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return fs::path(path).parent_path();
}
}  // namespace dsr1

static std::atomic<bool> g_interrupted{false};
static BOOL WINAPI on_ctrl(DWORD) {
    g_interrupted = true;
    return TRUE;
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--outputs") {
        printf("%s", dsr1::describe_outputs().c_str());
        return 0;
    }
    if (argc > 1 && std::string(argv[1]) == "--mic") {
        // mic test: whistle and voice detection only, results printed as they happen
        dsr1::log::set_debug(true);
        printf("\n  DualSense mic test\n  ------------------\n"
               "  Whistle at the controller, or say \"chao\".\n"
               "  Every detection prints here and you feel two knocks in the controller.\n"
               "  Lines marked DEBUG show near-misses and words heard but ignored.\n"
               "  The mute button pauses listening. Close this window to stop.\n\n");
        fflush(stdout);
        SetConsoleCtrlHandler(on_ctrl, TRUE);
        if (!dsr1::core().init(false, "WEAPON_UNARMED")) return 1;
        dsr1::log::set_debug(true);
        double next = 0;
        while (!g_interrupted.load()) {
            dsr1::core().script_tick();
            Sleep(16);
            if (dsr1::now_s() >= next) {        // live mic level, so you can see sound arrives
                next = dsr1::now_s() + 0.25;
                float lv = dsr1::core().audio().mic_level();
                float db = 20.0f * std::log10(std::max(lv, 1e-5f));          // -100 .. 0 dBFS
                int bars = std::clamp(int((db + 70.0f) / 70.0f * 40.0f), 0, 40);  // -70 dB .. 0 dB
                printf("\r  mic %-40s %6.1f dB  %s ", std::string(bars, '#').c_str(), db,
                       dsr1::core().audio().mic_listening() ? "listening" : "MUTED    ");
                fflush(stdout);
            }
        }
        dsr1::core().shutdown();
        return 0;
    }
    std::string weapon = argc > 1 ? argv[1] : "RDR1_REVOLVER_Cattleman";
    double seconds = argc > 2 ? atof(argv[2]) : 1e9;
    LOGI("standalone test: %s", weapon.c_str());
    if (!dsr1::core().init(false, weapon)) return 1;
    double t0 = dsr1::now_s(), next = t0 + 1;
    while (dsr1::now_s() - t0 < seconds) {
        dsr1::core().script_tick();
        Sleep(16);
        if (dsr1::now_s() >= next) {
            next += 1;
            printf("%s\n", dsr1::core().status().c_str());
            fflush(stdout);
        }
    }
    dsr1::core().shutdown();
    return 0;
}
