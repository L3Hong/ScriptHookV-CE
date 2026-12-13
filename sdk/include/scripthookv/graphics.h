#pragma once

using PresentCallback = void (*)(void *swapChain);

__declspec(dllimport) int createTexture(const char *filename);
__declspec(dllimport) void drawTexture(int id, int index, int level, int time, float sizeX, float sizeY, float centerX,
                                       float centerY, float posX, float posY, float rotation,
                                       float screenHeightScaleFactor, float red, float green, float blue, float alpha);
__declspec(dllimport) void presentCallbackRegister(PresentCallback callback);
__declspec(dllimport) void presentCallbackUnregister(PresentCallback callback);
