// DualSenseRDR1.asi - loaded by the ASI loader, runs a ScriptHookRDR script for game state.
#include "config.h"
#include "common.h"
#include "core.h"
#include "cursor.h"
#include "footsteps.h"
#include "worldfx.h"
#include "icons.h"
#include "log.h"
#include "shv.h"

#include <atomic>

static HMODULE g_module = nullptr;

namespace dsr1 {
fs::path module_dir() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(g_module, path, MAX_PATH);
    return fs::path(path).parent_path();
}
}  // namespace dsr1

// Controller, audio and the XInput hook start right away (menus work too);
// game state comes from the ScriptHook script once a save is loaded.
static DWORD WINAPI boot_thread(LPVOID) {
    try {
        dsr1::core().init(true);
    } catch (const std::exception& e) {
        LOGE("init failed: %s", e.what());
    } catch (...) {
        LOGE("init failed: unknown exception");
    }
    return 0;
}

static void script_main() {
    while (true) {
        try {
            dsr1::core().script_tick();
        } catch (const std::exception& e) {
            LOGE("script tick: %s", e.what());
        }
        shv_scriptWait(0);
    }
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        DisableThreadLibraryCalls(module);
        dsr1::log::open((dsr1::module_dir() / "DualSenseRDR1.log").wstring());
        LOGI("DualSense for RDR1 %s - loading", dsr1::kVersion);
        dsr1::icons::install();
        dsr1::cursor::install();
        dsr1::footsteps::install();
        dsr1::worldfx::install();
        if (HANDLE t = CreateThread(nullptr, 0, boot_thread, nullptr, 0, nullptr)) CloseHandle(t);
        else LOGE("boot thread creation failed (%lu)", GetLastError());
        shv_scriptRegister(module, script_main);
    } else if (reason == DLL_PROCESS_DETACH) {
        // Nothing is stopped here: joining our threads under the loader lock would hang (a thread can't finish
        // exiting without that lock). On process exit Windows ends them anyway.
        shv_scriptUnregister(module);
    }
    return TRUE;
}
