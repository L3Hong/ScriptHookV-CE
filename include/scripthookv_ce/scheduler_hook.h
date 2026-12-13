#pragma once
#include <windows.h>
#include <cstdint>
// Private scheduler lifecycle interface; not part of the public SDK.
// Validator must be process-lifetime resident, read-only, noexcept, and return
// false unless Story Mode is independently established. NULL fails closed.
using ScriptHookVCEStoryModeValidator = bool(__cdecl *)() noexcept;
#define SCRIPTHOOKV_CE_HOOK_API
extern "C" {
// May be armed from a controller/worker: performs no GTA calls and requires no
// script TLS. WAIT discovery and installation occur on a verified pool dispatch.
// Its validator may run on a worker: inspect memory only; never call GTA APIs.
SCRIPTHOOKV_CE_HOOK_API bool __cdecl ScriptHookVCEArmStoryModeBootstrapV1(ScriptHookVCEStoryModeValidator) noexcept;
SCRIPTHOOKV_CE_HOOK_API std::uint32_t __cdecl ScriptHookVCEBootstrapStatusV1() noexcept;
SCRIPTHOOKV_CE_HOOK_API bool __cdecl ScriptHookVCEInstallStoryModeSchedulerV1(ScriptHookVCEStoryModeValidator) noexcept;
SCRIPTHOOKV_CE_HOOK_API void __cdecl ScriptHookVCEStopSchedulerV1() noexcept;
SCRIPTHOOKV_CE_HOOK_API bool __cdecl ScriptHookVCERemoveSchedulerV1() noexcept;
SCRIPTHOOKV_CE_HOOK_API std::uint32_t __cdecl ScriptHookVCESchedulerStatusV1() noexcept;
}
#undef SCRIPTHOOKV_CE_HOOK_API
