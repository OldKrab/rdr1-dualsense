#include "cursor.h"

#include "common.h"
#include "input.h"
#include "log.h"

#include <windows.h>

#include <atomic>
#include <cstring>
#include <thread>

namespace dsr1::cursor {

namespace {

using SetCursorFn = HCURSOR(WINAPI*)(HCURSOR);
SetCursorFn g_set = nullptr;
std::atomic<bool> g_hide{false};
HWND g_hwnd = nullptr;
const wchar_t kOldProc[] = L"DualSenseRDR1.OldWndProc";   // window property: the window's own procedure

HCURSOR WINAPI hk_set_cursor(HCURSOR c) { return g_set(g_hide.load() ? nullptr : c); }

// the window's own cursor message (DefWindowProc would put the class cursor back)
LRESULT CALLBACK wnd_proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_SETCURSOR && LOWORD(l) == HTCLIENT && g_hide.load()) {
        g_set(nullptr);
        return TRUE;
    }
    auto old = reinterpret_cast<WNDPROC>(GetPropW(h, kOldProc));
    return old ? CallWindowProcW(old, h, msg, w, l) : DefWindowProcW(h, msg, w, l);
}

// The window's procedure is stored before ours goes in, so no message ever arrives without it.
void subclass(HWND h) {
    auto old = reinterpret_cast<WNDPROC>(GetWindowLongPtrW(h, GWLP_WNDPROC));
    if (old == &wnd_proc) return;
    SetPropW(h, kOldProc, reinterpret_cast<HANDLE>(old));
    auto prev = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(h, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&wnd_proc)));
    if (prev && prev != old && prev != &wnd_proc) SetPropW(h, kOldProc, reinterpret_cast<HANDLE>(prev));
}

int patch(const char* dll, const std::pair<FARPROC, void*>* swaps, size_t n) {
    auto* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return 0;
    int done = 0;
    for (auto* d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name; ++d) {
        if (_stricmp(reinterpret_cast<const char*>(base + d->Name), dll) != 0) continue;
        for (auto* t = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->FirstThunk); t->u1.Function; ++t) {
            for (size_t i = 0; i < n; ++i) {
                if (reinterpret_cast<FARPROC>(t->u1.Function) != swaps[i].first) continue;
                DWORD old = 0;
                if (!VirtualProtect(&t->u1.Function, sizeof(void*), PAGE_READWRITE, &old)) continue;
                t->u1.Function = reinterpret_cast<ULONG_PTR>(swaps[i].second);
                VirtualProtect(&t->u1.Function, sizeof(void*), old, &old);
                ++done;
            }
        }
    }
    return done;
}

BOOL CALLBACK find_window(HWND h, LPARAM out) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(h) || GetWindow(h, GW_OWNER)) return TRUE;
    RECT r{};
    GetClientRect(h, &r);
    if (r.right - r.left < 320) return TRUE;
    *reinterpret_cast<HWND*>(out) = h;
    return FALSE;
}

// follows the DualSense connection; subclasses the game window once it exists
void watch() {
    while (true) {
        const bool hide = input().pad_connected();
        if (hide != g_hide.load()) {
            g_hide = hide;
            LOGI("mouse cursor %s", hide ? "hidden (DualSense connected)" : "shown");
        }
        if (g_hwnd && g_hide.load()) {
            // re-apply on the window's own thread, so it goes away now and not at the next mouse move
            DWORD_PTR r = 0;
            POINT pt{};
            RECT rc{};
            if (GetCursorPos(&pt) && GetWindowRect(g_hwnd, &rc) && PtInRect(&rc, pt))
                SendMessageTimeoutW(g_hwnd, WM_SETCURSOR, WPARAM(g_hwnd), MAKELPARAM(HTCLIENT, WM_MOUSEMOVE), SMTO_ABORTIFHUNG, 100, &r);
        }
        // the game window: found again when it is gone or another took its place (a splash first, a recreated window)
        if (g_hwnd && !IsWindow(g_hwnd)) g_hwnd = nullptr;
        HWND h = nullptr;
        EnumWindows(find_window, reinterpret_cast<LPARAM>(&h));
        if (h && h != g_hwnd) {
            subclass(h);
            LOGI("mouse cursor: watching the game window%s", g_hwnd ? " (a new one)" : "");
            g_hwnd = h;
        }
        Sleep(250);
    }
}

}  // namespace

void install() {
    const std::wstring ini = (module_dir() / "DualSenseRDR1.ini").wstring();
    if (!GetPrivateProfileIntW(L"General", L"HideMouseCursor", 1, ini.c_str())) {
        LOGI("mouse cursor: left alone (HideMouseCursor=0)");
        return;
    }
    HMODULE u = GetModuleHandleW(L"user32.dll");
    if (!u) u = LoadLibraryW(L"user32.dll");
    g_set = reinterpret_cast<SetCursorFn>(GetProcAddress(u, "SetCursor"));
    // only the cursor's picture is blanked (ShowCursor's count is left to the game, so nothing is off when unhidden)
    const std::pair<FARPROC, void*> swaps[] = {{reinterpret_cast<FARPROC>(g_set), reinterpret_cast<void*>(&hk_set_cursor)}};
    const int n = patch("user32.dll", swaps, std::size(swaps));
    LOGI("mouse cursor: %d of the game's cursor imports now come from the mod", n);
    std::thread(watch).detach();
}

}  // namespace dsr1::cursor
