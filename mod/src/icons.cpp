#include "icons.h"

#include "common.h"
#include "input.h"
#include "log.h"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <cstring>

namespace dsr1::icons {

namespace {

// Finds a byte pattern in the game's image; -1 in the pattern matches any byte. Exactly one match is required.
uint8_t* find_unique(const int* pat, size_t n) {
    auto* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    uint8_t* found = nullptr;
    int count = 0;
    for (int s = 0; s < nt->FileHeader.NumberOfSections; ++s, ++sec) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        uint8_t* p = base + sec->VirtualAddress;
        const size_t len = sec->Misc.VirtualSize;
        for (size_t i = 0; i + n <= len; ++i) {
            if (p[i] != uint8_t(pat[0])) continue;
            size_t k = 1;
            while (k < n && (pat[k] < 0 || p[i + k] == uint8_t(pat[k]))) ++k;
            if (k == n) {
                found = p + i;
                ++count;
            }
        }
    }
    return count == 1 ? found : nullptr;
}

bool write_byte(uint8_t* at, uint8_t v) {
    DWORD old = 0;
    if (!VirtualProtect(at, 1, PAGE_EXECUTE_READWRITE, &old)) return false;
    *at = v;
    VirtualProtect(at, 1, old, &old);
    FlushInstructionCache(GetCurrentProcess(), at, 1);
    return true;
}

// The menus' (Flash movies') GetPlatform answers 4 (PC) - anything but 0..3 shows Xbox 360 art. 3 = PS4: the movies
// then use their own PS4 prompts, controller picture and tab buttons.
//   test rax, rax / je +0D / mov dword [rax], 4 / mov dword [rax+10h], 3 / add rsp, 28h / ret
void platform_ps4() {
    static const int kPat[] = {0x48, 0x85, 0xC0, 0x74, 0x0D, 0xC7, 0x00, 0x04, 0x00, 0x00, 0x00,
                               0xC7, 0x40, 0x10, 0x03, 0x00, 0x00, 0x00, 0x48, 0x83, 0xC4, 0x28, 0xC3};
    uint8_t* p = find_unique(kPat, std::size(kPat));
    if (!p) {
        LOGI("icons: the menus' platform check was not found (another game version?) - menus keep Xbox art");
        return;
    }
    if (write_byte(p + 7, 3)) LOGI("icons: menus use PlayStation 4 art (platform answer at RDR.exe+0x%llX)",
                                   (unsigned long long)(p + 7 - reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr))));
    else LOGE("icons: could not change the menus' platform answer (%lu)", GetLastError());
}

// ---- PlayStation prompt atlas ----
// The PC prompts (D11UIPrompts) come from fonts/packed/pccontrolleruiprompts.dds, loaded once at UI start through the
// engine's image loader grcImage* load(const char* name). A detour hands it our PlayStation atlas instead (same size,
// format and sprite layout, built from Rockstar's own PS4 glyphs: tools/icons/make_ps_atlas.py). A name containing ':'
// is opened as a plain file.
using LoadImageFn = void*(__fastcall*)(const char*);
LoadImageFn g_load_orig = nullptr;
std::string g_ps_atlas;

bool contains_icase(const char* s, const char* sub) {
    const size_t n = std::strlen(sub);
    for (; *s; ++s)
        if (_strnicmp(s, sub, n) == 0) return true;
    return false;
}

void* __fastcall hk_load_image(const char* name) {
    if (name && contains_icase(name, "pccontrolleruiprompts")) {
        LOGI("icons: the game loads \"%s\" - giving it the PlayStation prompts", name);
        if (void* img = g_load_orig(g_ps_atlas.c_str())) return img;
        LOGE("icons: the PlayStation prompts did not load - the game keeps its own");
    }
    return g_load_orig(name);
}

