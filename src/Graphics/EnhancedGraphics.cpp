#include "EnhancedGraphics.h"
#include "D3D12Renderer.h"
#include "DevelopmentGraphics.h"
#include "ImageDataSlot.h"
#include "../Engine/Enhanced1158RuntimeProfile.h"
#include "../Engine/Enhanced1158GraphicsProfile.h"
#include "../Engine/WindowsImageSnapshot.h"
#include "../Engine/MemoryValidation.h"
#include "../Runtime/Enhanced1158Runtime.h"
#include "../Runtime/NativeRuntime.h"
#include "../Diagnostics/Logger.h"
#include <dxgi1_4.h>
#include <psapi.h>
#include <intrin.h>
#include <array>
#include <mutex>

namespace scripthookv_ce::graphics {
namespace {
using Microsoft::WRL::ComPtr;
namespace profile = game::enhanced1158;
using namespace game::enhanced1158::presentation;
using Execute = void(STDMETHODCALLTYPE *)(ID3D12CommandQueue *, UINT, ID3D12CommandList *const *);
using Present = HRESULT(STDMETHODCALLTYPE *)(IDXGISwapChain *, UINT, UINT);
using Present1 = HRESULT(STDMETHODCALLTYPE *)(IDXGISwapChain1 *, UINT, UINT, const DXGI_PRESENT_PARAMETERS *);
using Resize = HRESULT(STDMETHODCALLTYPE *)(IDXGISwapChain *, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using Resize1 = HRESULT(STDMETHODCALLTYPE *)(IDXGISwapChain3 *, UINT, UINT, UINT, DXGI_FORMAT, UINT, const UINT *,
                                             IUnknown *const *);
void Log(const char *message) noexcept {
    try {
        log::Write(log::Level::Info, std::string("Enhanced.Graphics.") + message);
    } catch (...) {
    }
}
bool Code(void *address, HMODULE *image = nullptr) noexcept {
    return memory::IsPinnedExecutableImageCode(address, image, true);
}
using Slot = ImageDataSlot;
template <std::size_t N>
bool Table(const wchar_t *name, const InterfaceProfile<N> &profile,
           std::uintptr_t object, void **&out) noexcept {
    auto module = GetModuleHandleW(name);
    MODULEINFO info{};
    std::uintptr_t table{};
    if (!module || !GetModuleInformation(GetCurrentProcess(), module, &info, sizeof info) || info.SizeOfImage != profile.imageSize ||
        !game::LocalRead(nullptr, object, &table, 8) || table != reinterpret_cast<std::uintptr_t>(module) + profile.tableRva)
        return false;
    MEMORY_BASIC_INFORMATION page{};
    if (!VirtualQuery(reinterpret_cast<void *>(table), &page, sizeof page) || page.State != MEM_COMMIT ||
        page.Type != MEM_IMAGE || page.AllocationBase != module || page.Protect != PAGE_READONLY)
        return false;
    std::array<std::uintptr_t, N> actual{};
    if (!game::LocalRead(nullptr, table, actual.data(), sizeof actual))
        return false;
    if (!InterfaceMatches(profile, reinterpret_cast<std::uintptr_t>(module), info.SizeOfImage, table, actual))
        return false;
    for (std::size_t i = 0; i < N; ++i)
        if (!Code(reinterpret_cast<void *>(actual[i])))
            return false;
    out = reinterpret_cast<void **>(table);
    return true;
}
struct Controller {
    std::atomic<std::uintptr_t> base{}, dxgiExecuteCaller{}, capturedQueuePtr{};
    std::atomic<bool> stopping{}, done{};
    std::mutex control, frame, capture;
    std::array<Slot, 5> slots{};
    bool installed{}, attempted{}, rebuild{}, retire{};
    std::atomic<bool> bound{};
    bool explicitQueue{}; // protected by capture; ResizeBuffers1 ownership overrides sampling
    std::atomic<DWORD> owner{};
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<IDXGISwapChain> selected;
    D3D12Renderer renderer{DevelopmentGraphicsInstance().Backend()};
    void RestoreSlots() noexcept {
        std::unique_lock lock(control, std::try_to_lock);
        if (!lock.owns_lock())
            return;
        for (auto &slot : slots)
            slot.Restore();
    }
    bool Allowed() noexcept {
        return !stopping.load() && base.load() &&
               runtime::enhanced1158::Flags({game::LocalRead, nullptr}, base.load()).Allowed();
    }
    bool GameObject(std::uintptr_t slot, void *object) noexcept {
        std::uintptr_t current{};
        return game::LocalRead(nullptr, base.load() + slot, &current, 8) &&
               current == reinterpret_cast<std::uintptr_t>(object);
    }
    void ClearCapturedQueueLocked() noexcept {
        // Invariant: clear atomic pointer BEFORE releasing COM reference so
        // capturedQueuePtr never observes a freed or reused address.
        capturedQueuePtr.store(0, std::memory_order_release);
        queue.Reset();
    }
    void SetCapturedQueueLocked(ComPtr<ID3D12CommandQueue> next) noexcept {
        // Invariant: clear atomic pointer BEFORE dropping any prior COM ref,
        // and publish new pointer ONLY AFTER `queue` owns the new COM ref.
        capturedQueuePtr.store(0, std::memory_order_release);
        queue = std::move(next);
        capturedQueuePtr.store(reinterpret_cast<std::uintptr_t>(queue.Get()), std::memory_order_release);
    }
    void CaptureQueue(ID3D12CommandQueue *active, std::uintptr_t caller, bool insidePresent) {
        const auto activeAddress = reinterpret_cast<std::uintptr_t>(active);
        if (IsProcessTerminating() || !activeAddress)
            return;
        // Steady-state fast path: only matches while `queue` owns a live COM reference
        // to this exact verified presentation queue (preventing ABA / pointer reuse).
        if (capturedQueuePtr.load(std::memory_order_acquire) == activeAddress &&
            !stopping.load(std::memory_order_acquire))
            return;
        if (bound.load(std::memory_order_acquire)) return;
        if (!DevelopmentGraphicsInstance().Backend().HasRequestedWork(GetTickCount())) return;
        // A bound swapchain retains its creation queue. ResizeBuffers1 / chain
        // replacement explicitly retire or replace that queue; unrelated queues
        // need no recurring caller/receiver qualification.
        const auto gameBase = base.load(std::memory_order_acquire);
        const auto dxgiCaller = dxgiExecuteCaller.load(std::memory_order_acquire);
        if (!QualifiedExecuteCaller(gameBase, dxgiCaller, caller, insidePresent) || !Allowed() ||
            !GameObject(QueueSlot, active))
            return;
        // This is a documented API receiver during the caller-owned Execute
        // invocation. No COM method is called on a sampled global pointer.
        ComPtr<ID3D12CommandQueue> owned;
        if (FAILED(active->QueryInterface(IID_PPV_ARGS(&owned))))
            return;
        const auto desc = owned->GetDesc();
        if (desc.Type != D3D12_COMMAND_LIST_TYPE_DIRECT || desc.NodeMask > 1)
            return;
        std::lock_guard lock(capture);
        if (stopping.load(std::memory_order_acquire) || done.load(std::memory_order_acquire) || explicitQueue)
            return;
        if (queue.Get() != owned.Get()) {
            const bool fromGame = IsGameExecuteReturn(gameBase, caller);
            SetCapturedQueueLocked(std::move(owned));
            Log(fromGame ? "Queue.Captured source=game active-call-reference=1"
                         : "Queue.Captured source=dxgi-present active-call-reference=1");
        }
    }
    bool Frame(IDXGISwapChain *active, std::uintptr_t caller, UINT flags, bool scrolling = false) {
        if (IsProcessTerminating() || Runtime::InsidePresent())
            return false;
        const auto now = GetTickCount();
        if (!stopping.load(std::memory_order_acquire) &&
            !DevelopmentGraphicsInstance().Backend().HasRequestedWork(now)) return false;
        std::lock_guard lock(frame);
        if (done.load()) {
            RestoreSlots();
            return false;
        }
        if (owner && owner != GetCurrentThreadId())
            return false;
        if (stopping.load()) {
            Finish();
            if (done.load())
                RestoreSlots();
            return false;
        }
        if (!Allowed() || !runtime::NativeRuntime::Instance().Production().Open() ||
            (flags & DXGI_PRESENT_TEST))
            return false;
        if (retire) {
            if (!renderer.RetireDevice())
                return false;
            bound = false;
            selected.Reset();
            retire = rebuild = false;
        }
        if (selected.Get() != active) {
            if (caller != base.load() + PresentReturn || !GameObject(ChainSlot, active))
                return false;
            if (bound && !renderer.RetireDevice())
                return false;
            const bool replacing = selected != nullptr;
            bound = false;
            selected.Reset();
            ComPtr<ID3D12CommandQueue> ownedQueue;
            bool isExplicit{};
            {
                std::lock_guard queueLock(capture);
                if (replacing && explicitQueue) {
                    explicitQueue = false;
                    ClearCapturedQueueLocked();
                    return false;
                }
                ownedQueue = queue;
                isExplicit = explicitQueue;
            }
            if (!ownedQueue)
                return false;
            // For sampled queues, confirm QueueSlot still points to this exact queue
            // before binding so a stale pre-recreation queue cannot poison Bind().
            if (!isExplicit && !GameObject(QueueSlot, ownedQueue.Get())) {
                std::lock_guard queueLock(capture);
                if (!explicitQueue && queue.Get() == ownedQueue.Get())
                    ClearCapturedQueueLocked();
                return false;
            }
            // Present's receiver is likewise caller-owned for this entire call.
            ComPtr<IDXGISwapChain> owned = active;
            owner = GetCurrentThreadId();
            if (!renderer.Bind(owned.Get(), ownedQueue.Get())) {
                stopping = true;
                Log("Bind.Rejected device-or-interop-or-buffers");
                return false;
            }
            selected = std::move(owned);
            bound = true;
            owner = GetCurrentThreadId();
            Log("Active api=D3D12 interop=D3D11On12");
        }
        if (rebuild) {
            if (!renderer.AfterResize()) {
                stopping = true;
                return false;
            }
            rebuild = false;
        }
        if (scrolling)
            return false; // preserve DXGI scroll semantics, including its dirty region
        try {
            renderer.Render(GetTickCount(), active, flags);
            return renderer.FrameIssued();
        } catch (...) {
            stopping = true;
            return renderer.FrameIssued();
        }
    }
    bool BeforeResize(IDXGISwapChain *active) {
        if (Runtime::InsidePresent())
            return false;
        if (selected.Get() != active || !bound)
            return true;
        // frame excludes concurrent use of our private immediate context;
        // wrapping references can be drained on the caller's resize thread.
        return renderer.BeforeResize();
    }
    void AfterResize(IDXGISwapChain *active) {
        if (selected.Get() == active && bound) {
            if (owner != GetCurrentThreadId())
                rebuild = true;
            else if (!renderer.AfterResize())
                stopping = true;
        }
    }
    void Finish() {
        if (done.load())
            return;
        if ((!owner || owner == GetCurrentThreadId()) && renderer.Shutdown()) {
            bound = false;
            selected.Reset();
            {
                std::lock_guard lock(capture);
                explicitQueue = false;
                ClearCapturedQueueLocked();
            }
            done = true;
            Log("Drained");
        }
    }
};
Controller &Instance() {
    // Hook thunks can have been fetched before removal. Their immutable
    // forwarders and this closed controller survive until process exit.
    static auto *controller = new Controller;
    return *controller;
}
bool PresentAdmission(void *raw) noexcept {
    return !static_cast<Controller *>(raw)->stopping.load() && runtime::NativeRuntime::Instance().Production().Open();
}
thread_local unsigned presentDepth{}, resizeDepth{};
void STDMETHODCALLTYPE ExecuteEntry(ID3D12CommandQueue *queue, UINT count, ID3D12CommandList *const *lists) {
    auto &c = Instance();
    try {
        c.CaptureQueue(queue, reinterpret_cast<std::uintptr_t>(_ReturnAddress()), presentDepth > 0);
    } catch (...) {
    }
    reinterpret_cast<Execute>(c.slots[0].original)(queue, count, lists);
}
HRESULT STDMETHODCALLTYPE PresentEntry(IDXGISwapChain *chain, UINT sync, UINT flags) {
    auto &c = Instance();
    if (IsProcessTerminating())
        return reinterpret_cast<Present>(c.slots[1].original)(chain, sync, flags);
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    if (++presentDepth == 1) {
        try {
            c.Frame(chain, caller, flags);
        } catch (...) {
            c.stopping = true;
        }
    }
    const auto result = reinterpret_cast<Present>(c.slots[1].original)(chain, sync, flags);
    --presentDepth;
    if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET) {
        c.stopping = true;
        c.capturedQueuePtr.store(0, std::memory_order_release);
    }
    return result;
}
HRESULT STDMETHODCALLTYPE Present1Entry(IDXGISwapChain1 *chain, UINT sync, UINT flags,
                                        const DXGI_PRESENT_PARAMETERS *parameters) {
    auto &c = Instance();
    if (IsProcessTerminating())
        return reinterpret_cast<Present1>(c.slots[3].original)(chain, sync, flags, parameters);
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    DXGI_PRESENT_PARAMETERS snapshot{};
    const bool readable = parameters && game::LocalRead(nullptr, reinterpret_cast<std::uintptr_t>(parameters),
                                                        &snapshot, sizeof snapshot);
    const bool scrolling = !readable || snapshot.pScrollOffset || snapshot.pScrollRect;
    bool rendered{};
    if (++presentDepth == 1) {
        try {
            rendered = c.Frame(chain, caller, flags, scrolling);
        } catch (...) {
            c.stopping = true;
        }
    }
    // Our overlay changes pixels outside the caller's original dirty rectangles.
    // A non-scrolling frame must advertise the full updated buffer to DXGI.
    DXGI_PRESENT_PARAMETERS full{};
    const auto result =
        reinterpret_cast<Present1>(c.slots[3].original)(chain, sync, flags, rendered ? &full : parameters);
    --presentDepth;
    if (result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET) {
        c.stopping = true;
        c.capturedQueuePtr.store(0, std::memory_order_release);
    }
    return result;
}
HRESULT STDMETHODCALLTYPE ResizeEntry(IDXGISwapChain *chain, UINT count, UINT width, UINT height, DXGI_FORMAT format,
                                      UINT flags) {
    auto &c = Instance();
    if (IsProcessTerminating())
        return reinterpret_cast<Resize>(c.slots[2].original)(chain, count, width, height, format, flags);
    if (resizeDepth)
        return reinterpret_cast<Resize>(c.slots[2].original)(chain, count, width, height, format, flags);
    if (Runtime::InsidePresent())
        return DXGI_ERROR_INVALID_CALL;
    ++resizeDepth;
    std::lock_guard lock(c.frame);
    if (!c.BeforeResize(chain)) {
        --resizeDepth;
        return DXGI_ERROR_WAS_STILL_DRAWING;
    }
    const auto result = reinterpret_cast<Resize>(c.slots[2].original)(chain, count, width, height, format, flags);
    c.AfterResize(chain);
    --resizeDepth;
    return result;
}
HRESULT STDMETHODCALLTYPE Resize1Entry(IDXGISwapChain3 *chain, UINT count, UINT width, UINT height, DXGI_FORMAT format,
                                       UINT flags, const UINT *masks, IUnknown *const *queues) {
    auto &c = Instance();
    if (IsProcessTerminating())
        return reinterpret_cast<Resize1>(c.slots[4].original)(chain, count, width, height, format, flags, masks,
                                                              queues);
    if (resizeDepth)
        return reinterpret_cast<Resize1>(c.slots[4].original)(chain, count, width, height, format, flags, masks,
                                                              queues);
    if (Runtime::InsidePresent())
        return DXGI_ERROR_INVALID_CALL;
    ++resizeDepth;
    std::lock_guard lock(c.frame);
    const bool selected = c.selected.Get() == chain && c.bound;
    if (!c.BeforeResize(chain)) {
        --resizeDepth;
        return DXGI_ERROR_WAS_STILL_DRAWING;
    }
    ComPtr<ID3D12CommandQueue> previousQueue;
    bool previousExplicit{};
    // Drain before forwarding. Device retirement/recreation stays on the render
    // owner; the documented queue arguments are retained during this API call.
    if (selected && queues) {
        c.retire = true;
        std::lock_guard queueLock(c.capture);
        previousQueue = c.queue;
        previousExplicit = c.explicitQueue;
        c.explicitQueue = true;
        c.ClearCapturedQueueLocked();
    }
    const auto result =
        reinterpret_cast<Resize1>(c.slots[4].original)(chain, count, width, height, format, flags, masks, queues);
    if (selected && queues) {
        auto replacement = SUCCEEDED(result) ? D3D12Renderer::SinglePresentQueue(count, queues) : previousQueue;
        std::lock_guard queueLock(c.capture);
        c.SetCapturedQueueLocked(std::move(replacement));
        c.explicitQueue = SUCCEEDED(result) ? true : previousExplicit;
        if (!c.queue)
            Log("Disabled unsupported-per-buffer-queue-set");
    } else
        c.AfterResize(chain);
    --resizeDepth;
    return result;
}
} // namespace
void PrepareEnhancedGraphics(const BuildInfo &build, std::uintptr_t base, const wchar_t *) {
    auto &c = Instance();
    std::lock_guard lock(c.control);
    if (!profile::Matches(build) || !base || base > UINTPTR_MAX - profile::ImageSize ||
        !Evidence(base, game::LocalRead)) {
        Log("Disabled game-call-contract");
        return;
    }
    std::uintptr_t expected{};
    if (!c.base.compare_exchange_strong(expected, base) && expected != base)
        return;
    if (!DevelopmentGraphicsInstance().Backend().ConfigurePresentAdmission({PresentAdmission, &c})) {
        c.stopping = true;
        Log("Disabled presentation-admission");
        return;
    }
    Log("Pending queue-and-Present-boundaries");
}
void PollEnhancedGraphics() noexcept {
    if (IsProcessTerminating())
        return;
    try {
        auto &c = Instance();
        std::lock_guard lock(c.control);
        if (c.stopping.load()) {
            if (!c.owner) {
                std::lock_guard frameLock(c.frame);
                c.Finish();
            }
            if (c.done.load()) {
                bool restored = true;
                for (auto &slot : c.slots)
                    restored = slot.Restore() && restored;
                if (!restored)
                    Log("Removal.Deferred slot-ownership-or-protection");
            }
            return;
        }
        if (!c.base.load() || c.installed || c.attempted || !c.Allowed())
            return;
        std::uintptr_t queue{}, chain{};
        void **queueTable{}, **chainTable{};
        if (!game::LocalRead(nullptr, c.base.load() + QueueSlot, &queue, 8) ||
            !game::LocalRead(nullptr, c.base.load() + ChainSlot, &chain, 8) || !queue || !chain)
            return;
        bool verifiedQueue{};
        for (const auto &profile : QueueProfiles)
            if (Table(L"D3D12Core.dll", profile, queue, queueTable)) {
                verifiedQueue = true;
                break;
            }
        if (!verifiedQueue || !Table(L"sl.interposer.dll", ChainProfile, chain, chainTable)) {
            c.attempted = true;
            Log("Disabled unverified-interface-table");
            return;
        }
        // The saved image calls IDXGISwapChain3::GetCurrentBackBufferIndex at
        // slot 36. Verify the full SDK-defined prefix without cloning a vtable.
        std::array<std::uintptr_t, 40> complete{};
        if (!game::LocalRead(nullptr, reinterpret_cast<std::uintptr_t>(chainTable), complete.data(), sizeof complete))
            return;
        for (auto entry : complete)
            if (!Code(reinterpret_cast<void *>(entry))) {
                c.attempted = true;
                return;
            }
        c.attempted = true;
        // Publish immutable forwarders before any entry can reach these thunks.
        const std::array<void **, 5> addresses{queueTable + 10, chainTable + 8, chainTable + 13, chainTable + 22,
                                               chainTable + 39};
        const std::array<void *, 5> wrappers{
            reinterpret_cast<void *>(ExecuteEntry), reinterpret_cast<void *>(PresentEntry),
            reinterpret_cast<void *>(ResizeEntry), reinterpret_cast<void *>(Present1Entry),
            reinterpret_cast<void *>(Resize1Entry)};
        for (std::size_t i = 0; i < c.slots.size(); ++i) {
            c.slots[i].address = addresses[i];
            c.slots[i].replacement = wrappers[i];
            if (!game::LocalRead(nullptr, reinterpret_cast<std::uintptr_t>(addresses[i]), &c.slots[i].original, 8) ||
                !Code(c.slots[i].original) || !Code(wrappers[i]))
                return;
        }
        for (auto index : {0u, 2u, 3u, 4u, 1u}) {
            auto &slot = c.slots[index];
            if (!slot.Install(slot.address, slot.replacement)) {
                c.stopping = true;
                Log("Install.Rejected");
                return;
            }
        }
        // Attest optional pinned dxgi.dll Present-internal ExecuteCommandLists call site.
        // Fail closed for unknown DXGI builds (game-image call sites still remain attested).
        if (auto dxgi = GetModuleHandleW(L"dxgi.dll")) {
            MODULEINFO dxgiInfo{};
            const auto dxgiBase = reinterpret_cast<std::uintptr_t>(dxgi);
            if (GetModuleInformation(GetCurrentProcess(), dxgi, &dxgiInfo, sizeof dxgiInfo)) {
                const auto caller = AttestedDxgiExecuteCaller(dxgiBase, dxgiInfo.SizeOfImage, game::LocalRead);
                if (caller && Code(reinterpret_cast<void *>(caller)))
                    c.dxgiExecuteCaller.store(caller, std::memory_order_release);
            }
        }
        c.installed = true;
        Log(c.dxgiExecuteCaller.load(std::memory_order_acquire)
                ? "Capture.Armed owned-API-receivers-only=1 dxgi-present-site=attested"
                : "Capture.Armed owned-API-receivers-only=1 dxgi-present-site=unattested");
    } catch (...) {
        Instance().stopping = true;
    }
}
bool EnhancedGraphicsStartupFinished() noexcept {
    auto &c = Instance();
    return !c.base.load() || c.installed || c.attempted;
}
void StopEnhancedGraphics() noexcept {
    if (IsProcessTerminating())
        return;
    auto &c = Instance();
    c.stopping = true;
    c.capturedQueuePtr.store(0, std::memory_order_release);
    DevelopmentGraphicsInstance().Backend().RequestStop();
}
} // namespace scripthookv_ce::graphics
