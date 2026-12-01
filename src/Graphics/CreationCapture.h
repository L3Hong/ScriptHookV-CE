#pragma once
#include <d3d11.h>
#include <memory>
#include <atomic>
#include <cstdint>
namespace scripthookv_ce::graphics {
using DeviceCreator = decltype(&D3D11CreateDeviceAndSwapChain);
struct CreationArguments {
    const DXGI_SWAP_CHAIN_DESC *description{};
    IDXGISwapChain **chain{};
    ID3D11Device **device{};
    ID3D11DeviceContext **context{};
};
struct CreationPolicy {
    bool (*admit)(void *, std::uintptr_t, const CreationArguments &) noexcept {};
    void (*created)(void *, const CreationArguments &, IDXGISwapChain *){};
    void (*fault)(void *) noexcept {};
    void *context{};
    std::shared_ptr<void> lifetime;
    void (*returned)(void *, HRESULT, bool) noexcept {};
    // Optional production acknowledgement: notification returning normally is
    // not evidence that object integration was accepted.
    bool (*integrated)(void *, IDXGISwapChain *) noexcept {};
};
// A data-pointer interception at a verified caller-owned factory slot. The real
// API is called once. Admitted writable/disjoint outputs are substituted with
// private storage until notification completes; null outputs remain null.
// The admission policy must also establish storage lifetime and capture safety
// against independently published objects. Rejected calls forward unchanged.
// Never obtains a COM reference by following a previously published GTA pointer.
class CreationCapture final {
    std::atomic<unsigned> m_index{~0u};

  public:
    enum class InstallFailure {
        None,
        AlreadyInstalled,
        NullSlot,
        MisalignedSlot,
        NullOriginal,
        MissingAdmission,
        MissingNotification,
        SlotPage,
        RecursiveWrapper,
        OriginalPin,
        AdmissionPin,
        NotificationPin,
        FaultPin,
        SlotsExhausted,
        WrapperPin,
        SlotExchange,
        ReturnedPin
    };

  private:
    std::atomic<InstallFailure> m_failure{};

  public:
    enum class Removal {
        NotInstalled,
        Restored,
        Busy,
        Conflict
    };
    CreationCapture() = default;
    CreationCapture(const CreationCapture &) = delete;
    CreationCapture &operator=(const CreationCapture &) = delete;
    ~CreationCapture() {
        RequestStop();
    }
    bool Install(DeviceCreator *slot, DeviceCreator expected, CreationPolicy);
    void RequestStop() noexcept;
    Removal RestoreAndDrain(DWORD timeoutMs);
    unsigned Captures() const noexcept;
    unsigned ActiveEntries() const noexcept;
    InstallFailure LastInstallFailure() const noexcept {
        return m_failure.load();
    }
    static const char *FailureName(InstallFailure f) noexcept {
        constexpr const char *names[]{"None",
                                      "AlreadyInstalled",
                                      "NullSlot",
                                      "MisalignedSlot",
                                      "NullOriginal",
                                      "MissingAdmission",
                                      "MissingNotification",
                                      "SlotPage",
                                      "RecursiveWrapper",
                                      "OriginalPin",
                                      "AdmissionPin",
                                      "NotificationPin",
                                      "FaultPin",
                                      "SlotsExhausted",
                                      "WrapperPin",
                                      "SlotExchange",
                                      "ReturnedPin"};
        return names[static_cast<unsigned>(f)];
    }
};
} // namespace scripthookv_ce::graphics
