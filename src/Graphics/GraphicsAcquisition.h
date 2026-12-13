#pragma once
#include "SwapChainHook.h"
#include <optional>
#include <new>
namespace scripthookv_ce::graphics {
// Session boundary only. Discovery/target authentication remains the provider's
// responsibility; no strategy may infer permission from an overlay name/signer.
enum class AcquisitionKind {
    VerifiedOwnedHook,
    CooperativeApplication
};
class GraphicsAcquisition {
  public:
    virtual ~GraphicsAcquisition() = default;
    virtual AcquisitionKind Kind() const noexcept = 0;
    virtual void RequestStop() noexcept = 0;
    virtual DWORD CleanupOwner() const = 0;
    virtual bool Stop(DWORD timeout) = 0;
};
class VerifiedOwnedAcquisition final : public GraphicsAcquisition {
    SwapChainHook hook;
    std::shared_ptr<GraphicsSession> session;

  public:
    explicit VerifiedOwnedAcquisition(std::shared_ptr<GraphicsSession> value) : session(std::move(value)) {}
    bool Install(IDXGISwapChain *chain, HookProof proof) {
        return hook.Install(chain, session, proof);
    }
    bool RetireGeneration() {
        return hook.RetireGenerationOnOwner();
    }
    AcquisitionKind Kind() const noexcept override {
        return AcquisitionKind::VerifiedOwnedHook;
    }
    void RequestStop() noexcept override {
        hook.RequestStop();
    }
    DWORD CleanupOwner() const override {
        return hook.CleanupOwner();
    }
    bool Stop(DWORD timeout) override {
        RequestStop();
        const auto owner = CleanupOwner();
        if (owner && owner != GetCurrentThreadId())
            return false;
        const auto removal = hook.RestoreAndDrain(timeout);
        if (removal == SwapChainHook::Removal::Restored)
            return hook.ReleaseOnOwner();
        return removal == SwapChainHook::Removal::NotInstalled && session->asi.backend.Shutdown(timeout);
    }
};
struct ApplicationGraphicsObjects {
    Microsoft::WRL::ComPtr<IDXGISwapChain> chain;
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    HWND window{};
};
// Internal, cooperating-host contract, NOT an SDK/plugin permission interface.
// Both callbacks must be ScriptHookVCE-owned code. Validate must establish the host's
// documented render boundary, selected chain, ownership and lifecycle epoch.
// No exact-3889 cooperating-host implementation is currently established.
struct ApplicationPresentationSource {
    std::shared_ptr<void> lifetime;
    void *context{};
    bool (*validate)(void *, IDXGISwapChain *, DWORD, std::uint64_t) noexcept {};
    std::uint64_t (*epoch)(void *) noexcept {};
};
class CooperativeOwnedAcquisition final : public GraphicsAcquisition {
    struct Record {
        std::mutex mutex;
        ApplicationGraphicsObjects objects;
        ApplicationPresentationSource source;
        std::shared_ptr<GraphicsSession> session;
        DWORD owner{};
        std::uint64_t epoch{};
        bool accepting{}, bound{}, stopped{};
    };
    Record *record{};
    static bool ApprovedCode(void *callback) {
        MEMORY_BASIC_INFORMATION page{};
        if (!callback || !VirtualQuery(callback, &page, sizeof page) || page.State != MEM_COMMIT ||
            page.Type != MEM_IMAGE || (page.Protect & (PAGE_GUARD | PAGE_NOACCESS)) ||
            (page.Protect & 255) != PAGE_EXECUTE_READ)
            return false;
        HMODULE own{}, provider{};
        return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                  reinterpret_cast<LPCWSTR>(&ApprovedCode), &own) &&
               GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                  reinterpret_cast<LPCWSTR>(callback), &provider) &&
               own == provider && own == page.AllocationBase;
    }
    bool Selected(IDXGISwapChain *chain, std::shared_ptr<GraphicsSession> &session) {
        if (!record)
            return false;
        ApplicationPresentationSource source;
        std::uint64_t epoch{};
        DWORD owner{};
        // A foreign thread must not acquire a potentially-last provider lifetime
        // reference which could later destruct its GPU context on that thread.
        {
            std::lock_guard lock(record->mutex);
            if (!record->accepting || record->objects.chain.Get() != chain || record->owner != GetCurrentThreadId())
                return false;
            source = record->source;
            epoch = record->epoch;
            owner = record->owner;
            session = record->session;
        }
        return owner == GetCurrentThreadId() && source.epoch(source.context) == epoch &&
               source.validate(source.context, chain, owner, epoch);
    }
    void RejectSelected(IDXGISwapChain *chain) {
        bool selected{};
        if (record) {
            std::lock_guard lock(record->mutex);
            selected = record->objects.chain.Get() == chain;
        }
        if (selected)
            RequestStop();
    }

  public:
    CooperativeOwnedAcquisition() {
        // Like existing hook records, abandoned GPU/context ownership must not
        // destruct on a foreign thread. Bounded records survive process teardown.
        static std::atomic<unsigned> count{};
        auto next = count.load();
        while (next < 32 && !count.compare_exchange_weak(next, next + 1)) {
        }
        if (next < 32)
            record = new (std::nothrow) Record;
    }
    ~CooperativeOwnedAcquisition() {
        RequestStop();
    }
    CooperativeOwnedAcquisition(const CooperativeOwnedAcquisition &) = delete;
    CooperativeOwnedAcquisition &operator=(const CooperativeOwnedAcquisition &) = delete;
    AcquisitionKind Kind() const noexcept override {
        return AcquisitionKind::CooperativeApplication;
    }
    bool Bind(const ApplicationGraphicsObjects &objects, ApplicationPresentationSource source,
              std::shared_ptr<GraphicsSession> session) {
        if (!record || !session || !source.lifetime || source.context != source.lifetime.get() ||
            !ApprovedCode(reinterpret_cast<void *>(source.validate)) ||
            !ApprovedCode(reinterpret_cast<void *>(source.epoch)))
            return false;
        const auto epoch = source.epoch(source.context);
        const auto owner = GetCurrentThreadId();
        if (!epoch || !objects.chain || !objects.device || !objects.context || !objects.window ||
            !source.validate(source.context, objects.chain.Get(), owner, epoch))
            return false;
        DWORD pid{};
        DXGI_SWAP_CHAIN_DESC desc{};
        Microsoft::WRL::ComPtr<ID3D11Device> device, contextDevice;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> immediate;
        if (!IsWindow(objects.window) || !GetWindowThreadProcessId(objects.window, &pid) ||
            pid != GetCurrentProcessId() || FAILED(objects.chain->GetDesc(&desc)) ||
            desc.OutputWindow != objects.window || FAILED(objects.chain->GetDevice(IID_PPV_ARGS(&device))) ||
            device.Get() != objects.device.Get() || objects.context->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE)
            return false;
        objects.context->GetDevice(&contextDevice);
        objects.device->GetImmediateContext(&immediate);
        if (contextDevice.Get() != device.Get() || immediate.Get() != objects.context.Get())
            return false;
        std::lock_guard lock(record->mutex);
        if (record->bound || record->stopped)
            return false;
        record->objects = objects;
        record->source = std::move(source);
        record->session = std::move(session);
        record->owner = owner;
        record->epoch = epoch;
        record->bound = record->accepting = true;
        return true;
    }
    // The application ALWAYS executes its own normal call, unchanged, between
    // Begin and Complete. We neither store nor invoke any Present target/relay.
    bool BeginPresent(std::optional<PresentAdapter::ApplicationFrame> &frame, IDXGISwapChain *chain, UINT flags,
                      std::uint32_t now) {
        if (frame)
            return false;
        std::shared_ptr<GraphicsSession> session;
        if (!Selected(chain, session)) {
            RejectSelected(chain);
            return false;
        }
        frame.emplace(session->adapter, chain, flags, now);
        return true;
    }
    bool BeginResize(std::optional<PresentAdapter::ApplicationResize> &resize, IDXGISwapChain *chain) {
        if (resize)
            return false;
        std::shared_ptr<GraphicsSession> session;
        if (!Selected(chain, session)) {
            RejectSelected(chain);
            return false;
        }
        resize.emplace(session->adapter, chain);
        return true;
    }
    void RequestStop() noexcept override {
        if (!record)
            return;
        std::shared_ptr<GraphicsSession> session;
        {
            std::lock_guard lock(record->mutex);
            record->accepting = false;
            session = record->session;
        }
        if (session)
            session->adapter.RequestStop();
    }
    DWORD CleanupOwner() const override {
        if (!record)
            return 0;
        std::lock_guard lock(record->mutex);
        return record->stopped ? 0 : record->owner;
    }
    bool Stop(DWORD timeout) override {
        (void)timeout;
        RequestStop();
        if (!record)
            return true;
        std::shared_ptr<GraphicsSession> session;
        {
            std::lock_guard lock(record->mutex);
            if (record->stopped)
                return true;
            if (record->owner && record->owner != GetCurrentThreadId())
                return false;
            session = record->session;
        }
        if (session && !session->adapter.Shutdown())
            return false;
        ApplicationGraphicsObjects release;
        ApplicationPresentationSource source;
        {
            std::lock_guard lock(record->mutex);
            if (record->stopped)
                return true;
            record->stopped = true;
            record->session.reset();
            release = std::move(record->objects);
            source = std::move(record->source);
        }
        return true; // COM/source references release on the verified owner, outside the lock
    }
};
} // namespace scripthookv_ce::graphics
