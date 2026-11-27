#include "footsteps.h"

#include "common.h"
#include "log.h"

#include <windows.h>

#include <atomic>
#include <cstring>
#include <iterator>

namespace dsr1::footsteps {

namespace {

// void __fastcall audCreature::TriggerFootstep(uint8_t* ent, int stepType, FootstepParams* p)
//   push rbp / push rbx / push rsi / push rdi / lea rbp,[rsp-128h] / sub rsp,228h / cmp qword [r8+18h],0 / mov rsi,r8
const int kPat[] = {0x40, 0x55, 0x53, 0x56, 0x57, 0x48, 0x8D, 0xAC, 0x24, 0xD8, 0xFE, 0xFF, 0xFF, 0x48,
                    0x81, 0xEC, 0x28, 0x02, 0x00, 0x00, 0x49, 0x83, 0x78, 0x18, 0x00, 0x49, 0x8B, 0xF0};
constexpr size_t kStolen = 20;  // the 5 whole instructions under the 14-byte jump (none RIP-relative)

using TriggerFn = void(__fastcall*)(uint8_t*, int, uint8_t*);
TriggerFn g_orig = nullptr;
std::atomic<bool> g_active{false};
std::atomic<uint32_t> g_player{0}, g_mount{0};

// single producer (the game's audio update) / single consumer (our script tick)
constexpr uint32_t kRing = 64;
Step g_ring[kRing];
std::atomic<uint32_t> g_head{0}, g_tail{0};

uint8_t* find_unique(const int* pat, size_t n) {
    auto* base = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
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

// A step the game has just played: the actor's foot, gait and ground, if it is the player or the ridden horse.
void record(uint8_t* ent, int type, int foot) {
    uint8_t* owner = *reinterpret_cast<uint8_t**>(ent + 0x840);
    if (!owner) return;
    uint8_t* actor = *reinterpret_cast<uint8_t**>(owner + 0x10);
    if (!actor) return;
    const uint32_t h = *reinterpret_cast<uint32_t*>(actor + 0x188);
    if (h == 0 || (h != g_player.load(std::memory_order_relaxed) && h != g_mount.load(std::memory_order_relaxed))) return;
    uint8_t* info = *reinterpret_cast<uint8_t**>(actor + 0xB0);
    uint8_t* ground = *reinterpret_cast<uint8_t**>(actor + 0x88);
    const uint32_t head = g_head.load(std::memory_order_relaxed);
    if (head - g_tail.load(std::memory_order_acquire) >= kRing) return;   // full: nobody is reading
    g_ring[head % kRing] = {now_s(), h, foot, type, info ? *reinterpret_cast<int32_t*>(info + 0xA3C) : -1,
                            ground ? *reinterpret_cast<uint32_t*>(ground + 0x6F8) : 0};
    g_head.store(head + 1, std::memory_order_release);
}

// The game decides inside the call what a plant (types 0..3) becomes: dropped (the same foot less than 0.15 s ago), a
// scuff (too soon for the gait - uneven ground makes its contact check fire twice for one footfall) or a step. Every
// result but those two stores the entity clock (ent+0x630) as the foot's last step (ent+0x700 + 4 * foot) - so a
// step is a plant after which that time changed to now.
void __fastcall hk_trigger(uint8_t* ent, int type, uint8_t* p) {
    int foot = -1;
    float before = 0;
    if (ent && p && type >= 0 && type <= 3) {
        foot = *reinterpret_cast<int32_t*>(p + 0x04);
        if (foot >= 0 && foot <= 3) before = *reinterpret_cast<float*>(ent + 0x700 + 4 * foot);
        else foot = -1;
    }
    g_orig(ent, type, p);
    if (foot < 0) return;
    const float now = *reinterpret_cast<float*>(ent + 0x630), after = *reinterpret_cast<float*>(ent + 0x700 + 4 * foot);
    if (after != before && after == now) record(ent, type, foot);
}

}  // namespace

void install() {
    // the offsets the hook follows (entity, owner, actor, ground) are this exe build's: on another build no hook
    auto* b = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS*>(b + reinterpret_cast<IMAGE_DOS_HEADER*>(b)->e_lfanew);
    if (nt->FileHeader.TimeDateStamp != 0x673783F3) {
        LOGI("footsteps: unknown game build - steps come from the skeleton");
        return;
    }
    uint8_t* target = find_unique(kPat, std::size(kPat));
    if (!target) {
        LOGI("footsteps: the game's footstep call was not found (another game version?) - steps come from the skeleton");
        return;
    }
    auto* tramp = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!tramp) return;
    const uint8_t jmp[6] = {0xFF, 0x25, 0, 0, 0, 0};   // jmp [rip+0] ; then the 8-byte address
    std::memcpy(tramp, target, kStolen);
    std::memcpy(tramp + kStolen, jmp, 6);
    const uint64_t back = uint64_t(target + kStolen);
    std::memcpy(tramp + kStolen + 6, &back, 8);
    g_orig = reinterpret_cast<TriggerFn>(tramp);
    uint8_t patch[kStolen];
    std::memset(patch, 0x90, sizeof patch);
    std::memcpy(patch, jmp, 6);
    const uint64_t to = uint64_t(&hk_trigger);
    std::memcpy(patch + 6, &to, 8);
    DWORD old = 0;
    if (!VirtualProtect(target, kStolen, PAGE_EXECUTE_READWRITE, &old)) {
        LOGE("footsteps: could not hook the game's footstep call (%lu)", GetLastError());
        return;
    }
    std::memcpy(target, patch, kStolen);
    VirtualProtect(target, kStolen, old, &old);
    FlushInstructionCache(GetCurrentProcess(), target, kStolen);
    g_active = true;
    LOGI("footsteps: steps and hoofbeats come from the game's footstep call (RDR.exe+0x%llX)",
         (unsigned long long)(target - reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr))));
}

bool active() { return g_active.load(); }

void watch(uint32_t player, uint32_t mount) {
    g_player.store(player, std::memory_order_relaxed);
    g_mount.store(mount, std::memory_order_relaxed);
}

int take(Step* out, int max) {
    uint32_t tail = g_tail.load(std::memory_order_relaxed);
    const uint32_t head = g_head.load(std::memory_order_acquire);
    int n = 0;
    for (; tail != head && n < max; ++tail) out[n++] = g_ring[tail % kRing];
    g_tail.store(tail, std::memory_order_release);
    return n;
}

}  // namespace dsr1::footsteps
