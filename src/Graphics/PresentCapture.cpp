#include "PresentCapture.h"
#include <array>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <intrin.h>
namespace scripthookv_ce::graphics {
namespace {
struct Record {
    std::mutex mutex;
    std::condition_variable drained;
    PresentAdapter::Forward *slot{};
    PresentAdapter::Forward original{}, wrapper{};
    HMODULE image{};
    PresentCapturePolicy policy;
    unsigned active{}, captures{};
    bool accepting{}, claimed{}, restored{};
};
constexpr unsigned Limit = 16;
Record &At(unsigned i) {
    static auto *records = new std::array<Record, Limit>;
    return (*records)[i];
}
std::atomic<unsigned> next{};
thread_local Record *notifying{};
bool Pin(void *pointer) {
    HMODULE module{};
    return pointer && GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                         reinterpret_cast<LPCWSTR>(pointer), &module);
}
bool EntryInImage(PresentAdapter::Forward entry, HMODULE image) noexcept {
    MEMORY_BASIC_INFORMATION p{};
    if (!entry || !image || !VirtualQuery(reinterpret_cast<void *>(entry), &p, sizeof p) || p.State != MEM_COMMIT ||
        p.Type != MEM_IMAGE || p.AllocationBase != image || (p.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    const auto a = p.Protect & 255;
    return a == PAGE_EXECUTE_READ || a == PAGE_EXECUTE_READWRITE || a == PAGE_EXECUTE_WRITECOPY;
}
// No executable bytes change. CAS never overwrites a newer table owner.
bool Swap(Record &r, PresentAdapter::Forward expected, PresentAdapter::Forward replacement,
          bool *published = nullptr) noexcept {
    MEMORY_BASIC_INFORMATION page{};
    if (!VirtualQuery(r.slot, &page, sizeof page) || page.State != MEM_COMMIT || page.Type != MEM_IMAGE ||
        page.AllocationBase != r.image || (page.Protect & (PAGE_GUARD | PAGE_NOACCESS)) ||
        (page.Protect & 255) != PAGE_READONLY)
        return false;
    DWORD prior{};
    if (!VirtualProtect(r.slot, sizeof(void *), PAGE_READWRITE, &prior))
        return false;
    bool changed{};
    __try {
        changed = InterlockedCompareExchangePointer(
                      reinterpret_cast<void *volatile *>(r.slot), reinterpret_cast<void *>(replacement),
                      reinterpret_cast<void *>(expected)) == reinterpret_cast<void *>(expected);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    if (published)
        *published = changed;
    DWORD unused{};
    const bool restored = VirtualProtect(r.slot, sizeof(void *), prior, &unused) != FALSE;
    // On failed protection restoration, keep all records/code pinned. Never
    // report installation/removal as complete or release callback context.
    return changed && restored;
}
bool NotifyCpp(Record &r, IDXGISwapChain *chain, PresentNotificationFault &evidence) noexcept {
    try {
        evidence.step = 1;
        Microsoft::WRL::ComPtr<IDXGISwapChain> owned = chain;
        evidence.step = 2;
        r.policy.captured(r.policy.context, owned.Get());
        evidence.step = 3;
        return true;
    } catch (...) {
        evidence.exceptionCode = 0xe06d7363;
        return false;
    }
}
int ExceptionEvidence(EXCEPTION_POINTERS *exception, PresentNotificationFault &evidence) noexcept {
    evidence.exceptionCode = exception->ExceptionRecord->ExceptionCode;
    evidence.exceptionAddress = reinterpret_cast<std::uintptr_t>(exception->ExceptionRecord->ExceptionAddress);
    return EXCEPTION_EXECUTE_HANDLER;
}
bool Notify(Record &r, IDXGISwapChain *chain, PresentNotificationFault &evidence) noexcept {
    __try {
        return NotifyCpp(r, chain, evidence);
    } __except (ExceptionEvidence(GetExceptionInformation(), evidence)) {
        return false;
    }
}
template <unsigned I> HRESULT STDMETHODCALLTYPE Entry(IDXGISwapChain *chain, UINT sync, UINT flags) {
    auto &r = At(I);
    bool active{};
    {
        std::lock_guard lock(r.mutex);
        if (r.accepting) {
            ++r.active;
            active = true;
        }
    }
    if (active) {
        const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress());
        bool selected = r.policy.admit(r.policy.context, caller, chain, flags);
        if (selected) {
            std::lock_guard lock(r.mutex);
            selected = r.accepting && !r.claimed;
            if (selected)
                r.claimed = true;
        }
        if (selected) {
            PresentNotificationFault evidence{GetCurrentThreadId(),
                                              0,
                                              0,
                                              reinterpret_cast<std::uintptr_t>(chain),
                                              reinterpret_cast<std::uintptr_t>(r.original),
                                              0};
            auto *previous = notifying;
            notifying = &r;
            const bool ok = Notify(r, chain, evidence);
            notifying = previous;
            {
                std::lock_guard lock(r.mutex);
                r.accepting = false;
                if (ok)
                    ++r.captures;
            }
            if (!ok) {
                if (r.policy.exception)
                    r.policy.exception(r.policy.context, evidence);
                if (r.policy.fault)
                    r.policy.fault(r.policy.context);
            }
        }
        {
            std::lock_guard lock(r.mutex);
            if (!--r.active)
                r.drained.notify_all();
        }
    }
    // Immutable original, not a call through chain->Present: no recursion, even
    // when the existing object hook saved this bootstrap as its forwarder.
    return r.original(chain, sync, flags);
}
template <std::size_t... I> auto Entries(std::index_sequence<I...>) {
    return std::array<PresentAdapter::Forward, Limit>{Entry<static_cast<unsigned>(I)>...};
}
} // namespace
bool PresentCapture::Install(PresentAdapter::Forward *slot, PresentAdapter::Forward original, HMODULE image,
                             PresentCapturePolicy policy) {
    if (index_ != ~0u || !slot || reinterpret_cast<std::uintptr_t>(slot) % sizeof(void *) || !original || !image ||
        !policy.admit || !policy.captured || !EntryInImage(original, image))
        return false;
    if (!Pin(reinterpret_cast<void *>(original)) || !Pin(reinterpret_cast<void *>(policy.admit)) ||
        !Pin(reinterpret_cast<void *>(policy.captured)) ||
        (policy.fault && !Pin(reinterpret_cast<void *>(policy.fault))) ||
        (policy.exception && !Pin(reinterpret_cast<void *>(policy.exception))))
        return false;
    static const auto entries = Entries(std::make_index_sequence<Limit>{});
    for (auto entry : entries)
        if (original == entry)
            return false;
    auto i = next.load();
    while (i < Limit && !next.compare_exchange_weak(i, i + 1)) {
    }
    if (i >= Limit)
        return false;
    if (!Pin(reinterpret_cast<void *>(entries[i])))
        return false;
    auto &r = At(i);
    std::lock_guard lock(r.mutex);
    r.slot = slot;
    r.original = original;
    r.wrapper = entries[i];
    r.image = image;
    r.policy = policy;
    r.accepting = true;
    index_ = i;
    bool published{};
    if (!Swap(r, original, r.wrapper, &published)) {
        r.accepting = false;
        if (!published)
            index_ = ~0u;
        return false;
    }
    return true;
}
void PresentCapture::RequestStop() noexcept {
    const auto i = index_.load();
    if (i != ~0u) {
        auto &r = At(i);
        std::lock_guard lock(r.mutex);
        r.accepting = false;
    }
}
bool PresentCapture::RestoreForHandoff() noexcept {
    const auto i = index_.load();
    if (i == ~0u)
        return false;
    auto &r = At(i);
    std::lock_guard lock(r.mutex);
    if (notifying != &r || !r.claimed || !r.active || !r.accepting || r.restored)
        return false;
    r.accepting = false;
    if (!Swap(r, r.wrapper, r.original))
        return false;
    r.restored = true;
    return true;
}
PresentCapture::Removal PresentCapture::RestoreAndDrain(DWORD timeout) {
    const auto i = index_.load();
    if (i == ~0u)
        return Removal::NotInstalled;
    RequestStop();
    auto &r = At(i);
    std::unique_lock lock(r.mutex);
    if (!r.restored) {
        if (!Swap(r, r.wrapper, r.original))
            return Removal::Conflict;
        r.restored = true;
    }
    if (!r.drained.wait_for(lock, std::chrono::milliseconds(timeout), [&] { return !r.active; }))
        return Removal::Busy;
    return Removal::Restored;
}
unsigned PresentCapture::Captures() const noexcept {
    const auto i = index_.load();
    if (i == ~0u)
        return 0;
    auto &r = At(i);
    std::lock_guard lock(r.mutex);
    return r.captures;
}
} // namespace scripthookv_ce::graphics
