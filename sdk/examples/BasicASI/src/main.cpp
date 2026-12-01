#include <scripthookv/script.h>

namespace {
void ScriptMain() {
    for (;;) {
        // Add script code here. Yield before the next iteration.
        scriptWait(0);
    }
}
} // namespace

BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID) {
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        DisableThreadLibraryCalls(module);
        scriptRegister(module, ScriptMain);
        break;
    case DLL_PROCESS_DETACH:
        scriptUnregister(module);
        break;
    }
    return TRUE;
}