// 14-byte absolute jump over the loader's first 14 bytes (mov rax,rsp / mov [rax+8],rbx / push rbp,rsi,rdi,r12,r13:
// position independent, copied as they are into the trampoline).
void ps_atlas() {
    const fs::path file = data_dir() / "dualsense_prompts.dds";
    std::error_code ec;
    if (!fs::exists(file, ec)) {
        LOGI("icons: %s missing - in-game prompts keep the PC art", file.string().c_str());
        return;
    }
    std::string path = file.generic_string();
    for (unsigned char c : path)
        if (c >= 0x80) {
            LOGI("icons: the game folder's path has non-ASCII characters - in-game prompts keep the PC art");
            return;
        }
    static const int kPat[] = {0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x08, 0x55, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55,
                               0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0xA8, 0x78, 0xFD, 0xFF, 0xFF, 0x48, 0x81, 0xEC,
                               0x50, 0x03, 0x00, 0x00, 0x0F, 0x29, 0x70, 0xB8, 0x4C, 0x8D, 0x25};
    uint8_t* target = find_unique(kPat, std::size(kPat));
    if (!target) {
        LOGI("icons: the game's image loader was not found (another game version?) - in-game prompts keep the PC art");
        return;
    }
    auto* tramp = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) return;
    std::memcpy(tramp, target, 14);
    const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};       // jmp [rip+0] ; then the 8-byte address
    std::memcpy(tramp + 14, jmp, 6);
    const uint64_t back = uint64_t(target + 14);
    std::memcpy(tramp + 20, &back, 8);
    g_ps_atlas = path;
    g_load_orig = reinterpret_cast<LoadImageFn>(tramp);
    uint8_t patch[14];
    std::memcpy(patch, jmp, 6);
    const uint64_t to = uint64_t(&hk_load_image);
    std::memcpy(patch + 6, &to, 8);
    DWORD old = 0;
    if (!VirtualProtect(target, 14, PAGE_EXECUTE_READWRITE, &old)) return;
    std::memcpy(target, patch, 14);
    VirtualProtect(target, 14, old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, 14);
    LOGI("icons: in-game prompts will use %s", path.c_str());
}

// ---- start in controller mode ----
// The game's input mapper keeps the last used device at state+0x30 (4 = gamepad, 5 = keyboard/mouse; prompts follow
// it) and starts at 5. It only flips to 4 on pad activity, so a DualSense at rest leaves keyboard prompts on screen.
// On the game's first read of our pad we do what the game does on pad activity (RDR.exe 0x140139159):
// mode = 4, state+0x35 = state+0x34 = 0. Keyboard / mouse use switches back as usual.
uint8_t** g_mapper = nullptr;           // the game's global CInputMapper*
std::atomic<bool> g_mode_done{false};

void controller_mode() {
    // cmp dword [rax+30h],5 / jne / mov dword [rax+30h],4 / mov rax,[rbx] / mov byte [rax+35h],0 / ... [rax+34h],0
    static const int kSet[] = {0x83, 0x78, 0x30, 0x05, 0x75, 0x15, 0xC7, 0x40, 0x30, 0x04, 0x00, 0x00, 0x00, 0x48,
                               0x8B, 0x03, 0xC6, 0x40, 0x35, 0x00, 0x48, 0x8B, 0x03, 0xC6, 0x40, 0x34, 0x00};
    uint8_t* set = find_unique(kSet, std::size(kSet));
    uint8_t* writer = set ? set - 0x133 : nullptr;                 // the mode update starts: push rbx / sub rsp,20h
    static const uint8_t kStart[] = {0x40, 0x53, 0x48, 0x83, 0xEC, 0x20};
    if (!writer || std::memcmp(writer, kStart, sizeof kStart) != 0) {
        LOGI("icons: the game's input mode code was not found (another game version?) - it starts in keyboard mode");
        return;
    }
    // its caller: mov rcx,[rip+global] / call writer
    auto* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    uint8_t* global = nullptr;
    int found = 0;
    for (int s = 0; s < nt->FileHeader.NumberOfSections; ++s, ++sec) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        uint8_t* p = base + sec->VirtualAddress;
        for (size_t i = 0; i + 12 <= sec->Misc.VirtualSize; ++i) {
            if (p[i] != 0x48 || p[i + 1] != 0x8B || p[i + 2] != 0x0D || p[i + 7] != 0xE8) continue;
            int32_t call, disp;
            std::memcpy(&call, p + i + 8, 4);
            if (p + i + 12 + call != writer) continue;
            std::memcpy(&disp, p + i + 3, 4);
            uint8_t* g = p + i + 7 + disp;
            if (found == 0) { global = g; found = 1; }
            else if (g != global) found = 99;      // ambiguous stays ambiguous
        }
    }
    if (found != 1) {
        LOGI("icons: the game's input mapper was not found (%d) - it starts in keyboard mode", found);
        return;
    }
    g_mapper = reinterpret_cast<uint8_t**>(global);
    LOGI("icons: input mode at RDR.exe+0x%llX - switching to the controller once the DualSense is read",
         (unsigned long long)(global - base));
}

}  // namespace

