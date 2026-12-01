#pragma once
// Independently declared, verified Blade x64 graphics ABI. C++ linkage matters:
// these four names have original ordinals 1, 2, 13 and 14 respectively.
// Keep this outside script.h's internal extern "C" compatibility aliases.
#if defined(SCRIPTHOOKV_CE_BUILD)
#define SCRIPTHOOKV_CE_GRAPHICS_SDK_API __declspec(dllexport)
#else
#define SCRIPTHOOKV_CE_GRAPHICS_SDK_API __declspec(dllimport)
#endif

using PresentCallback = void (*)(void *swapChain);

SCRIPTHOOKV_CE_GRAPHICS_SDK_API int createTexture(const char *filename);
SCRIPTHOOKV_CE_GRAPHICS_SDK_API void drawTexture(int id, int index, int level, int time, float sizeX, float sizeY,
                                                 float centerX, float centerY, float posX, float posY, float rotation,
                                                 float screenHeightScaleFactor, float r, float g, float b, float a);
SCRIPTHOOKV_CE_GRAPHICS_SDK_API void presentCallbackRegister(PresentCallback callback);
SCRIPTHOOKV_CE_GRAPHICS_SDK_API void presentCallbackUnregister(PresentCallback callback);

#undef SCRIPTHOOKV_CE_GRAPHICS_SDK_API
