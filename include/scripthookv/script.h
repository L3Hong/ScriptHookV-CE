#pragma once
#include <windows.h>
#include <cstdint>
#include <cstddef>

#if defined(SCRIPTHOOKV_CE_BUILD)
#define SCRIPTHOOKV_API __declspec(dllexport)
#else
#define SCRIPTHOOKV_API __declspec(dllimport)
#endif

extern "C" {
using ScriptFunction = void (*)();

struct alignas(16) scrNativeCallContext {
    void *m_pReturn;
    std::uint32_t m_nArgCount;
    void *m_pArgs;
    std::uint32_t m_nDataCount;
    // RAGE handlers reserve vector temporaries after the fixed context header.
    // Compatibility code performs the verified vector result copy-back.
    std::uint64_t m_vectorSpace[12]; // four pointers + four 16-byte temporaries
};

SCRIPTHOOKV_API void scriptRegister(HMODULE module, void (*func)());
SCRIPTHOOKV_API void scriptRegisterAdditionalThread(HMODULE module, void (*func)());
SCRIPTHOOKV_API void scriptUnregister(HMODULE module);
SCRIPTHOOKV_API void scriptWait(std::uint32_t ms);
SCRIPTHOOKV_API void nativeInit(std::uint64_t hash);
SCRIPTHOOKV_API void nativePush64(std::uint64_t value);
SCRIPTHOOKV_API std::uint64_t *nativeCall();
SCRIPTHOOKV_API std::uint64_t *getGlobalPtr(std::int32_t id);
SCRIPTHOOKV_API int getGameVersion();
struct GameVersionInfo {
    std::uint16_t major, minor, build, revision;
};
static_assert(sizeof(GameVersionInfo) == 8);
SCRIPTHOOKV_API GameVersionInfo getGameVersionInfo();
SCRIPTHOOKV_API bool scriptsAreLaunchedUsingReloading();
SCRIPTHOOKV_API bool nativeCanExecuteInThisContext();
using KeyboardHandler = void (*)(DWORD, WORD, BYTE, BOOL, BOOL, BOOL, BOOL);
SCRIPTHOOKV_API void keyboardHandlerRegister(KeyboardHandler);
SCRIPTHOOKV_API void keyboardHandlerUnregister(KeyboardHandler);
SCRIPTHOOKV_API std::uint8_t *getScriptHandleBaseAddress(std::int32_t handle);
SCRIPTHOOKV_API int worldGetAllPeds(std::int32_t *arr, std::int32_t arrSize);
SCRIPTHOOKV_API int worldGetAllVehicles(std::int32_t *arr, std::int32_t arrSize);
SCRIPTHOOKV_API int worldGetAllObjects(std::int32_t *arr, std::int32_t arrSize);
SCRIPTHOOKV_API int worldGetAllPickups(std::int32_t *arr, std::int32_t arrSize);
}

static_assert(offsetof(scrNativeCallContext, m_pArgs) == 16);
static_assert(offsetof(scrNativeCallContext, m_pReturn) == 0);
static_assert(offsetof(scrNativeCallContext, m_nArgCount) == 8);
static_assert(offsetof(scrNativeCallContext, m_nDataCount) == 24);
static_assert(offsetof(scrNativeCallContext, m_vectorSpace) == 32);
static_assert(sizeof(scrNativeCallContext) == 128, "Unexpected x64 native call context ABI size");
static_assert(alignof(scrNativeCallContext) == 16);