void on_pad_read() {
    if (!g_mapper) return;
    uint8_t* mapper = *g_mapper;
    if (!mapper) return;
    uint8_t* st = *reinterpret_cast<uint8_t**>(mapper);
    if (!st) return;
    if (log::debug_enabled()) {         // debug: every change of the game's input mode
        static uint32_t last = 0xFFFFFFFF;
        const uint32_t now_mode = uint32_t(*reinterpret_cast<int*>(st + 0x30) & 0xFF) | uint32_t(st[0x34]) << 8 |
                                  uint32_t(st[0x35]) << 16 | uint32_t(mapper[8]) << 24;
        if (now_mode != last) {
            LOGD("input mode: %d (%s), flags %d %d, mapper+8 %d", now_mode & 0xFF, (now_mode & 0xFF) == 4 ? "gamepad" : "keyboard/mouse",
                 st[0x34], st[0x35], mapper[8]);
            last = now_mode;
        }
    }
    // keyboard mode while nobody touched the keyboard or mouse (Windows' last-input time, and no key or mouse button
    // held down - holding one still is use too): back to the controller. The game flips to keyboard by itself once at
    // start; real keyboard / mouse use is left alone.
    int* mode = reinterpret_cast<int*>(st + 0x30);
    if (*mode != 5) return;
    static double last_force = -10;
    const double t = now_s();
    LASTINPUTINFO li{sizeof li, 0};
    if (!GetLastInputInfo(&li) || t - last_force < 0.5) return;
    const DWORD idle = GetTickCount() - li.dwTime;
    if (idle < 1000) return;
    for (int vk = 1; vk < 0xFF; ++vk) {
        if (vk >= 0xC3 && vk <= 0xDA) continue;            // VK_GAMEPAD_*: not keyboard / mouse
        if (GetAsyncKeyState(vk) & 0x8000) {
            last_force = t;                                 // look again in half a second
            return;
        }
    }
    *mode = 4;
    st[0x35] = 0;
    st[0x34] = 0;
    last_force = t;
    if (!g_mode_done.exchange(true)) LOGI("icons: the game is on the controller (prompts follow it)");
    else LOGD("input mode: back to the controller (no keyboard / mouse use for %lu ms)", idle);
}

namespace {

}  // namespace

void install() {
    controller_mode();
    pad_read_hook = &on_pad_read;
    // read straight from the ini: this runs in DllMain, before the mod's settings are loaded
    const std::wstring ini = (module_dir() / "DualSenseRDR1.ini").wstring();
    if (!GetPrivateProfileIntW(L"Icons", L"PlayStation", 1, ini.c_str())) {
        LOGI("icons: PlayStation icons off in the ini");
        return;
    }
    platform_ps4();
    ps_atlas();
}

}  // namespace dsr1::icons
