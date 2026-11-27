#include "worldfx.h"

#include "common.h"
#include "log.h"

#include <windows.h>

#include <atomic>
#include <cmath>
#include <cstring>
#include <iterator>
#include <mutex>

namespace dsr1::worldfx {

namespace {

constexpr uint32_t kBuildStamp = 0x673783F3;   // RDR.exe PE time stamp of the researched build

// void FireBullets(Gun* W, BulletNode* list, int count, const Mat* localMuzzles, ...)
//   mov rax,rsp / mov [rax+20h],r9 / mov [rax+18h],r8d / mov [rax+10h],rdx / push rbp,rbx,rsi,rdi,r12,r15 / lea rbp,[rax-208h]
const int kShotPat[] = {0x48, 0x8B, 0xC4, 0x4C, 0x89, 0x48, 0x20, 0x44, 0x89, 0x40, 0x18, 0x48, 0x89, 0x50, 0x10,
                        0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x57, 0x48, 0x8D, 0xA8, 0xF8, 0xFD, 0xFF, 0xFF};
constexpr size_t kShotStolen = 15;    // 4 whole instructions, none RIP-relative
// void ExplosionStart(ExplInst* inst, const ExplDef* def, ExplParams* p)
//   mov rax,rsp / push rbp / push rbx / lea rbp,[rax-5Fh] / sub rsp,98h / mov [rax+20h],rsi / mov rsi,rcx / mov rcx,[rip+..]
const int kBlastPat[] = {0x48, 0x8B, 0xC4, 0x55, 0x53, 0x48, 0x8D, 0x68, 0xA1, 0x48, 0x81, 0xEC, 0x98, 0x00, 0x00,
                         0x00, 0x48, 0x89, 0x70, 0x20, 0x48, 0x8B, 0xF1, 0x48, 0x8B, 0x0D, -1, -1, -1, -1};
constexpr size_t kBlastStolen = 16;   // 5 whole instructions, none RIP-relative
// void LightningStrike()
//   mov rax,rsp / mov [rax+10h],rbx / mov [rax+18h],rsi / mov [rax+8],rcx / push rbp,rdi,r12,r14,r15 / lea rbp,[rax-0E8h]
const int kLightPat[] = {0x48, 0x8B, 0xC4, 0x48, 0x89, 0x58, 0x10, 0x48, 0x89, 0x70, 0x18, 0x48, 0x89, 0x48, 0x08,
                         0x55, 0x57, 0x41, 0x54, 0x41, 0x56, 0x41, 0x57, 0x48, 0x8D, 0xA8, 0x18, 0xFF, 0xFF, 0xFF};
constexpr size_t kLightStolen = 15;   // 4 whole instructions, none RIP-relative
constexpr uintptr_t kLightAzimuth = 0x22E4958, kLightZenith = 0x22E495C;   // degrees, written by every strike

uintptr_t g_base = 0;
std::atomic<bool> g_active{false};

// producers: the game's update thread and the script thread (natives that fire or explode); consumer: our script tick.
// The lock is only held to copy one event.
std::mutex g_mu;
constexpr uint32_t kRing = 64;
Event g_ring[kRing];
uint32_t g_head = 0, g_tail = 0;

void push(const Event& e) {
    std::lock_guard<std::mutex> l(g_mu);
    if (g_head - g_tail >= kRing) return;   // full: nobody is reading
    g_ring[g_head++ % kRing] = e;
}

template <typename T> bool rd(uintptr_t a, T& v) {
    SIZE_T got = 0;
    return a > 0x10000 && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(a), &v, sizeof(T), &got) &&
           got == sizeof(T);
}

uint8_t* find_unique(const int* pat, size_t n) {
    auto* base = reinterpret_cast<uint8_t*>(g_base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + reinterpret_cast<IMAGE_DOS_HEADER*>(base)->e_lfanew);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    uint8_t* found = nullptr;
    int count = 0;
    for (int s = 0; s < nt->FileHeader.NumberOfSections; ++s, ++sec) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;
        uint8_t* p = base + sec->VirtualAddress;
        for (size_t i = 0; i + n <= sec->Misc.VirtualSize; ++i) {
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

// A gun goes off: where its muzzle is (bullet 0's local muzzle through the gun's world matrix) and whose it is. The
// lasso (noise range 1), thrown and melee weapons (0) pass here too - no gunshot.
void __fastcall on_shot(uint8_t* w, uint8_t* list, uint64_t count, uint8_t* muzzles) {
    if (!w || !list || int32_t(count) <= 0 || !muzzles) return;
    uintptr_t info = 0, op = 0;
    int32_t mode = 0;
    if (!rd(uintptr_t(w) + 0x28, info) || !rd(uintptr_t(w) + 0x30, mode)) return;
    if (!rd(info + 0x30 + intptr_t(mode) * 8, op) || !op) rd(info + 0x30, op);
    float range = -1;
    if (!op || !rd(op + 0x5C, range)) return;
    if (range >= 0 && range < 5) return;
    float l[3], m[16];
    uint32_t owner = 0;
    if (!rd(uintptr_t(muzzles) + 0x30, l) || !rd(uintptr_t(w) + 0x80, m)) return;
    rd(uintptr_t(w) + 0x20, owner);
    Event e{};
    e.kind = Event::Shot;
    e.time = now_s();
    e.x = l[0] * m[0] + l[1] * m[4] + l[2] * m[8] + m[12];
    e.y = l[0] * m[1] + l[1] * m[5] + l[2] * m[9] + m[13];
    e.z = l[0] * m[2] + l[1] * m[6] + l[2] * m[10] + m[14];
    e.owner = owner;
    e.radius = range < 0 ? 15.0f : range;
    if (std::isfinite(e.x) && std::isfinite(e.y) && std::isfinite(e.z)) push(e);
}

// An explosion starts: where (the translation of the matrix its parameters point to) and what (its definition).
void __fastcall on_blast(uint8_t*, uint8_t* def, uint64_t params, uint8_t*) {
    uintptr_t mat = 0;
    float pos[3];
    if (!def || !params || !rd(uintptr_t(params), mat) || !rd(mat + 0x30, pos)) return;
    Event e{};
    e.kind = Event::Blast;
    e.time = now_s();
    e.x = pos[0];
    e.y = pos[1];
    e.z = pos[2];
    rd(uintptr_t(def) + 0x68, e.blast_type);
    rd(uintptr_t(def) + 0x48, e.radius);
    rd(uintptr_t(def) + 0xB0, e.name);
    if (std::isfinite(e.x) && std::isfinite(e.y) && std::isfinite(e.z)) push(e);
}

// The lightning strike: the game picks a random direction (azimuth, zenith) and strikes 1000 m from the camera.
using LightFn = void(__fastcall*)(void*);
LightFn g_light = nullptr;
void __fastcall hk_light(void* rcx) {
    g_light(rcx);
    float az = 0, zen = 0;
    if (!rd(g_base + kLightAzimuth, az) || !rd(g_base + kLightZenith, zen) || !std::isfinite(az) || !std::isfinite(zen)) return;
    const float a = az * 3.14159265f / 180.0f, z = zen * 3.14159265f / 180.0f;
    Event e{};
    e.kind = Event::Lightning;
    e.time = now_s();
    e.x = -std::sin(z) * std::cos(a);
    e.y = std::cos(z);
    e.z = std::sin(z) * std::sin(a);
    e.radius = 1000.0f;
    push(e);
}

void put_jmp(uint8_t* at, const void* to) {   // jmp [rip+0] ; 8-byte address
    const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};
    const uint64_t a = uint64_t(to);
    std::memcpy(at, jmp, 6);
    std::memcpy(at + 6, &a, 8);
}

// The game's function: the stolen instructions then a jump back past them.
uint8_t* make_tramp(uint8_t* target, size_t stolen) {
    auto* t = static_cast<uint8_t*>(VirtualAlloc(nullptr, 256, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!t) return nullptr;
    std::memcpy(t, target, stolen);
    put_jmp(t + stolen, target + stolen);
    return t;
}

bool patch(uint8_t* target, size_t stolen, const void* to) {
    uint8_t p[32];
    std::memset(p, 0x90, stolen);
    put_jmp(p, to);
    DWORD old = 0;
    if (!VirtualProtect(target, stolen, PAGE_EXECUTE_READWRITE, &old)) return false;
    std::memcpy(target, p, stolen);
    VirtualProtect(target, stolen, old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, stolen);
    return true;
}

// A look before the game's function runs: a stub saves the argument registers (rcx rdx r8 r9, xmm0-3), calls
// fn(rcx, rdx, r8, r9), restores them and runs the function - which then sees exactly the call the game made, with
// all its other arguments on the stack untouched.
bool hook_before(const int* pat, size_t n, size_t stolen, void (__fastcall* fn)(uint8_t*, uint8_t*, uint64_t, uint8_t*),
                 const char* what) {
    uint8_t* target = find_unique(pat, n);
    if (!target) {
        LOGI("world events: the game's %s was not found", what);
        return false;
    }
    uint8_t* t = make_tramp(target, stolen);
    if (!t) return false;
    uint8_t* stub = t + 64;
    const uint8_t pre[] = {0x51, 0x52, 0x41, 0x50, 0x41, 0x51,          // push rcx, rdx, r8, r9
                           0x48, 0x83, 0xEC, 0x68,                      // sub rsp,68h (xmm0-3, shadow space, aligned)
                           0x0F, 0x11, 0x44, 0x24, 0x20, 0x0F, 0x11, 0x4C, 0x24, 0x30,   // movups [rsp+20h],xmm0 / [30h],xmm1
                           0x0F, 0x11, 0x54, 0x24, 0x40, 0x0F, 0x11, 0x5C, 0x24, 0x50,   // movups [rsp+40h],xmm2 / [50h],xmm3
                           0x48, 0xB8};                                 // mov rax, fn
    const uint8_t post[] = {0xFF, 0xD0,                                 // call rax
                            0x0F, 0x10, 0x44, 0x24, 0x20, 0x0F, 0x10, 0x4C, 0x24, 0x30,  // movups xmm0..3 back
                            0x0F, 0x10, 0x54, 0x24, 0x40, 0x0F, 0x10, 0x5C, 0x24, 0x50,
                            0x48, 0x83, 0xC4, 0x68,                     // add rsp,68h
                            0x41, 0x59, 0x41, 0x58, 0x5A, 0x59};        // pop r9, r8, rdx, rcx
    uint8_t* p = stub;
    std::memcpy(p, pre, sizeof pre);
    p += sizeof pre;
    const uint64_t f = uint64_t(fn);
    std::memcpy(p, &f, 8);
    p += 8;
    std::memcpy(p, post, sizeof post);
    p += sizeof post;
    put_jmp(p, t);                                                      // the game's function
    if (!patch(target, stolen, stub)) {
        LOGE("world events: could not hook the game's %s (%lu)", what, GetLastError());
        return false;
    }
    LOGI("world events: %s hooked (RDR.exe+0x%llX)", what, (unsigned long long)(uintptr_t(target) - g_base));
    return true;
}

}  // namespace

void install() {
    auto* b = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    g_base = uintptr_t(b);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(b + reinterpret_cast<IMAGE_DOS_HEADER*>(b)->e_lfanew);
    if (nt->FileHeader.TimeDateStamp != kBuildStamp) {
        LOGI("world events: unknown game build - no nearby gunfire, explosions or lightning");
        return;
    }
    int n = 0;
    n += hook_before(kShotPat, std::size(kShotPat), kShotStolen, on_shot, "bullet firing");
    n += hook_before(kBlastPat, std::size(kBlastPat), kBlastStolen, on_blast, "explosion start");
    if (uint8_t* target = find_unique(kLightPat, std::size(kLightPat))) {
        if (uint8_t* t = make_tramp(target, kLightStolen)) {
            g_light = reinterpret_cast<LightFn>(t);
            if (patch(target, kLightStolen, reinterpret_cast<const void*>(&hk_light))) {
                ++n;
                LOGI("world events: lightning strike hooked (RDR.exe+0x%llX)", (unsigned long long)(uintptr_t(target) - g_base));
            }
        }
    } else {
        LOGI("world events: the game's lightning strike was not found");
    }
    g_active = n > 0;
}

bool active() { return g_active.load(); }

int take(Event* out, int max) {
    std::lock_guard<std::mutex> l(g_mu);
    int n = 0;
    for (; g_tail != g_head && n < max; ++g_tail) out[n++] = g_ring[g_tail % kRing];
    return n;
}

}  // namespace dsr1::worldfx
