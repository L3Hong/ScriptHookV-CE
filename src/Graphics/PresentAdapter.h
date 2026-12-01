#pragma once
#include "GraphicsRuntime.h"
#include <dxgi.h>
#include <utility>
namespace scripthookv_ce::graphics {
// No discovery or hook installation. A caller must supply an independently
// validated exact-build identity AND a fresh presentation/lifetime admission.
// Neither a borrowed pointer nor an overlay signer establishes this admission.
struct PresentPolicy {
    std::array<std::uint8_t, 32> fingerprint{};
    std::array<std::uint16_t, 4> version{};
    bool (*admit)(void *, IDXGISwapChain *, DWORD) noexcept {};
    std::uint64_t (*epoch)(void *) noexcept {};
    void *context{};
};
class PresentAdapter final {
    Runtime &m_runtime;
    PresentPolicy m_policy;
    struct State {
        Microsoft::WRL::ComPtr<IDXGISwapChain> chain;
        Microsoft::WRL::ComPtr<ID3D11Device> device;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
        bool ready{};
        std::uint64_t epoch{}, resetRevision{1};
        void Swap(State &other) noexcept {
            chain.Swap(other.chain);
            device.Swap(other.device);
            context.Swap(other.context);
            std::swap(ready, other.ready);
            std::swap(epoch, other.epoch);
            std::swap(resetRevision, other.resetRevision);
        }
    } m_state;
    // One operation owns the state outside the mutex. Other entries forward;
    // resize/shutdown reject rather than touching that operation's resources.
    struct Lease {
        PresentAdapter &adapter;
        State state;
        PresentPolicy policy{};
        bool active{};
        explicit Lease(PresentAdapter &value) : adapter(value) {}
        Lease(const Lease &) = delete;
        Lease &operator=(const Lease &) = delete;
        // Caller holds m_mutex. Swap transfers ownership without COM calls.
        void BeginLocked() noexcept {
            adapter.m_active = true;
            adapter.m_state.Swap(state);
            policy = adapter.m_policy;
            active = true;
        }
        ~Lease() {
            if (active) {
                std::lock_guard guard(adapter.m_mutex);
                adapter.m_state.Swap(state);
                adapter.m_active = false;
            }
        }
    };
    std::atomic<DWORD> m_owner{};
    bool m_active{}, m_stopped{}, m_resetActive{}, m_resetPending{};
    DWORD m_resetOwner{}; // guarded by m_mutex; only the acquiring thread releases
    mutable std::mutex m_mutex;
    std::atomic<bool> m_stopRequested{};
    std::atomic<std::uint64_t> m_resetRevision{1};
    bool Admitted(const PresentPolicy &, IDXGISwapChain *) const noexcept;
    bool Bind(State &, IDXGISwapChain *);
    bool Invalidate(State &);

  public:
    using Forward = HRESULT(STDMETHODCALLTYPE *)(IDXGISwapChain *, UINT, UINT);
    using ResizeForward = HRESULT(STDMETHODCALLTYPE *)(IDXGISwapChain *, UINT, UINT, UINT, DXGI_FORMAT, UINT);
    // A cooperating application keeps its normal Present/Resize call between
    // construction and Complete. These scopes never discover/call a detour.
    class ApplicationFrame final {
        PresentAdapter &adapter;
        Lease lease;
        Microsoft::WRL::ComPtr<IDXGISwapChain> chain;
        bool admitted{}, bound{}, completed{};

      public:
        ApplicationFrame(PresentAdapter &, IDXGISwapChain *, UINT flags, std::uint32_t now);
        ~ApplicationFrame();
        ApplicationFrame(const ApplicationFrame &) = delete;
        void Complete(HRESULT) noexcept;
        bool ResourcesReady() const noexcept {
            return completed && admitted && lease.state.ready;
        }
    };
    class ApplicationResize final {
        PresentAdapter &adapter;
        Lease lease;
        Microsoft::WRL::ComPtr<IDXGISwapChain> chain;
        bool admitted{}, completed{};

      public:
        ApplicationResize(PresentAdapter &, IDXGISwapChain *);
        ~ApplicationResize();
        ApplicationResize(const ApplicationResize &) = delete;
        void Complete(HRESULT) noexcept;
    };
    PresentAdapter(Runtime &runtime, PresentPolicy policy) : m_runtime(runtime), m_policy(policy) {}
    HRESULT Present(IDXGISwapChain *, UINT syncInterval, UINT flags, Forward, std::uint32_t now) noexcept;
    HRESULT Resize(IDXGISwapChain *, UINT, UINT, UINT, DXGI_FORMAT, UINT, ResizeForward) noexcept;
    bool BeforeResize(IDXGISwapChain *);
    // Notification only. The admitted render owner retires GPU resources before
    // the next frame; callers must separately exclude the actual reset body.
    void RequestDeviceReset() noexcept {
        if (m_resetRevision.fetch_add(1, std::memory_order_acq_rel) == UINT64_MAX)
            RequestStop();
    }
    // Explicit host preparation, NOT a ResizeBuffers invocation. Closes new
    // resource admission without waiting for a callback (including ourselves).
    // Owner later calls Begin after the admitted operation returns; only a
    // successful Begin authorizes the host's separately owned destructive call.
    bool RequestDeviceResetDrain() noexcept;
    bool BeginDeviceResetExclusion();
    // Foreign/unpaired release fails without reopening callback admission.
    bool EndDeviceResetExclusion() noexcept;
    void RequestStop() noexcept {
        m_stopRequested.store(true, std::memory_order_release);
        m_runtime.RequestStop();
    }
    bool Shutdown();
    bool RetireGeneration(IDXGISwapChain *);
    DWORD Owner() const noexcept {
        return m_owner.load(std::memory_order_acquire);
    }
    bool ConfigurePolicy(PresentPolicy);
};
} // namespace scripthookv_ce::graphics
