#include "DevelopmentGraphics.h"
#include "../Diagnostics/Logger.h"
extern "C" __declspec(dllexport) unsigned ScriptHookVCEProductionGraphicsV1() noexcept {
    return 1;
}
// Normal C++ linkage, matching the real SDK. Exact ordinals are supplied by the
// export definition, rather than inferred from linker sorting.
int createTexture(const char *filename) noexcept {
    try {
        auto &backend = scripthookv_ce::graphics::DevelopmentGraphicsInstance().Backend();
        return filename && backend.BindScriptOwner() ? backend.Create(filename) : -1;
    } catch (...) {
        return -1;
    }
}
void drawTexture(int id, int index, int level, int duration, float sx, float sy, float cx, float cy, float px, float py,
                 float rotation, float aspect, float r, float g, float b, float a) noexcept {
    try {
        auto &backend = scripthookv_ce::graphics::DevelopmentGraphicsInstance().Backend();
        backend.Draw(id, index, level, duration, {{sx, sy, cx, cy, px, py, rotation, aspect, r, g, b, a}},
                     GetTickCount());
    } catch (...) {
    }
}
void presentCallbackRegister(scripthookv_ce::graphics::PresentCallback callback) noexcept {
    try {
        if (!scripthookv_ce::graphics::DevelopmentGraphicsInstance().Backend().Register(callback))
            OutputDebugStringA("ScriptHookV CE graphics registration rejected; duplicate/invalid/full/stopping\n");
    } catch (...) {
    }
}
void presentCallbackUnregister(scripthookv_ce::graphics::PresentCallback callback) noexcept {
    // SDK detach is under loader lock. Retire without waiting; callback code is
    // pinned and in-flight invocation may complete. Shutdown drains separately.
    scripthookv_ce::graphics::DevelopmentGraphicsInstance().Backend().RequestUnregister(callback);
}
