#pragma once
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <vector>
#include <string>
#include <string_view>
#include <memory>
#include <mutex>
#include <cstdint>
#include <atomic>
#include <condition_variable>
namespace scripthookv_ce::graphics {
class Compositor;
struct RenderQuad;
using PresentCallback = void (*)(void *);
struct DrawParameters {
    std::array<float, 12> values{};
};
struct DrawSlot {
    int level{};
    std::uint32_t deadline{};
    DrawParameters parameters{};
};
static_assert(sizeof(DrawSlot) == 56);
struct Command {
    int texture{}, index{};
    DrawSlot slot{};
};
enum class ResourceState {
    Pending,
    Ready,
    Failed
};
struct Admission {
    bool (*script)(void *) noexcept {};
    void *context{};
};
struct CallbackPolicy {
    bool (*moduleActive)(void *, HMODULE) noexcept {};
    bool (*invoke)(void *, PresentCallback, void *) noexcept {};
    void (*fault)(void *, HMODULE) noexcept {};
    void *context{};
};
// Backend only: no GTA discovery, hook, scheduler, native API or production
// export registration. The existing adapter supplies presentation admission.
class Runtime final {
    using TexturePtr = Microsoft::WRL::ComPtr<ID3D11Texture2D>;
    struct Texture {
        int id{};
        std::string path;
        ResourceState state{};
        TexturePtr gpu;
        // Runtime owns the decoded image, not a plugin buffer or a reopened
        // filename. Device recreation reuploads the same image under the same ID.
        std::vector<unsigned char> pixels;
        UINT width{}, height{};
        std::vector<unsigned char> encoded;
        bool contentLoaded{};
        std::uint64_t generation{};
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
        std::array<DrawSlot, 64> slots{};
    };
    // Published nodes stay stable until Runtime destruction. Detach retirement
    // needs neither an allocation nor the render/resource mutex.
    struct Registration {
        PresentCallback function{};
        HMODULE module{};
        Registration *next{};
        std::atomic<bool> retired{};
        bool processed{}, accepted{};
    };
    struct Callback {
        PresentCallback function{};
        std::uint64_t ticket{};
        HMODULE module{};
        Registration *registration{};
    };
    Admission m_admission;
    Admission m_presentAdmission;
    DWORD m_scriptOwner{}, m_renderOwner{};
    std::mutex m_mutex;
    std::condition_variable_any m_drained;
    PresentCallback m_executing{};
    bool m_rendering{};
    std::vector<std::unique_ptr<Texture>> m_textures;
    std::vector<Callback> m_callbacks;
    std::vector<Callback> m_dispatchScratch;
    std::uint64_t m_ticket{};
    std::vector<HMODULE> m_quarantined;
    CallbackPolicy m_callbackPolicy;
    std::atomic<bool> m_stopRequested{};
    std::atomic<bool> m_hasPendingRegistrations{};
    std::atomic<Registration *> m_registrations{};
    std::uint64_t m_nextId{};
    std::atomic<bool> m_enabled{}, m_stopped{};
    bool m_dispatching{};
    std::atomic<bool> m_resourceWork{};
    std::atomic<std::uint64_t> m_preparedGeneration{1};
    std::atomic<unsigned> m_callbackRequests{};
    std::atomic<std::uint32_t> m_drawDeadline{};
    std::vector<Command> m_commandScratch;
    std::vector<RenderQuad> m_quadScratch;
    void FillCommandsLocked(std::uint32_t, std::vector<Command> &);
    std::atomic<std::uint64_t> m_textureGeneration{1};
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    Microsoft::WRL::ComPtr<ID3D11Device> m_device;
    std::unique_ptr<Compositor> m_compositor;
    static thread_local unsigned s_presentDepth;
    bool Script() const noexcept;
    Texture *Find(int, bool currentGeneration = true) noexcept;
    bool Insert(Registration &);
    void FlushPending();
    // Caller owns m_mutex; these helpers never acquire it again.
    void RevokeModuleLocked(HMODULE);
    bool ReloadTexturesLocked();
    bool ReleaseDeviceResourcesLocked();
    void RetireReloadedTexturesLocked();
    std::vector<Command> CommandsLocked(std::uint32_t now);

  public:
    explicit Runtime(Admission admission, CallbackPolicy callbacks = {}) noexcept;
    ~Runtime();
    int Create(std::string_view filename);
    bool Draw(int id, int index, int level, int duration, const DrawParameters &, std::uint32_t now);
    bool Pump(ID3D11Device *); // explicit render owner; WIC decode/cached upload
    enum class FrameWork { Blocked, Idle, CallbacksOnly, Required };
    bool ResourcesRequested() const noexcept {
        return m_resourceWork.load(std::memory_order_acquire) ||
            m_textureGeneration.load(std::memory_order_acquire) != m_preparedGeneration.load(std::memory_order_acquire);
    }
    bool HasRequestedWork(std::uint32_t now) const noexcept {
        return m_textureGeneration.load(std::memory_order_acquire) != m_preparedGeneration.load(std::memory_order_acquire) ||
               m_resourceWork.load(std::memory_order_acquire) ||
               m_callbackRequests.load(std::memory_order_acquire) ||
               now < m_drawDeadline.load(std::memory_order_acquire);
    }
    FrameWork Work(std::uint32_t now); // observation only; no GPU retirement here
    std::vector<Command> Commands(std::uint32_t now);
    ResourceState State(int);
    bool Readback(int, std::vector<unsigned char> &, unsigned &width, unsigned &height);
    bool Register(PresentCallback);
    bool Unregister(PresentCallback);
    bool RequestUnregister(PresentCallback) noexcept; // nonblocking loader-lock path
    void RevokeModule(HMODULE);
    void RejectInactiveModules();
    void RequestStop() noexcept {
        m_stopRequested.store(true, std::memory_order_release);
    }
    void EnablePresent(bool);
    bool ConfigurePresentAdmission(Admission);
    bool Dispatch(void *swapChain, unsigned presentFlags);
    bool DispatchIsolated(ID3D11Device *, ID3D11DeviceContext *, void *swapChain, unsigned flags);
    bool Render(ID3D11DeviceContext *, ID3D11RenderTargetView *, std::uint32_t now, void *swapChain, unsigned flags);
    bool ReloadTextures();                 // render owner; invalidates IDs, retains callbacks
    bool ReleaseDeviceResources();         // render owner; retains IDs/CPU images/slots
    void RequestScriptReload() noexcept;   // notification only; owner retires GPU data
    bool Shutdown(DWORD timeoutMs = 1000); // render owner; bounded callback drain
    bool BindScriptOwner();                // called only at an admitted script entry, never DllMain
    static bool InsidePresent() noexcept {
        return s_presentDepth != 0;
    }
};
} // namespace scripthookv_ce::graphics
