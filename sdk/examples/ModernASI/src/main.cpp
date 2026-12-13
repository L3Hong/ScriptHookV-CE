#include <scripthookv/script.h>
#include <scripthookv_ce/modern_sdk.h>

namespace {
// Replace only with a verified modern hash whose contract takes one argument.
// Zero leaves native invocation disabled in this starter.
volatile std::uint64_t configuredModernHash = 0;
void ScriptMain() {
    ShceModernRuntimeInfoV1 info{};
    info.structSize = static_cast<std::uint32_t>(sizeof(info));
    if (shceQueryModernRuntimeInfoV1(&info) && info.apiVersion == 1 && info.shceLoaded) {
        const auto hash = configuredModernHash;
        if (hash && shceModernNativeInitV1(hash, 1u) && shceModernNativePush64V1(0)) {
            const auto* result = shceModernNativeCallV1();
            (void)result;
        }
    }
    for (;;) scriptWait(0);
}
}
BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        scriptRegister(module, ScriptMain);
    } else if (reason == DLL_PROCESS_DETACH) scriptUnregister(module);
    return TRUE;
}
