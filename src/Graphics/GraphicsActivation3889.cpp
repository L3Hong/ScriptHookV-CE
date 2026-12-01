#include "GraphicsActivation3889.h"
#include "CreationCapture.h"
#include "PresentCapture.h"
#include "DxgiTargetEvidence.h"
#include "DevelopmentGraphics.h"
#include "GraphicsObservation3889.h"
#include "DxgiAbi.h"
#include "DecodedProbeReadiness.h"
#include "GameStateObserver3889.h"
#include "GameplayReadiness.h"
#include "../Engine/BuildFingerprint.h"
#include "../Runtime/StoryGate3889.h"
#include "../Diagnostics/Logger.h"
#include "../Engine/DxgiBuildProfile26100.h"
#include <dxgi1_6.h>
#include <intrin.h>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <mutex>
namespace scripthookv_ce::graphics {
namespace {
namespace profile = game::legacy3889::graphics;
enum class Phase {
    Disabled,
    Waiting,
    Armed,
    Active,
    Missed,
    Rejected,
    Draining,
    Stopped,
    WaitingForDecodedProbe,
    WaitingForGameplay
};
enum class FailureStage {
    Prepare,
    GraphicsProbe,
    StoryProbe,
    PresentationPolicy,
    Acquire,
    CreatorSlot,
    CreatorInstall,
    CreationOutput,
    DeviceContext,
    SwapChainHook,
    Notification,
    Worker,
    Loader,
    CreationAdmission
};
enum class FailureReason {
    None,
    AlreadyInitialized,
    WrongBuild,
    InvalidBase,
    ProbePage,
    ProbeRead,
    ProbeBytes,
    PolicyRejected,
    SwapChainRead,
    ExistingSwapChain,
    CreatorTimeout,
    CreatorSlotRead,
    MissingCreatorExport,
    ForeignCreator,
    CreatorSlotPage,
    FactoryInstall,
    OutputMismatch,
    DeviceMismatch,
    OwnedHookInstall,
    NotificationFault,
    WorkerException,
    UncapturedPublishedChain,
    DescriptionRead,
    DeviceOutputRead,
    ContextOutputRead,
    NullDevice,
    NullContext,
    ChainDescription,
    WindowMismatch,
    ChainDevice,
    ReturnedDeviceMismatch,
    ContextDeviceMismatch,
    NotImmediateContext,
    MissingMainModule,
    UnsupportedProcess,
    InvalidExecutablePath,
    CallerMismatch,
    ChainOutputMismatch,
    DeviceAddressMismatch,
    ContextAddressMismatch,
    StoryGateConfiguration,
    DxgiTargetProof,
    PresentSlotInstall,
    PresentTimeout,
    GameplayTimeout
};
struct StartupFailure {
    FailureStage stage{FailureStage::Prepare};
    FailureReason reason{FailureReason::None};
    DWORD thread{}, apiError{};
    ULONGLONG tick{};
    std::uintptr_t address{}, rva{}, expectedValue{}, observedValue{};
    MEMORY_BASIC_INFORMATION page{};
    unsigned size{};
    bool readComplete{}, expectedKnown{}, valuesKnown{};
    std::array<unsigned char, 32> expected{}, observed{};
};
struct FailureRecord {
    std::atomic<unsigned> committed{};
    StartupFailure value;
    void Set(StartupFailure failure) noexcept {
        unsigned empty{};
        if (!committed.compare_exchange_strong(empty, 1))
            return;
        failure.thread = GetCurrentThreadId();
        failure.tick = GetTickCount64();
        value = failure;
        committed.store(2, std::memory_order_release);
    }
};
struct Activation {
    std::recursive_mutex control; // initialization/stop only; never held in plugin dispatch
    std::uintptr_t base{};
    CreationCapture creation;
    PresentCapture presentCapture;
    bool presentMode{}, presentArmed{};
    std::atomic<Phase> phase{Phase::Disabled};
    Phase logged{Phase::Disabled};
    std::atomic<IDXGISwapChain *> owned{};
    std::atomic<DWORD> renderOwner{};
    std::atomic<std::uintptr_t> token{};
    std::atomic<unsigned> frames{}, denied{};
    std::atomic<unsigned> lastDenial{};
    bool loggedFirstFrame{}, loggedFirstDenial{};
    FailureRecord failure, declined, firstReturn;
    bool failureLogged{}, returnLogged{}, presentDeclineLogged{};
    std::atomic<unsigned> creatorReturns{};
    std::atomic<std::uintptr_t> expectedCreator{}, observedCreator{};
    std::atomic<bool> creatorKnown{};
    std::atomic<std::uintptr_t> descriptionAddress{}, deviceOutputAddress{}, contextOutputAddress{};
    std::atomic<unsigned> installAttempts{}, creationNotifications{};
    std::atomic<unsigned> notificationStep{}, notificationBoundary{};
    std::atomic<DWORD> notificationThread{}, notificationException{};
    std::atomic<std::uintptr_t> notificationChain{}, notificationAddress{}, notificationPresent{};
    std::atomic<bool> armedEver{}, presentInstalled{};
    std::atomic<std::uintptr_t> dxgiTable{};
    std::atomic<HMODULE> dxgiImage{};
    bool startupOnly{};
    bool deferred{};
    DecodedProbeReadiness readiness;
    GameplayReadiness gameplayReadiness;
    unsigned decodedTimeoutMs{120000};
    std::string gameplayLogged;
    std::uint32_t lastGameState{UINT32_MAX};
    ULONGLONG deadline{};
    bool waitingStory{true}, waitingStoryLogged{};
    std::wstring stopPath;
};
__declspec(noinline) Activation &State() {
    static auto *state = new Activation;
    return *state;
}
bool Read(void *, std::uintptr_t at, void *out, std::size_t n) noexcept {
    SIZE_T copied{};
    return at >= 0x10000 && n && at <= UINTPTR_MAX - n &&
           ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void *>(at), out, n, &copied) && copied == n;
}
template <class T> bool Copy(std::uintptr_t at, T &out) noexcept {
    return Read(nullptr, at, &out, sizeof out);
}
bool ImagePage(std::uintptr_t base, std::uintptr_t at, bool code = false, bool write = false,
               MEMORY_BASIC_INFORMATION *observed = nullptr) noexcept {
    MEMORY_BASIC_INFORMATION p{};
    if (at < base || at - base >= game::legacy3889::ImageSize)
        return false;
    const auto queried = VirtualQuery(reinterpret_cast<void *>(at), &p, sizeof p);
    if (observed)
        *observed = p;
    if (!queried || p.State != MEM_COMMIT || p.Type != MEM_IMAGE ||
        p.AllocationBase != reinterpret_cast<void *>(base) || (p.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    const auto access = p.Protect & 255;
    return code ? (access == PAGE_EXECUTE_READ || access == PAGE_EXECUTE_READWRITE || access == PAGE_EXECUTE_WRITECOPY)
           : write ? (access == PAGE_READWRITE || access == PAGE_EXECUTE_READWRITE)
                   : (access == PAGE_READONLY || access == PAGE_READWRITE || access == PAGE_EXECUTE_READ ||
                      access == PAGE_EXECUTE_READWRITE);
}
void ExpectedStory(StartupFailure &f) noexcept {
    namespace g = game::legacy3889;
    struct Probe {
        std::uintptr_t rva;
        const unsigned char *bytes;
        unsigned size;
    };
    const Probe probes[]{{g::ProgressProbe, g::Evidence_progress, sizeof g::Evidence_progress},
                         {g::ActiveProbe, g::Evidence_active, sizeof g::Evidence_active},
                         {g::StartedProbe, g::Evidence_started, sizeof g::Evidence_started},
                         {g::LoadingProbe, g::Evidence_loading, sizeof g::Evidence_loading},
                         {g::ActiveCompare, g::Evidence_activeCompare, sizeof g::Evidence_activeCompare},
                         {g::StartedCompare, g::Evidence_startedCompare, sizeof g::Evidence_startedCompare}};
    for (const auto &p : probes)
        if (p.rva == f.rva && p.size == f.size && p.size <= f.expected.size()) {
            std::memcpy(f.expected.data(), p.bytes, p.size);
            f.expectedKnown = true;
            return;
        }
}
struct StoryProbeRead {
    std::uintptr_t base{};
    StartupFailure last;
};
bool ReadStoryProbe(void *raw, std::uintptr_t at, void *out, std::size_t n) noexcept {
    auto &capture = *static_cast<StoryProbeRead *>(raw);
    auto &f = capture.last;
    f = {};
    f.stage = FailureStage::StoryProbe;
    f.address = at;
    f.rva = at - capture.base;
    f.size = static_cast<unsigned>(n);
    f.readComplete = Read(nullptr, at, out, n);
    f.apiError = f.readComplete ? 0 : GetLastError();
    if (f.readComplete && n <= f.observed.size())
        std::memcpy(f.observed.data(), out, n);
    return f.readComplete;
}
bool Evidence(std::uintptr_t base, StartupFailure *failure = nullptr) noexcept {
    if (base < 0x10000 || base > UINTPTR_MAX - game::legacy3889::ImageSize) {
        if (failure)
            failure->reason = FailureReason::InvalidBase;
        return false;
    }
    for (const auto &p : profile::ActivationProbes) {
        unsigned char bytes[7]{};
        StartupFailure f{};
        f.stage = FailureStage::GraphicsProbe;
        f.address = base + p.rva;
        f.rva = p.rva;
        f.size = p.size;
        std::memcpy(f.expected.data(), p.bytes.data(), p.size);
        f.expectedKnown = true;
        if (!ImagePage(base, base + p.rva, true, false, &f.page)) {
            f.reason = FailureReason::ProbePage;
            f.apiError = f.page.RegionSize ? 0 : GetLastError();
        } else {
            f.readComplete = Read(nullptr, base + p.rva, bytes, p.size);
            f.apiError = f.readComplete ? 0 : GetLastError();
            if (f.readComplete)
                std::memcpy(f.observed.data(), bytes, p.size);
            if (!f.readComplete)
                f.reason = FailureReason::ProbeRead;
            else if (std::memcmp(bytes, p.bytes.data(), p.size))
                f.reason = FailureReason::ProbeBytes;
        }
        if (f.reason != FailureReason::None) {
            if (failure)
                *failure = f;
            return false;
        }
    }
    if (!failure)
        return runtime::story3889::Evidence({Read, nullptr}, base);
    StoryProbeRead capture{base, {}};
    if (runtime::story3889::Evidence({ReadStoryProbe, &capture}, base))
        return true;
    capture.last.reason = capture.last.readComplete ? FailureReason::ProbeBytes : FailureReason::ProbeRead;
    ExpectedStory(capture.last);
    *failure = capture.last;
    return false;
}
void Record(Activation &s, FailureStage stage, FailureReason reason, std::uintptr_t address = 0,
            std::uintptr_t expected = 0, std::uintptr_t observed = 0, bool valuesKnown = false) noexcept {
    StartupFailure f{};
    f.stage = stage;
    f.reason = reason;
    f.address = address;
    if (address >= s.base && address - s.base < game::legacy3889::ImageSize)
        f.rva = address - s.base;
    f.expectedValue = expected;
    f.observedValue = observed;
    f.valuesKnown = valuesKnown;
    s.failure.Set(f);
}
__declspec(noinline) void Reject(Activation &s, FailureStage stage, FailureReason reason, std::uintptr_t address = 0,
                                 std::uintptr_t expected = 0, std::uintptr_t observed = 0,
                                 bool valuesKnown = false) noexcept {
    Record(s, stage, reason, address, expected, observed, valuesKnown);
    s.phase = Phase::Rejected;
}
bool TableProof(IDXGISwapChain *chain, void *const *methods, std::size_t slots) noexcept {
    if (!SwapChainHook::ImmutableModuleTable(chain, methods, slots))
        return false;
    {
        std::uintptr_t table{};
        auto &s = State();
        if (!Copy(reinterpret_cast<std::uintptr_t>(chain), table) ||
            table != s.dxgiTable.load(std::memory_order_acquire))
            return false;
    }
    for (std::size_t i = 0; i < slots; ++i) {
        MEMORY_BASIC_INFORMATION p{};
        if (!VirtualQuery(methods[i], &p, sizeof p) || p.Type != MEM_IMAGE || p.State != MEM_COMMIT ||
            (p.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
            return false;
        const auto a = p.Protect & 255;
        if (a != PAGE_EXECUTE && a != PAGE_EXECUTE_READ && a != PAGE_EXECUTE_READWRITE && a != PAGE_EXECUTE_WRITECOPY)
            return false;
    }
    return slots >= 18 && slots <= 64;
}
template <class T> void Extent(IDXGISwapChain *chain, unsigned version, std::size_t &count) {
    Microsoft::WRL::ComPtr<T> p;
    if (SUCCEEDED(chain->QueryInterface(IID_PPV_ARGS(&p))) && static_cast<void *>(p.Get()) == chain)
        count = SwapChainInterfaceSlots(version);
}
bool CreationAdmit(void *raw, std::uintptr_t caller, const CreationArguments &a) noexcept {
    // Private outputs do not exclude independently retained factory objects.
    // Native publication/reset/retirement admission is not yet authenticated.
    // Keep this acquisition path unavailable until lifetime admission is authenticated.
    (void)raw;
    (void)caller;
    (void)a;
    return false;
}
void Returned(void *raw, HRESULT result, bool admitted) noexcept {
    auto &s = *static_cast<Activation *>(raw);
    StartupFailure f{};
    f.valuesKnown = true;
    f.observedValue = static_cast<unsigned long>(result);
    f.expectedValue = admitted;
    s.firstReturn.Set(f);
    ++s.creatorReturns;
}
void Fault(void *raw) noexcept {
    auto &s = *static_cast<Activation *>(raw);
    Reject(s, FailureStage::Notification, FailureReason::NotificationFault);
    DevelopmentGraphicsInstance().RequestStop();
}
void NotificationException(void *raw, const PresentNotificationFault &f) noexcept {
    auto &s = *static_cast<Activation *>(raw);
    s.notificationThread = f.thread;
    s.notificationChain = f.receiver;
    s.notificationException = f.exceptionCode;
    s.notificationAddress = f.exceptionAddress;
    s.notificationPresent = f.presentEntry;
    s.notificationBoundary = f.step;
}
void Created(void *raw, const CreationArguments &args, IDXGISwapChain *chain) {
    auto &s = *static_cast<Activation *>(raw);
    ++s.creationNotifications;
    s.descriptionAddress = reinterpret_cast<std::uintptr_t>(args.description);
    s.deviceOutputAddress = reinterpret_cast<std::uintptr_t>(args.device);
    s.contextOutputAddress = reinterpret_cast<std::uintptr_t>(args.context);
    if (s.owned.load()) {
        s.phase = Phase::Draining;
        DevelopmentGraphicsInstance().RequestStop();
        return;
    } // recreation closes; never follows the replacement global
    if (s.phase != Phase::Armed)
        return;
    DXGI_SWAP_CHAIN_DESC desc{}, requested{};
    ID3D11Device *returnedDevice{};
    ID3D11DeviceContext *returnedContext{};
    Microsoft::WRL::ComPtr<ID3D11Device> device, contextDevice;
    auto fail = [&](FailureReason reason) {
        Record(s, FailureStage::CreationOutput, reason);
        Fault(raw);
    };
    if (!Copy(reinterpret_cast<std::uintptr_t>(args.description), requested)) {
        fail(FailureReason::DescriptionRead);
        return;
    }
    if (!Copy(reinterpret_cast<std::uintptr_t>(args.device), returnedDevice)) {
        fail(FailureReason::DeviceOutputRead);
        return;
    }
    if (!Copy(reinterpret_cast<std::uintptr_t>(args.context), returnedContext)) {
        fail(FailureReason::ContextOutputRead);
        return;
    }
    if (!returnedDevice) {
        fail(FailureReason::NullDevice);
        return;
    }
    if (!returnedContext) {
        fail(FailureReason::NullContext);
        return;
    }
    const auto descResult = chain->GetDesc(&desc);
    if (FAILED(descResult)) {
        Record(s, FailureStage::CreationOutput, FailureReason::ChainDescription, 0, 0,
               static_cast<unsigned long>(descResult), true);
        Fault(raw);
        return;
    }
    if (desc.OutputWindow != requested.OutputWindow) {
        Record(s, FailureStage::CreationOutput, FailureReason::WindowMismatch, 0,
               reinterpret_cast<std::uintptr_t>(requested.OutputWindow),
               reinterpret_cast<std::uintptr_t>(desc.OutputWindow), true);
        Fault(raw);
        return;
    }
    const auto deviceResult = chain->GetDevice(IID_PPV_ARGS(&device));
    if (FAILED(deviceResult)) {
        Record(s, FailureStage::CreationOutput, FailureReason::ChainDevice, 0, 0,
               static_cast<unsigned long>(deviceResult), true);
        Fault(raw);
        return;
    }
    if (device.Get() != returnedDevice) {
        Record(s, FailureStage::CreationOutput, FailureReason::ReturnedDeviceMismatch, 0,
               reinterpret_cast<std::uintptr_t>(returnedDevice), reinterpret_cast<std::uintptr_t>(device.Get()), true);
        Fault(raw);
        return;
    }
    returnedContext->GetDevice(&contextDevice);
    if (contextDevice.Get() != device.Get()) {
        Record(s, FailureStage::DeviceContext, FailureReason::ContextDeviceMismatch, 0,
               reinterpret_cast<std::uintptr_t>(device.Get()), reinterpret_cast<std::uintptr_t>(contextDevice.Get()),
               true);
        Fault(raw);
        return;
    }
    if (returnedContext->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE) {
        Record(s, FailureStage::DeviceContext, FailureReason::NotImmediateContext);
        Fault(raw);
        return;
    }
    std::size_t slots = BaseSwapChainSlots().count;
    Extent<IDXGISwapChain1>(chain, 1, slots);
    Extent<IDXGISwapChain2>(chain, 2, slots);
    Extent<IDXGISwapChain3>(chain, 3, slots);
    Extent<IDXGISwapChain4>(chain, 4, slots);
    if (!DevelopmentGraphicsInstance().ConfigureOwned(chain, desc.OutputWindow,
                                                      {GetCurrentThreadId(), slots, TableProof})) {
        Record(s, FailureStage::SwapChainHook, FailureReason::OwnedHookInstall);
        Fault(raw);
        return;
    }
    s.presentInstalled = true;
    s.owned = chain;
    s.phase = Phase::Active;
}
bool Integrated(void *raw, IDXGISwapChain *chain) noexcept {
    const auto &s = *static_cast<Activation *>(raw);
    return s.phase == Phase::Active && s.owned == chain && s.presentInstalled;
}
bool Frame(void *raw, IDXGISwapChain *chain, DWORD tid) noexcept {
    auto &s = *static_cast<Activation *>(raw);
    if (s.phase != Phase::Active || s.owned != chain)
        return false;
    std::uintptr_t current{}, alias{};
    if (!Copy(s.base + profile::SwapChain, current) || !Copy(s.base + profile::SwapChainAlias, alias) ||
        current != reinterpret_cast<std::uintptr_t>(chain) || alias != current) {
        s.phase = Phase::Draining;
        DevelopmentGraphicsInstance().RequestStop();
        ++s.denied;
        return false;
    }
    DWORD index{};
    std::uintptr_t tls{};
    GraphicsObservation o{};
    o.fingerprint = game::legacy3889::Fingerprint;
    o.imageBase = s.base;
    o.current = tid;
    const auto vector = static_cast<std::uintptr_t>(__readgsqword(0x58));
    if (!Copy(s.base + game::legacy3889::TlsIndex, index) || index >= 1088 || !vector ||
        vector > UINTPTR_MAX - static_cast<std::uintptr_t>(index) * sizeof(void *) ||
        !Copy(vector + static_cast<std::uintptr_t>(index) * sizeof(void *), tls) || tls < 0x10000 ||
        tls > UINTPTR_MAX - profile::TlsDepth - sizeof(o.depth) ||
        !Copy(s.base + profile::GraphicsOwnerToken, o.publishedToken) ||
        !Copy(tls + profile::TlsOwnerToken, o.tlsToken) || !Copy(tls + profile::TlsContext, o.tlsContext) ||
        !Copy(tls + profile::TlsDepth, o.depth)) {
        s.lastDenial = 1;
        ++s.denied;
        return false;
    }
    o.owner = tid; // first owner is learned only after engine token/context validation
    if (Inspect(o) != ObservationStatus::MatchesEvidence) {
        s.lastDenial = 2;
        ++s.denied;
        return false;
    }
    if (!runtime::story3889::Flags({Read, nullptr}, s.base).Allowed()) {
        s.lastDenial = 3;
        ++s.denied;
        return false;
    }
    DWORD unset{};
    s.renderOwner.compare_exchange_strong(unset, tid);
    std::uintptr_t empty{};
    s.token.compare_exchange_strong(empty, o.publishedToken);
    if (s.renderOwner != tid || s.token != o.publishedToken) {
        s.lastDenial = 4;
        ++s.denied;
        return false;
    }
    ++s.frames;
    return true;
}
bool PresentAdmit(void *raw, std::uintptr_t caller, IDXGISwapChain *chain, UINT flags) noexcept {
    auto &s = *static_cast<Activation *>(raw);
    if (s.phase != Phase::Armed || s.owned || (flags & DXGI_PRESENT_TEST) || GetTickCount64() >= s.deadline)
        return false;
    // Verified GTA virtual Present call-return sites, not arbitrary callers of
    // the shared DXGI class. Owned-hook forwarding is deliberately not admitted.
    if (caller != s.base + profile::PresentReturnTest && caller != s.base + profile::PresentReturnContext &&
        caller != s.base + profile::PresentReturn)
        return false;
    std::uintptr_t current{}, alias{};
    if (!Copy(s.base + profile::SwapChain, current) || !Copy(s.base + profile::SwapChainAlias, alias) ||
        current != reinterpret_cast<std::uintptr_t>(chain) || alias != current)
        return false;
    std::uintptr_t table{};
    if (!Copy(reinterpret_cast<std::uintptr_t>(chain), table) || table != s.dxgiTable.load(std::memory_order_acquire))
        return false;
    StartupFailure f{};
    const unsigned char expectedCall[]{0xff, 0x50, 0x40};
    unsigned char actualCall[3]{};
    f.stage = FailureStage::GraphicsProbe;
    f.address = caller - 3;
    f.rva = caller - 3 - s.base;
    f.size = 3;
    f.expectedKnown = true;
    std::memcpy(f.expected.data(), expectedCall, 3);
    if (!ImagePage(s.base, caller - 3, true, false, &f.page))
        f.reason = FailureReason::ProbePage;
    else if (!Read(nullptr, caller - 3, actualCall, sizeof actualCall)) {
        f.reason = FailureReason::ProbeRead;
    } else if (std::memcmp(actualCall, expectedCall, sizeof actualCall)) {
        f.reason = FailureReason::ProbeBytes;
        f.readComplete = true;
        std::memcpy(f.observed.data(), actualCall, 3);
    } else if (Evidence(s.base, &f))
        return GetTickCount64() < s.deadline;
    // Declining this frame retains no COM reference and enables no callback.
    // Future Presents can establish fresh readiness until the same bounded
    // activation deadline; terminal rejection/stop never restarts.
    s.declined.Set(f);
    return false;
}
void PresentCaptured(void *raw, IDXGISwapChain *chain) {
    auto &s = *static_cast<Activation *>(raw);
    if (s.phase != Phase::Armed)
        return;
    s.notificationThread = GetCurrentThreadId();
    s.notificationChain = reinterpret_cast<std::uintptr_t>(chain);
    s.notificationStep = 1;
    auto fail = [&](FailureReason reason, std::uintptr_t expected = 0, std::uintptr_t observed = 0) {
        Record(s, FailureStage::Notification, reason, 0, expected, observed, true);
        Fault(raw);
    };
    DXGI_SWAP_CHAIN_DESC desc{};
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    auto result = chain->GetDesc(&desc);
    if (FAILED(result)) {
        fail(FailureReason::ChainDescription, 0, static_cast<unsigned long>(result));
        return;
    }
    s.notificationStep = 2;
    result = chain->GetDevice(IID_PPV_ARGS(&device));
    if (FAILED(result)) {
        fail(FailureReason::ChainDevice, 0, static_cast<unsigned long>(result));
        return;
    }
    s.notificationStep = 3;
    device->GetImmediateContext(&context);
    s.notificationStep = 4;
    std::uintptr_t expectedDevice{}, expectedContext{};
    if (!context) {
        fail(FailureReason::NullContext);
        return;
    }
    if (context->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE) {
        fail(FailureReason::NotImmediateContext);
        return;
    }
    s.notificationStep = 5;
    if (!Copy(s.base + profile::Device, expectedDevice)) {
        fail(FailureReason::DeviceOutputRead);
        return;
    }
    if (!Copy(s.base + profile::ImmediateContext, expectedContext)) {
        fail(FailureReason::ContextOutputRead);
        return;
    }
    if (expectedDevice != reinterpret_cast<std::uintptr_t>(device.Get())) {
        fail(FailureReason::ReturnedDeviceMismatch, expectedDevice, reinterpret_cast<std::uintptr_t>(device.Get()));
        return;
    }
    if (expectedContext != reinterpret_cast<std::uintptr_t>(context.Get())) {
        fail(FailureReason::ContextDeviceMismatch, expectedContext, reinterpret_cast<std::uintptr_t>(context.Get()));
        return;
    }
    s.notificationStep = 6;
    std::size_t slots = BaseSwapChainSlots().count;
    Extent<IDXGISwapChain1>(chain, 1, slots);
    Extent<IDXGISwapChain2>(chain, 2, slots);
    Extent<IDXGISwapChain3>(chain, 3, slots);
    Extent<IDXGISwapChain4>(chain, 4, slots);
    s.notificationStep = 7;
    // The object-hook proof must see the authenticated DXGI entry, not this
    // module's temporary shared-slot wrapper. CAS retirement does not drain
    // this callback or follow any inline detour; stale entries stay pinned.
    if (!s.presentCapture.RestoreForHandoff()) {
        fail(FailureReason::PresentSlotInstall);
        return;
    }
    s.notificationStep = 8;
    if (s.phase != Phase::Armed)
        return;
    if (!DevelopmentGraphicsInstance().ConfigureOwned(
            chain, desc.OutputWindow,
            {GetCurrentThreadId(), slots, TableProof, s.dxgiImage.load(std::memory_order_acquire)})) {
        fail(FailureReason::OwnedHookInstall);
        return;
    }
    s.notificationStep = 9;
    s.presentInstalled = true;
    s.owned = chain;
    auto armed = Phase::Armed;
    if (!s.phase.compare_exchange_strong(armed, Phase::Active))
        DevelopmentGraphicsInstance().RequestStop();
}
std::uint64_t Epoch(void *raw) noexcept {
    auto &s = *static_cast<Activation *>(raw);
    return s.phase == Phase::Active ? 1 : 0;
}
std::string Hex(std::uintptr_t value) {
    char text[2 * sizeof(value) + 1]{};
    std::snprintf(text, sizeof text, "%llx", static_cast<unsigned long long>(value));
    return std::string("0x") + text;
}
std::string Bytes(const std::array<unsigned char, 32> &bytes, unsigned count) {
    constexpr char digits[] = "0123456789abcdef";
    std::string result;
    for (unsigned i = 0; i < count && i < bytes.size(); ++i) {
        result += digits[bytes[i] >> 4];
        result += digits[bytes[i] & 15];
    }
    return result;
}
const char *PhaseName(Phase phase) {
    constexpr const char *names[]{"Disabled",          "Waiting", "Armed",
                                  "Captured",          "Missed",  "Rejected",
                                  "Draining",          "Stopped", "WaitingForDecodedProbe",
                                  "WaitingForGameplay"};
    return names[static_cast<unsigned>(phase)];
}
const char *ReasonName(FailureReason reason) {
    constexpr const char *names[]{"None",
                                  "AlreadyInitialized",
                                  "WrongBuild",
                                  "InvalidBase",
                                  "ProbePage",
                                  "ProbeRead",
                                  "ProbeBytes",
                                  "PolicyRejected",
                                  "SwapChainRead",
                                  "ExistingSwapChain",
                                  "CreatorTimeout",
                                  "CreatorSlotRead",
                                  "MissingCreatorExport",
                                  "ForeignCreator",
                                  "CreatorSlotPage",
                                  "FactoryInstall",
                                  "OutputMismatch",
                                  "DeviceMismatch",
                                  "OwnedHookInstall",
                                  "NotificationFault",
                                  "WorkerException",
                                  "UncapturedPublishedChain",
                                  "DescriptionRead",
                                  "DeviceOutputRead",
                                  "ContextOutputRead",
                                  "NullDevice",
                                  "NullContext",
                                  "ChainDescription",
                                  "WindowMismatch",
                                  "ChainDevice",
                                  "ReturnedDeviceMismatch",
                                  "ContextDeviceMismatch",
                                  "NotImmediateContext",
                                  "MissingMainModule",
                                  "UnsupportedProcess",
                                  "InvalidExecutablePath",
                                  "CallerMismatch",
                                  "ChainOutputMismatch",
                                  "DeviceAddressMismatch",
                                  "ContextAddressMismatch",
                                  "StoryGateConfiguration",
                                  "DxgiTargetProof",
                                  "PresentSlotInstall",
                                  "PresentTimeout",
                                  "GameplayTimeout"};
    return names[static_cast<unsigned>(reason)];
}
void LogFailure(Activation &s) {
    if (s.failureLogged || s.failure.committed.load(std::memory_order_acquire) != 2)
        return;
    s.failureLogged = true;
    const auto &f = s.failure.value;
    constexpr const char *stages[]{"Prepare",       "GraphicsProbe",    "StoryProbe",     "PresentationPolicy",
                                   "Acquire",       "CreatorSlot",      "CreatorInstall", "CreationOutput",
                                   "DeviceContext", "SwapChainHook",    "Notification",   "Worker",
                                   "Loader",        "CreationAdmission"};
    log::Write(
        log::Level::Error,
        "Graphics.StartupFailure stage=" + std::string(stages[static_cast<unsigned>(f.stage)]) +
            " reason=" + ReasonName(f.reason) + " reasonCode=" + std::to_string(static_cast<unsigned>(f.stage)) + ":" +
            std::to_string(static_cast<unsigned>(f.reason)) + " tid=" + std::to_string(f.thread) +
            " tick=" + std::to_string(f.tick) + " phase=" + std::to_string(static_cast<unsigned>(s.phase.load())) +
            " outcome=" + PhaseName(s.phase.load()) + " targetModule=GTA5.exe imageBase=" + Hex(s.base) + " rva=" +
            (f.address ? Hex(f.rva) : "unavailable") + " address=" + (f.address ? Hex(f.address) : "unavailable") +
            " size=" + std::to_string(f.size) + " readComplete=" + std::to_string(f.readComplete) +
            " expectedBytes=" + (f.expectedKnown ? Bytes(f.expected, f.size) : "unavailable") +
            " observedBytes=" + (f.readComplete ? Bytes(f.observed, f.size) : "unavailable") +
            " expectedValue=" + (f.valuesKnown ? Hex(f.expectedValue) : "unavailable") +
            " observedValue=" + (f.valuesKnown ? Hex(f.observedValue) : "unavailable") + " apiError=" +
            ((f.readComplete || f.page.RegionSize || f.apiError) ? std::to_string(f.apiError) : "unavailable") +
            " pageState=" + (f.page.RegionSize ? Hex(f.page.State) : "unavailable") +
            " pageType=" + (f.page.RegionSize ? Hex(f.page.Type) : "unavailable") +
            " pageProtect=" + (f.page.RegionSize ? Hex(f.page.Protect) : "unavailable") + " pageAllocation=" +
            (f.page.RegionSize ? Hex(reinterpret_cast<std::uintptr_t>(f.page.AllocationBase)) : "unavailable") +
            " installAttempts=" + std::to_string(s.installAttempts.load()) +
            " creatorNotifications=" + std::to_string(s.creationNotifications.load()) +
            " installDetail=" + CreationCapture::FailureName(s.creation.LastInstallFailure()) +
            " descriptionAddress=" + (s.creationNotifications ? Hex(s.descriptionAddress) : "unavailable") +
            " deviceOutputAddress=" + (s.creationNotifications ? Hex(s.deviceOutputAddress) : "unavailable") +
            " contextOutputAddress=" + (s.creationNotifications ? Hex(s.contextOutputAddress) : "unavailable") +
            " captureArmed=" + std::to_string(s.armedEver.load()) +
            " swapChainCaptured=" + std::to_string(s.owned.load() != nullptr) +
            " presentInstalled=" + std::to_string(s.presentInstalled.load()) +
            " expectedCreator=" + (s.creatorKnown ? Hex(s.expectedCreator) : "unavailable") +
            " observedCreator=" + (s.creatorKnown ? Hex(s.observedCreator) : "unavailable") +
            " creatorReturns=" + std::to_string(s.creatorReturns.load()) + " creatorHRESULT=" +
            (s.firstReturn.committed.load(std::memory_order_acquire) == 2 ? Hex(s.firstReturn.value.observedValue)
                                                                          : "unavailable") +
            " firstDecline=" +
            (s.declined.committed.load(std::memory_order_acquire) == 2 ? ReasonName(s.declined.value.reason)
                                                                       : "unavailable") +
            " declineExpected=" +
            (s.declined.committed.load(std::memory_order_acquire) == 2 && s.declined.value.valuesKnown
                 ? Hex(s.declined.value.expectedValue)
                 : "unavailable") +
            " declineObserved=" +
            (s.declined.committed.load(std::memory_order_acquire) == 2 && s.declined.value.valuesKnown
                 ? Hex(s.declined.value.observedValue)
                 : "unavailable") +
            " declineRva=" +
            (s.declined.committed.load(std::memory_order_acquire) == 2 && s.declined.value.address
                 ? Hex(s.declined.value.rva)
                 : "unavailable") +
            " declineExpectedBytes=" +
            (s.declined.committed.load(std::memory_order_acquire) == 2 && s.declined.value.expectedKnown
                 ? Bytes(s.declined.value.expected, s.declined.value.size)
                 : "unavailable") +
            " declineObservedBytes=" +
            (s.declined.committed.load(std::memory_order_acquire) == 2 && s.declined.value.readComplete
                 ? Bytes(s.declined.value.observed, s.declined.value.size)
                 : "unavailable") +
            " notificationCallback=" + (s.presentMode ? std::string("PresentCaptured") : std::string("Created")) +
            " notificationStep=" + std::to_string(s.notificationStep.load()) +
            " notificationBoundary=" + std::to_string(s.notificationBoundary.load()) + " notificationTid=" +
            std::to_string(s.notificationThread.load()) + " notificationReceiver=" + Hex(s.notificationChain.load()) +
            " notificationException=" + Hex(s.notificationException.load()) + " notificationFaultAddress=" +
            Hex(s.notificationAddress.load()) + " notificationPresent=" + Hex(s.notificationPresent.load()) +
            " admittedReceiver=" + std::to_string(s.notificationStep.load() != 0) +
            " scriptContextRequired=0 scriptTlsChecked=0");
}
} // namespace
__declspec(noinline) void PrepareGraphicsActivation3889(const BuildInfo &build, std::uintptr_t base,
                                                        const wchar_t *ini) {
    auto &s = State();
    std::lock_guard control(s.control);
    (void)ini; // Production does not consume development INI or stop-file controls.
    if (s.phase != Phase::Disabled) {
        Reject(s, FailureStage::Prepare, FailureReason::AlreadyInitialized);
        LogFailure(s);
        return;
    }
    s.base = base;
    s.deadline = GetTickCount64() + 15000;
    s.startupOnly = false;
    s.presentMode = true;
    log::Write(log::Level::Info, "Graphics.StartupRequested startupOnly=" + std::to_string(s.startupOnly) +
                                     " tid=" + std::to_string(GetCurrentThreadId()) + " scriptRequired=0");
    log::Flush();
    if (s.presentMode)
        log::Write(log::Level::Info, "Graphics.AcquisitionMode PresentSlot explicitOptIn=1 creatorInterception=0");
    if (!runtime::story3889::ExactBuild(build)) {
        Reject(s, FailureStage::Prepare, FailureReason::WrongBuild);
        LogFailure(s);
        return;
    }
    if (base < 0x10000 || base > UINTPTR_MAX - game::legacy3889::ImageSize) {
        Reject(s, FailureStage::Prepare, FailureReason::InvalidBase);
        LogFailure(s);
        return;
    }
    StartupFailure failure{};
    // Present acquisition modifies only the independently verified DXGI data
    // slot. The unchanged GTA probes run at the actual admitted Present entry,
    // before retaining its receiver or enabling the existing owned backend.
    if (!s.deferred && !s.presentMode && !Evidence(base, &failure)) {
        s.failure.Set(failure);
        s.phase = Phase::Rejected;
        LogFailure(s);
        return;
    }
    if (!DevelopmentGraphicsInstance().ConfigurePresentation(
            {build.sha256, game::legacy3889::FileVersion, Frame, Epoch, &s})) {
        Reject(s, FailureStage::PresentationPolicy, FailureReason::PolicyRejected);
        LogFailure(s);
        return;
    }
    s.phase = s.deferred ? Phase::WaitingForGameplay : Phase::Waiting;
}
void StopGraphicsActivation3889() noexcept {
    auto &s = State();
    std::lock_guard control(s.control);
    if (s.phase == Phase::Disabled || s.phase == Phase::Stopped)
        return;
    s.phase = Phase::Draining;
    s.creation.RequestStop();
    s.presentCapture.RequestStop();
    DevelopmentGraphicsInstance().RequestStop();
}
__declspec(noinline) bool GraphicsActivationPending3889() noexcept {
    const auto p = State().phase.load();
    return p == Phase::Waiting || p == Phase::WaitingForDecodedProbe || p == Phase::WaitingForGameplay;
}
bool GraphicsStartupOnly3889() noexcept {
    return State().startupOnly;
}
bool GraphicsStartupFinished3889() noexcept {
    const auto p = State().phase.load();
    return p == Phase::Rejected || p == Phase::Missed || p == Phase::Stopped;
}
void ReportGraphicsLoaderFailure3889(GraphicsLoaderFailure reason) noexcept {
    try {
        wchar_t path[32768]{};
        const auto n = GetModuleFileNameW(nullptr, path, 32768);
        if (!n || n >= 32768)
            return;
        auto &s = State();
        constexpr FailureReason reasons[]{FailureReason::MissingMainModule, FailureReason::UnsupportedProcess,
                                          FailureReason::WrongBuild,        FailureReason::InvalidExecutablePath,
                                          FailureReason::WorkerException,   FailureReason::StoryGateConfiguration};
        Reject(s, FailureStage::Loader, reasons[static_cast<unsigned>(reason)]);
        LogFailure(s);
        StopGraphicsActivation3889();
        PollGraphicsActivation3889();
    } catch (...) {
        OutputDebugStringA("ScriptHookV CE Graphics.StartupFailure emergency=loader-report-unavailable\n");
    }
}
__declspec(noinline) void PollGraphicsActivation3889() noexcept {
    auto &s = State();
    std::lock_guard control(s.control);
    try {
        if (s.phase == Phase::Disabled)
            return;
        LogFailure(s);
        if (s.presentMode && !s.presentDeclineLogged && s.declined.committed.load(std::memory_order_acquire) == 2) {
            s.presentDeclineLogged = true;
            const auto &d = s.declined.value;
            log::Write(log::Level::Info,
                       "Graphics.PresentDeclined reason=" + std::string(ReasonName(d.reason)) + " rva=" + Hex(d.rva) +
                           " expectedBytes=" + (d.expectedKnown ? Bytes(d.expected, d.size) : "unavailable") +
                           " observedBytes=" + (d.readComplete ? Bytes(d.observed, d.size) : "unavailable") +
                           " ownedReference=0 callbacks=0");
            log::Flush();
        }
        if (!s.returnLogged && s.firstReturn.committed.load(std::memory_order_acquire) == 2) {
            s.returnLogged = true;
            const auto &f = s.firstReturn.value;
            log::Write(log::Level::Info, "Graphics.CreatorReturn first=1 tid=" + std::to_string(f.thread) +
                                             " tick=" + std::to_string(f.tick) + " HRESULT=" + Hex(f.observedValue) +
                                             " admitted=" + std::to_string(f.expectedValue));
            log::Flush();
        }
        if (!s.stopPath.empty() && GetFileAttributesW(s.stopPath.c_str()) != INVALID_FILE_ATTRIBUTES &&
            s.phase != Phase::Stopped)
            StopGraphicsActivation3889();
        if (s.phase == Phase::WaitingForGameplay && s.gameplayReadiness.Due(GetTickCount64())) {
            const auto now = GetTickCount64();
            MEMORY_BASIC_INFORMATION page{};
            std::uint32_t rawState{};
            const auto queried =
                VirtualQuery(reinterpret_cast<void *>(s.base + gamestate3889::StateRva), &page, sizeof page);
            const auto access = page.Protect & 255;
            // Read-only state observation accepts the authenticated initial write-copy
            // image page. Existing graphics ImagePage rules remain unchanged.
            bool mapped =
                queried && page.State == MEM_COMMIT && page.Type == MEM_IMAGE &&
                page.AllocationBase == reinterpret_cast<void *>(s.base) &&
                !(page.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
                (access == PAGE_READONLY || access == PAGE_READWRITE || access == PAGE_WRITECOPY ||
                 access == PAGE_EXECUTE_READ || access == PAGE_EXECUTE_READWRITE || access == PAGE_EXECUTE_WRITECOPY);
            mapped = mapped && reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) == s.base;
            if (!mapped || !Copy(s.base + gamestate3889::StateRva, rawState) ||
                !ImagePage(s.base, s.base + gamestate3889::SignatureRva, true)) {
                Reject(s, FailureStage::StoryProbe, FailureReason::ProbeRead, s.base + gamestate3889::StateRva);
            } else {
                const auto state = gamestate3889::Observe(Read, nullptr, s.base);
                if (state.status == gamestate3889::Status::ReadFailure ||
                    state.status == gamestate3889::Status::TargetMismatch) {
                    Reject(s, FailureStage::StoryProbe,
                           state.status == gamestate3889::Status::ReadFailure ? FailureReason::ProbeRead
                                                                              : FailureReason::PolicyRejected,
                           s.base + gamestate3889::SignatureRva);
                } else {
                    StoryProbeRead capture{s.base, {}};
                    const bool storyCode = runtime::story3889::Evidence({ReadStoryProbe, &capture}, s.base);
                    if (!storyCode && !capture.last.readComplete) {
                        capture.last.reason = FailureReason::ProbeRead;
                        ExpectedStory(capture.last);
                        s.failure.Set(capture.last);
                        s.phase = Phase::Rejected;
                    } else {
                        const auto story = storyCode
                                               ? runtime::story3889::Inspect({Read, nullptr}, s.base)
                                               : runtime::story3889::Result{runtime::story3889::Reason::CodeMismatch};
                        const bool allowed = rawState == 0 && state.Playing() && story.Allowed();
                        const auto description = "state=" + std::to_string(rawState) +
                                                 " signatureValid=" + std::to_string(state.Valid()) +
                                                 " StoryGate=" + runtime::story3889::Name(story.reason);
                        if (description != s.gameplayLogged) {
                            s.gameplayLogged = description;
                            log::Write(log::Level::Info,
                                       "Graphics.GameplayReadiness " + description + " graphicsTimeoutStarted=0");
                            log::Flush();
                        }
                        const auto result = s.gameplayReadiness.Observe(now, allowed);
                        if (result == GameplayReadiness::Result::Timeout) {
                            Reject(s, FailureStage::StoryProbe, FailureReason::GameplayTimeout);
                        } else if (result == GameplayReadiness::Result::Ready) {
                            if (!runtime::story3889::ExactBuild(engine::DetectBuild(GetModuleHandleW(nullptr)))) {
                                Reject(s, FailureStage::Prepare, FailureReason::WrongBuild);
                            } else {
                                s.readiness.Begin(GetTickCount64(), s.decodedTimeoutMs);
                                s.phase = Phase::WaitingForDecodedProbe;
                                log::Write(
                                    log::Level::Info,
                                    "Graphics.GameplayReady stableObservations=3 graphicsTimeoutStarted=1 timeoutMs=" +
                                        std::to_string(s.decodedTimeoutMs));
                                log::Flush();
                            }
                        }
                    }
                }
            }
        }
        if (s.phase == Phase::WaitingForDecodedProbe && s.readiness.Due(GetTickCount64())) {
            const auto now = GetTickCount64();
            StartupFailure failure{};
            const bool valid = Evidence(s.base, &failure);
            constexpr unsigned char protectedBytes[]{0xc6, 0x80, 0x62, 0x4a, 0xc9, 0xde};
            const bool protectedProbe =
                !valid && failure.stage == FailureStage::GraphicsProbe && failure.reason == FailureReason::ProbeBytes &&
                failure.rva == profile::CreatorCall && failure.size == sizeof protectedBytes && failure.readComplete &&
                !std::memcmp(failure.observed.data(), protectedBytes, sizeof protectedBytes);
            bool mapped = true;
            for (const auto &probe : profile::ActivationProbes) {
                unsigned char bytes[7]{};
                if (!ImagePage(s.base, s.base + probe.rva, true) ||
                    !Read(nullptr, s.base + probe.rva, bytes, probe.size)) {
                    mapped = false;
                    break;
                }
            }
            mapped = mapped && reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) == s.base;
            if (!mapped) {
                Reject(s, FailureStage::GraphicsProbe, FailureReason::ProbeRead);
            } else if (!valid && !protectedProbe) {
                s.failure.Set(failure);
                s.phase = Phase::Rejected;
            } else {
                bool playing = false;
                if (valid) {
                    const auto state = gamestate3889::Observe(Read, nullptr, s.base);
                    if (!ImagePage(s.base, s.base + gamestate3889::SignatureRva, true) ||
                        !ImagePage(s.base, s.base + gamestate3889::StateRva) || !state.Valid()) {
                        Reject(s, FailureStage::StoryProbe, FailureReason::PolicyRejected,
                               s.base + gamestate3889::SignatureRva);
                    } else {
                        playing = state.Playing();
                        if (state.value != s.lastGameState) {
                            s.lastGameState = state.value;
                            log::Write(log::Level::Info,
                                       "Graphics.GameStateObserver rva=0x1f7351c value=" + std::to_string(state.value) +
                                           " playing=" + std::to_string(playing) + " authenticatedCode=1");
                        }
                    }
                }
                if (s.phase == Phase::Rejected) {
                    LogFailure(s);
                    return;
                }
                const auto result = s.readiness.Observe(now, valid && playing);
                if (result == DecodedProbeReadiness::Result::Timeout) {
                    log::Write(log::Level::Error, "Graphics.DecodedProbeTimeout outcome=ActivationRejected hooks=0");
                    Record(s, FailureStage::GraphicsProbe, FailureReason::CreatorTimeout);
                    s.phase = Phase::Rejected;
                } else if (result == DecodedProbeReadiness::Result::Ready) {
                    // Rehash the current executable only at the readiness boundary,
                    // never on the render thread or every polling tick.
                    if (reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)) != s.base ||
                        !runtime::story3889::ExactBuild(engine::DetectBuild(GetModuleHandleW(nullptr)))) {
                        Reject(s, FailureStage::Prepare, FailureReason::WrongBuild);
                    } else if (!Evidence(s.base, &failure)) {
                        s.failure.Set(failure);
                        s.phase = Phase::Rejected;
                    } else if (!gamestate3889::Observe(Read, nullptr, s.base).Playing() ||
                               !runtime::story3889::Inspect({Read, nullptr}, s.base).Allowed()) {
                        // A changed gameplay state resets stability without extending
                        // the original bounded readiness window.
                        s.readiness.consecutive = 0;
                    } else {
                        log::Write(log::Level::Info,
                                   "Graphics.DecodedProbeState outcome=ReadyForActivation stableObservations=3");
                        s.deadline = now + 15000;
                        s.phase = Phase::Waiting;
                    }
                }
            }
        }
        if (s.phase == Phase::Waiting && s.presentMode) {
            // Read-only flags delay installation until Story is eligible. They
            // confer no capture authority: the actual Present retains every
            // existing caller/code/receiver check and the owned TLS policy.
            if (s.waitingStory) {
                if (!s.waitingStoryLogged) {
                    s.waitingStoryLogged = true;
                    log::Write(log::Level::Info, "Graphics.PresentOnlyWaitingStory hooks=0 pools=0");
                    log::Flush();
                }
                if (runtime::story3889::Flags({Read, nullptr}, s.base).Allowed()) {
                    s.waitingStory = false;
                    s.deadline = GetTickCount64() + 15000;
                }
            }
            if (!s.waitingStory) {
                PresentAdapter::Forward *slot{};
                PresentAdapter::Forward original{};
                HMODULE module{};
                if (GetTickCount64() >= s.deadline) {
                    Record(s, FailureStage::Acquire, FailureReason::PresentTimeout);
                    s.phase = Phase::Missed;
                } else if (GetModuleHandleW(L"dxgi.dll")) {
                    DxgiTargetEvidence evidence{};
                    std::uintptr_t receiver{}, table{};
                    if (!Copy(s.base + profile::SwapChain, receiver) || !receiver || !Copy(receiver, table)) {
                        Reject(s, FailureStage::Acquire, FailureReason::SwapChainRead);
                        LogFailure(s);
                    } else if (!VerifiedDxgiPresentSlot(slot, original, module, &evidence,
                                                        reinterpret_cast<IDXGISwapChain *>(receiver))) {
                        Reject(s, FailureStage::Acquire, FailureReason::DxgiTargetProof);
                        LogFailure(s);
                        LogRejectedDxgiPresent(evidence);
                    } else {
                        s.phase = Phase::Armed;
                        ++s.installAttempts;
                        s.dxgiTable.store(table, std::memory_order_release);
                        s.dxgiImage.store(module, std::memory_order_release);
                        s.notificationPresent = reinterpret_cast<std::uintptr_t>(original);
                        if (!s.presentCapture.Install(
                                slot, original, module,
                                {PresentAdmit, PresentCaptured, Fault, &s, NotificationException}))
                            Reject(s, FailureStage::Acquire, FailureReason::PresentSlotInstall);
                        else {
                            s.presentArmed = true;
                            s.armedEver = true;
                        }
                    }
                }
            }
        }
        if (s.phase == Phase::Waiting && !s.presentMode) {
            std::uintptr_t existing{};
            DeviceCreator current{};
            if (!Copy(s.base + profile::SwapChain, existing)) {
                Reject(s, FailureStage::Acquire, FailureReason::SwapChainRead, s.base + profile::SwapChain);
            } else if (existing) {
                Record(s, FailureStage::Acquire, FailureReason::ExistingSwapChain, s.base + profile::SwapChain, 0,
                       existing, true);
                s.phase = Phase::Missed;
            } // scalar only; NEVER AddRef
            else if (GetTickCount64() >= s.deadline) {
                Record(s, FailureStage::Acquire, FailureReason::CreatorTimeout);
                s.phase = Phase::Missed;
            } else if (Copy(s.base + profile::CreatorSlot, current) && current) {
                const auto module = GetModuleHandleW(L"d3d11.dll");
                const auto expected =
                    module ? reinterpret_cast<DeviceCreator>(GetProcAddress(module, "D3D11CreateDeviceAndSwapChain"))
                           : nullptr;
                s.expectedCreator = reinterpret_cast<std::uintptr_t>(expected);
                s.observedCreator = reinterpret_cast<std::uintptr_t>(current);
                s.creatorKnown = true;
                if (!expected)
                    Reject(s, FailureStage::CreatorSlot, FailureReason::MissingCreatorExport);
                else if (current != expected)
                    Reject(s, FailureStage::CreatorSlot, FailureReason::ForeignCreator, s.base + profile::CreatorSlot,
                           reinterpret_cast<std::uintptr_t>(expected), reinterpret_cast<std::uintptr_t>(current), true);
                else if (!ImagePage(s.base, s.base + profile::CreatorSlot, false, true))
                    Reject(s, FailureStage::CreatorSlot, FailureReason::CreatorSlotPage, s.base + profile::CreatorSlot);
                else {
                    s.phase = Phase::Armed;
                    ++s.installAttempts;
                    if (!s.creation.Install(reinterpret_cast<DeviceCreator *>(s.base + profile::CreatorSlot), expected,
                                            {CreationAdmit, Created, Fault, &s, {}, Returned, Integrated}))
                        Reject(s, FailureStage::CreatorInstall, FailureReason::FactoryInstall);
                    else
                        s.armedEver = true;
                }
            }
        }
        if (s.phase == Phase::Armed && s.presentMode && !s.owned && GetTickCount64() >= s.deadline) {
            Record(s, FailureStage::Acquire, FailureReason::PresentTimeout);
            s.phase = Phase::Missed;
        }
        if (s.phase == Phase::Armed && !s.presentMode) {
            std::uintptr_t published{};
            if (!s.creation.ActiveEntries() && Copy(s.base + profile::SwapChain, published) && published &&
                !s.owned.load() && !s.creation.ActiveEntries()) {
                auto expected = Phase::Armed;
                if (s.phase.compare_exchange_strong(expected, Phase::Missed))
                    Record(s, FailureStage::Acquire, FailureReason::UncapturedPublishedChain,
                           s.base + profile::SwapChain, 0, published, true);
            }
        }
        LogFailure(s);
        if (s.phase == Phase::Rejected || s.phase == Phase::Missed) {
            s.creation.RequestStop();
            s.presentCapture.RequestStop();
            DevelopmentGraphicsInstance().RequestStop();
        }
        if (s.presentMode && s.owned) { // owned forwarders remain pinned/inert
            if (s.presentCapture.RestoreAndDrain(0) == PresentCapture::Removal::Conflict) {
                Record(s, FailureStage::Acquire, FailureReason::PresentSlotInstall);
                s.phase = Phase::Draining;
                DevelopmentGraphicsInstance().RequestStop();
            }
        }
        if (s.phase == Phase::Draining || s.phase == Phase::Rejected || s.phase == Phase::Missed) {
            const auto factory = s.creation.RestoreAndDrain(0);
            const auto present = s.presentCapture.RestoreAndDrain(0);
            const bool stopped = DevelopmentGraphicsInstance().Stop(0);
            if (stopped &&
                (factory == CreationCapture::Removal::Restored || factory == CreationCapture::Removal::NotInstalled) &&
                (present == PresentCapture::Removal::Restored || present == PresentCapture::Removal::NotInstalled) &&
                s.phase == Phase::Draining)
                s.phase = Phase::Stopped;
        }
        const auto phase = s.phase.load();
        const bool first = s.frames.load() != 0 && !s.loggedFirstFrame;
        const bool firstDenial = s.denied.load() != 0 && !s.loggedFirstDenial;
        if (phase != s.logged || first || firstDenial) {
            s.logged = phase;
            if (first)
                s.loggedFirstFrame = true;
            if (firstDenial)
                s.loggedFirstDenial = true;
            if (s.deferred && (phase == Phase::WaitingForGameplay || phase == Phase::WaitingForDecodedProbe ||
                               phase == Phase::Active || phase == Phase::Rejected || phase == Phase::Missed ||
                               phase == Phase::Stopped))
                log::Write(log::Level::Info,
                           "Graphics.DecodedProbeState outcome=" +
                               std::string(phase == Phase::WaitingForGameplay       ? "WaitingForGameplay"
                                           : phase == Phase::WaitingForDecodedProbe ? "WaitingForDecodedProbe"
                                           : phase == Phase::Active                 ? "ActivationComplete"
                                           : (phase == Phase::Rejected || phase == Phase::Missed) ? "ActivationRejected"
                                           : phase == Phase::Stopped ? "Stopped"
                                                                     : "ReadyForActivation"));
            log::Write(log::Level::Info, "Graphics.Activation phase=" + std::to_string(static_cast<unsigned>(phase)) +
                                             " captures=" + std::to_string(s.creation.Captures()) +
                                             " renderOwner=" + std::to_string(s.renderOwner.load()) +
                                             " admitted=" + std::to_string(s.frames.load()) +
                                             " denied=" + std::to_string(s.denied.load()) + " lastDenial=" +
                                             std::to_string(s.lastDenial.load()) + " rawGlobalAddRef=0");
            log::Write(log::Level::Info, "Graphics.StartupState outcome=" + std::string(PhaseName(phase)) +
                                             " captureArmed=" + std::to_string(s.armedEver.load()) +
                                             " swapChainCaptured=" + std::to_string(s.owned.load() != nullptr) +
                                             " presentInstalled=" + std::to_string(s.presentInstalled.load()) +
                                             " installAttempts=" + std::to_string(s.installAttempts.load()));
            log::Flush();
            if (s.presentMode)
                log::Write(log::Level::Info, "Graphics.PresentAcquisition armed=" + std::to_string(s.presentArmed) +
                                                 " observations=" + std::to_string(s.presentCapture.Captures()) +
                                                 " creatorCapture=disabled");
        }
        if (s.startupOnly && (s.phase == Phase::Active || s.phase == Phase::Rejected || s.phase == Phase::Missed))
            StopGraphicsActivation3889();
    } catch (...) {
        Record(s, FailureStage::Worker, FailureReason::WorkerException);
        Fault(&s);
        try {
            LogFailure(s);
        } catch (...) {
        }
    }
}
} // namespace scripthookv_ce::graphics
