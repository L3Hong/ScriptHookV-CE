#include "CreationCapture.h"
#include <wrl/client.h>
#include <array>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <intrin.h>
#include <cstring>
namespace scripthookv_ce::graphics {
namespace {
constexpr unsigned Limit = 32;
struct Record {
    std::mutex mutex;
    std::condition_variable drained;
    DeviceCreator *slot{};
    DeviceCreator original{}, wrapper{};
    CreationPolicy policy;
    unsigned active{};
    std::atomic<unsigned> captures{};
    bool accepting{}, restored{};
};
Record &At(unsigned i) {
    static auto *records = new std::array<Record, Limit>;
    return (*records)[i];
}
std::atomic<unsigned> next{};
bool Pin(void *address) {
    MEMORY_BASIC_INFORMATION p{};
    if (!address || !VirtualQuery(address, &p, sizeof p) || p.Type != MEM_IMAGE || p.State != MEM_COMMIT ||
        (p.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    const auto protection = p.Protect & 255;
    if (protection != PAGE_EXECUTE && protection != PAGE_EXECUTE_READ && protection != PAGE_EXECUTE_READWRITE &&
        protection != PAGE_EXECUTE_WRITECOPY)
        return false;
    HMODULE module{};
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                              reinterpret_cast<LPCWSTR>(address), &module) != FALSE;
}
bool Exchange(DeviceCreator *slot, DeviceCreator expected, DeviceCreator desired) noexcept {
    __try {
        return InterlockedCompareExchangePointer(
                   reinterpret_cast<void *volatile *>(slot), reinterpret_cast<void *>(desired),
                   reinterpret_cast<void *>(expected)) == reinterpret_cast<void *>(expected);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
struct Entry {
    Record &record;
    bool accepted{};
    explicit Entry(Record &r) : record(r) {
        std::lock_guard lock(r.mutex);
        if (r.accepting) {
            ++r.active;
            accepted = true;
        }
    }
    ~Entry() {
        if (accepted) {
            std::lock_guard lock(record.mutex);
            if (!--record.active)
                record.drained.notify_all();
        }
    }
    bool Current() {
        std::lock_guard lock(record.mutex);
        return accepted && record.accepting;
    }
};
bool InvokeCreatedCpp(CreationPolicy &policy, const CreationArguments &args, IDXGISwapChain *chain) noexcept {
    try {
        policy.created(policy.context, args, chain);
        return true;
    } catch (...) {
        return false;
    }
}
bool InvokeCreated(CreationPolicy &policy, const CreationArguments &args, IDXGISwapChain *chain) noexcept {
    __try {
        return InvokeCreatedCpp(policy, args, chain);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool CaptureCpp(CreationPolicy &policy, const CreationArguments &args) noexcept {
    try {
        IDXGISwapChain *pointer{};
        SIZE_T copied{};
        if (!args.chain || !ReadProcessMemory(GetCurrentProcess(), args.chain, &pointer, sizeof pointer, &copied) ||
            copied != sizeof pointer || !pointer)
            return false;
        // The caller has not resumed after successful creation. This is not an
        // AddRef of a discovered global: the API just returned this owned ref.
        Microsoft::WRL::ComPtr<IDXGISwapChain> owned = pointer;
        return InvokeCreated(policy, args, owned.Get()) &&
               (!policy.integrated || policy.integrated(policy.context, owned.Get()));
    } catch (...) {
        return false;
    }
}
bool Capture(CreationPolicy &policy, const CreationArguments &args) noexcept {
    __try {
        return CaptureCpp(policy, args);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool OutputStorage(IDXGISwapChain **chain, ID3D11Device **device, D3D_FEATURE_LEVEL *selected,
                   ID3D11DeviceContext **context) noexcept {
    const std::uintptr_t starts[]{reinterpret_cast<std::uintptr_t>(chain), reinterpret_cast<std::uintptr_t>(device),
                                  reinterpret_cast<std::uintptr_t>(selected),
                                  reinterpret_cast<std::uintptr_t>(context)};
    const std::size_t sizes[]{sizeof(*chain), sizeof(*device), sizeof(*selected), sizeof(*context)};
    for (unsigned i = 0; i < 4; ++i) {
        if (!starts[i])
            continue;
        if (starts[i] > UINTPTR_MAX - sizes[i])
            return false;
        for (unsigned j = 0; j < i; ++j)
            if (starts[j] && starts[i] < starts[j] + sizes[j] && starts[j] < starts[i] + sizes[i])
                return false;
        MEMORY_BASIC_INFORMATION p{};
        if (!VirtualQuery(reinterpret_cast<void *>(starts[i]), &p, sizeof p) || p.State != MEM_COMMIT ||
            (p.Protect & (PAGE_GUARD | PAGE_NOACCESS)) ||
            ((p.Protect & 255) != PAGE_READWRITE && (p.Protect & 255) != PAGE_WRITECOPY &&
             (p.Protect & 255) != PAGE_EXECUTE_READWRITE))
            return false;
        // Exact caller/output authentication still comes from policy.admit.
        // GTA's authenticated data mappings may be executable-writable; that
        // does not authorize writing instructions or arbitrary image addresses.
        const auto offset = starts[i] - reinterpret_cast<std::uintptr_t>(p.BaseAddress);
        if (offset > p.RegionSize || sizes[i] > p.RegionSize - offset)
            return false;
    }
    return true;
}
template <unsigned Index>
__declspec(noinline) HRESULT WINAPI CreateEntry(IDXGIAdapter *adapter, D3D_DRIVER_TYPE type, HMODULE software,
                                                UINT flags, const D3D_FEATURE_LEVEL *levels, UINT count, UINT sdk,
                                                const DXGI_SWAP_CHAIN_DESC *desc, IDXGISwapChain **chain,
                                                ID3D11Device **device, D3D_FEATURE_LEVEL *selected,
                                                ID3D11DeviceContext **context) {
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
    auto &record = At(Index);
    Entry entry(record);
    const CreationArguments args{desc, chain, device, context};
    const bool admitted = entry.accepted && OutputStorage(chain, device, selected, context) &&
                          record.policy.admit(record.policy.context, caller, args);
    // Preserve optional outputs and even untouched output bytes on failure.
    // These are raw transferred factory references, not additional owned refs.
    // Admission must authenticate writable, disjoint caller output storage.
    IDXGISwapChain *privateChain{};
    ID3D11Device *privateDevice{};
    ID3D11DeviceContext *privateContext{};
    D3D_FEATURE_LEVEL privateSelected{};
    if (admitted) {
        if (chain)
            std::memcpy(&privateChain, chain, sizeof privateChain);
        if (device)
            std::memcpy(&privateDevice, device, sizeof privateDevice);
        if (context)
            std::memcpy(&privateContext, context, sizeof privateContext);
        if (selected)
            std::memcpy(&privateSelected, selected, sizeof privateSelected);
    }
    const CreationArguments privateArgs{desc, chain ? &privateChain : nullptr, device ? &privateDevice : nullptr,
                                        context ? &privateContext : nullptr};
    const HRESULT result = record.original(adapter, type, software, flags, levels, count, sdk, desc,
                                           admitted ? privateArgs.chain : chain, admitted ? privateArgs.device : device,
                                           admitted ? (selected ? &privateSelected : nullptr) : selected,
                                           admitted ? privateArgs.context : context);
    if (entry.accepted && record.policy.returned)
        record.policy.returned(record.policy.context, result, admitted);
    if (SUCCEEDED(result) && admitted && entry.Current()) {
        const bool ok = Capture(record.policy, privateArgs);
        if (ok)
            ++record.captures;
        else {
            {
                std::lock_guard lock(record.mutex);
                record.accepting = false;
            }
            if (record.policy.fault)
                record.policy.fault(record.policy.context);
        }
    }
    // Factory success is distinct from integration success. On rejection the
    // game still receives its real outputs/HRESULT; no graphics success is
    // recorded and the fault handler closes graphics admission.
    if (admitted) {
        if (device)
            std::memcpy(device, &privateDevice, sizeof privateDevice);
        if (context)
            std::memcpy(context, &privateContext, sizeof privateContext);
        if (selected)
            std::memcpy(selected, &privateSelected, sizeof privateSelected);
        if (chain)
            std::memcpy(chain, &privateChain, sizeof privateChain);
    }
    return result;
}
template <std::size_t... I> auto Wrappers(std::index_sequence<I...>) {
    return std::array<DeviceCreator, Limit>{CreateEntry<static_cast<unsigned>(I)>...};
}
} // namespace
__declspec(noinline) bool CreationCapture::Install(DeviceCreator *slot, DeviceCreator expected, CreationPolicy policy) {
    auto fail = [&](InstallFailure why) {
        m_failure = why;
        return false;
    };
    if (m_index != ~0u)
        return fail(InstallFailure::AlreadyInstalled);
    if (!slot)
        return fail(InstallFailure::NullSlot);
    if (reinterpret_cast<std::uintptr_t>(slot) % alignof(void *))
        return fail(InstallFailure::MisalignedSlot);
    if (!expected)
        return fail(InstallFailure::NullOriginal);
    if (!policy.admit)
        return fail(InstallFailure::MissingAdmission);
    if (!policy.created)
        return fail(InstallFailure::MissingNotification);
    MEMORY_BASIC_INFORMATION p{};
    if (!VirtualQuery(slot, &p, sizeof p) || p.State != MEM_COMMIT || (p.Protect & (PAGE_GUARD | PAGE_NOACCESS)) ||
        ((p.Protect & 255) != PAGE_READWRITE && (p.Protect & 255) != PAGE_EXECUTE_READWRITE))
        return fail(InstallFailure::SlotPage);
    static const auto wrappers = Wrappers(std::make_index_sequence<Limit>{});
    for (auto wrapper : wrappers)
        if (expected == wrapper)
            return fail(InstallFailure::RecursiveWrapper);
    if (!Pin(reinterpret_cast<void *>(expected)))
        return fail(InstallFailure::OriginalPin);
    if (!Pin(reinterpret_cast<void *>(policy.admit)))
        return fail(InstallFailure::AdmissionPin);
    if (!Pin(reinterpret_cast<void *>(policy.created)))
        return fail(InstallFailure::NotificationPin);
    if (policy.fault && !Pin(reinterpret_cast<void *>(policy.fault)))
        return fail(InstallFailure::FaultPin);
    if (policy.returned && !Pin(reinterpret_cast<void *>(policy.returned)))
        return fail(InstallFailure::ReturnedPin);
    if (policy.integrated && !Pin(reinterpret_cast<void *>(policy.integrated)))
        return fail(InstallFailure::NotificationPin);
    unsigned index = next.load();
    while (index < Limit && !next.compare_exchange_weak(index, index + 1)) {
    }
    if (index >= Limit)
        return fail(InstallFailure::SlotsExhausted);
    if (!Pin(reinterpret_cast<void *>(wrappers[index])))
        return fail(InstallFailure::WrapperPin);
    auto &r = At(index);
    std::lock_guard lock(r.mutex);
    r.slot = slot;
    r.original = expected;
    r.wrapper = wrappers[index];
    r.policy = std::move(policy);
    r.accepting = true;
    if (!Exchange(slot, expected, r.wrapper)) {
        r.accepting = false;
        return fail(InstallFailure::SlotExchange);
    }
    m_index = index;
    m_failure = InstallFailure::None;
    return true;
}
void CreationCapture::RequestStop() noexcept {
    if (m_index != ~0u) {
        auto &r = At(m_index);
        std::lock_guard lock(r.mutex);
        r.accepting = false;
    }
}
__declspec(noinline) CreationCapture::Removal CreationCapture::RestoreAndDrain(DWORD timeoutMs) {
    if (m_index == ~0u)
        return Removal::NotInstalled;
    RequestStop();
    auto &r = At(m_index);
    std::unique_lock lock(r.mutex);
    if (!r.restored) {
        if (!Exchange(r.slot, r.wrapper, r.original))
            return Removal::Conflict;
        r.restored = true;
    }
    if (!r.drained.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&] { return r.active == 0; }))
        return Removal::Busy;
    auto release = std::move(r.policy.lifetime);
    lock.unlock();
    release.reset();
    return Removal::Restored;
}
unsigned CreationCapture::Captures() const noexcept {
    return m_index == ~0u ? 0 : At(m_index).captures.load();
}
unsigned CreationCapture::ActiveEntries() const noexcept {
    if (m_index == ~0u)
        return 0;
    auto &r = At(m_index);
    std::lock_guard lock(r.mutex);
    return r.active;
}
} // namespace scripthookv_ce::graphics
