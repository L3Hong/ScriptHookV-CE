#pragma once

#include <windows.h>
#include <cstdint>

// C++ linkage and Windows integer types preserve the existing x64 ABI.
#define SCRIPTHOOKV_API __declspec(dllimport)

using ScriptFunction = void (*)();
using KeyboardHandler = void (*)(DWORD, WORD, BYTE, BOOL, BOOL, BOOL, BOOL);
using Hash = std::uint64_t;
using Entity = int;
using Ped = int;
using Vehicle = int;
using Object = int;
using Pickup = int;

enum eGameVersion : int {
    VER_UNKNOWN = -1,
    VER_1_0_3889_0 = 102
};

struct GameVersionInfo {
    std::uint16_t major, minor, build, revision;
};

struct alignas(8) Vector3 {
    float x;
    std::uint32_t reservedX;
    float y;
    std::uint32_t reservedY;
    float z;
    std::uint32_t reservedZ;
};
static_assert(sizeof(GameVersionInfo) == 8);
static_assert(sizeof(Vector3) == 24 && alignof(Vector3) == 8);

SCRIPTHOOKV_API void scriptRegister(HMODULE module, ScriptFunction function);
SCRIPTHOOKV_API void scriptRegisterAdditionalThread(HMODULE module, ScriptFunction function);
SCRIPTHOOKV_API void scriptUnregister(ScriptFunction function);
SCRIPTHOOKV_API void scriptUnregister(HMODULE module);
SCRIPTHOOKV_API void scriptWait(DWORD milliseconds);
SCRIPTHOOKV_API void nativeInit(std::uint64_t hash);
SCRIPTHOOKV_API void nativePush64(std::uint64_t value);
SCRIPTHOOKV_API std::uint64_t* nativeCall();
SCRIPTHOOKV_API std::uint64_t* getGlobalPtr(int index);
SCRIPTHOOKV_API eGameVersion getGameVersion();
SCRIPTHOOKV_API GameVersionInfo getGameVersionInfo();
SCRIPTHOOKV_API bool scriptsAreLaunchedUsingReloading();
SCRIPTHOOKV_API bool nativeCanExecuteInThisContext();
SCRIPTHOOKV_API void keyboardHandlerRegister(KeyboardHandler function);
SCRIPTHOOKV_API void keyboardHandlerUnregister(KeyboardHandler function);
SCRIPTHOOKV_API unsigned char* getScriptHandleBaseAddress(int handle);
SCRIPTHOOKV_API int worldGetAllPeds(int* handles, int capacity);
SCRIPTHOOKV_API int worldGetAllVehicles(int* handles, int capacity);
SCRIPTHOOKV_API int worldGetAllObjects(int* handles, int capacity);
SCRIPTHOOKV_API int worldGetAllPickups(int* handles, int capacity);

#undef SCRIPTHOOKV_API
