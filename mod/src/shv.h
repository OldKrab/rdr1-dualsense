// ScriptHookRDR binding (Red Dead Redemption PC; imports resolved through scripthook/ScriptHookRDR.def) and native calls.
#pragma once

#include <windows.h>

#include <cstdint>
#include <cstring>
#include <type_traits>

extern "C" {
void shv_scriptRegister(HMODULE module, void (*main)());
void shv_scriptRegisterAdditionalThread(HMODULE module, void (*main)());
void shv_scriptUnregister(HMODULE module);
void shv_scriptWait(DWORD ms);
void shv_nativeInit(uint64_t hash);
void shv_nativePush64(uint64_t value);
uint64_t* shv_nativeCall();
int shv_worldGetAllActors(int* arr, int size);
uint64_t* shv_getGlobalPtr(int globalId);
uint8_t* shv_getScriptHandleBaseAddress(int handle);   // the game object behind a script handle (read only!)
void shv_drawText(float x, float y, const char* text, int r, int g, int b, int a, int font, float size, int justify);
}

namespace dsr1::shv {

using Actor = int;
using Ped = int;
using Player = int;
using Entity = int;
using Hash = uint32_t;

#pragma pack(push, 1)
// The 64-bit PC port's script vectors: each component in its own 8-byte slot (24 bytes - a packed 12-byte struct gets
// overrun). RDR1's world is Y-up: y is the height.
struct Vector3 {
    float x; uint32_t px_;
    float y; uint32_t py_;
    float z; uint32_t pz_;
};
#pragma pack(pop)

template <typename T>
inline void push(T v) {
    static_assert(sizeof(T) <= 8, "native args are at most 64 bit");
    uint64_t raw = 0;
    std::memcpy(&raw, &v, sizeof(T));
    shv_nativePush64(raw);
}

template <typename R, typename... Args>
inline R invoke(uint64_t hash, Args... args) {
    shv_nativeInit(hash);
    (push(args), ...);
    uint64_t* result = shv_nativeCall();
    if constexpr (std::is_void_v<R>) {
        (void)result;
    } else {
        R out;
        std::memcpy(&out, result, sizeof(R));
        return out;
    }
}

}  // namespace dsr1::shv
