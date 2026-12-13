# Frozen runtime exports

Historical SDK entry points retain ordinals 1–24. The four versioned modern SDK functions use ordinals 140–143. Other exports include compatibility aliases and production-policy markers. This inventory is not a claim of additional stable SDK functions.

| Ordinal | Export name |
|---:|---|
| 1 | `?createTexture@@YAHPEBD@Z` |
| 2 | `?drawTexture@@YAXHHHHMMMMMMMMMMMM@Z` |
| 3 | `?getGameVersion@@YA?AW4eGameVersion@@XZ` |
| 4 | `?getGameVersionInfo@@YA?AUGameVersionInfo@@XZ` |
| 5 | `?getGlobalPtr@@YAPEA_KH@Z` |
| 6 | `?getScriptHandleBaseAddress@@YAPEAEH@Z` |
| 7 | `?keyboardHandlerRegister@@YAXP6AXKGEHHHH@Z@Z` |
| 8 | `?keyboardHandlerUnregister@@YAXP6AXKGEHHHH@Z@Z` |
| 9 | `?nativeCall@@YAPEA_KXZ` |
| 10 | `?nativeCanExecuteInThisContext@@YA_NXZ` |
| 11 | `?nativeInit@@YAX_K@Z` |
| 12 | `?nativePush64@@YAX_K@Z` |
| 13 | `?presentCallbackRegister@@YAXP6AXPEAX@Z@Z` |
| 14 | `?presentCallbackUnregister@@YAXP6AXPEAX@Z@Z` |
| 15 | `?scriptRegister@@YAXPEAUHINSTANCE__@@P6AXXZ@Z` |
| 16 | `?scriptRegisterAdditionalThread@@YAXPEAUHINSTANCE__@@P6AXXZ@Z` |
| 17 | `?scriptUnregister@@YAXP6AXXZ@Z` |
| 18 | `?scriptUnregister@@YAXPEAUHINSTANCE__@@@Z` |
| 19 | `?scriptWait@@YAXK@Z` |
| 20 | `?scriptsAreLaunchedUsingReloading@@YA_NXZ` |
| 21 | `?worldGetAllObjects@@YAHPEAHH@Z` |
| 22 | `?worldGetAllPeds@@YAHPEAHH@Z` |
| 23 | `?worldGetAllPickups@@YAHPEAHH@Z` |
| 24 | `?worldGetAllVehicles@@YAHPEAHH@Z` |
| 25 | `ScriptHookVCEProductionGraphicsV1` |
| 26 | `ScriptHookVCEProductionPoolsV1` |
| 102 | `scriptRegister` |
| 103 | `scriptRegisterAdditionalThread` |
| 104 | `scriptUnregister` |
| 105 | `scriptWait` |
| 106 | `nativeInit` |
| 107 | `nativePush64` |
| 108 | `nativeCall` |
| 109 | `getGlobalPtr` |
| 110 | `getGameVersion` |
| 111 | `getGameVersionInfo` |
| 112 | `scriptsAreLaunchedUsingReloading` |
| 113 | `nativeCanExecuteInThisContext` |
| 114 | `keyboardHandlerRegister` |
| 115 | `keyboardHandlerUnregister` |
| 116 | `getScriptHandleBaseAddress` |
| 117 | `worldGetAllPeds` |
| 118 | `worldGetAllVehicles` |
| 119 | `worldGetAllObjects` |
| 120 | `worldGetAllPickups` |
| 126 | `ScriptHookVCEProductionPolicyV1` |
| 131 | `scriptUnregisterFunction` |
| 140 | `shceQueryModernRuntimeInfoV1` |
| 141 | `shceModernNativeInitV1` |
| 142 | `shceModernNativePush64V1` |
| 143 | `shceModernNativeCallV1` |
