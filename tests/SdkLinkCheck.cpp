#include <scripthookv/script.h>
#include <scripthookv/graphics.h>
#include <scripthookv_ce/modern_sdk.h>

// This module is linked but never loaded or executed. Referencing every SDK
// declaration checks decorated names and the generated import library, including
// both scriptUnregister overloads, without invoking the runtime outside GTA.
extern "C" __declspec(dllexport) void VerifySdkLinkage() {
    scriptRegister(nullptr, nullptr);
    scriptRegisterAdditionalThread(nullptr, nullptr);
    scriptUnregister(static_cast<ScriptFunction>(nullptr));
    scriptUnregister(static_cast<HMODULE>(nullptr));
    scriptWait(0);
    nativeInit(0);
    nativePush64(0);
    (void)nativeCall();
    (void)getGlobalPtr(0);
    (void)getGameVersion();
    (void)getGameVersionInfo();
    (void)scriptsAreLaunchedUsingReloading();
    (void)nativeCanExecuteInThisContext();
    keyboardHandlerRegister(nullptr);
    keyboardHandlerUnregister(nullptr);
    (void)getScriptHandleBaseAddress(0);
    (void)worldGetAllPeds(nullptr, 0);
    (void)worldGetAllVehicles(nullptr, 0);
    (void)worldGetAllObjects(nullptr, 0);
    (void)worldGetAllPickups(nullptr, 0);
    (void)createTexture("");
    drawTexture(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    presentCallbackRegister(nullptr);
    presentCallbackUnregister(nullptr);
    ShceModernRuntimeInfoV1 info{};
    info.structSize = sizeof(info);
    (void)shceQueryModernRuntimeInfoV1(&info);
    (void)shceModernNativeInitV1(0, 0);
    (void)shceModernNativePush64V1(0);
    (void)shceModernNativeCallV1();
}
