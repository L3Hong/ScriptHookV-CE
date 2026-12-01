#include "PresentBoundaryBridge.h"
#include <intrin.h>
#include <chrono>
#include <utility>
namespace scripthookv_ce::graphics {
namespace {
constexpr std::size_t Capacity = 32;
// Never reused: another thread may already have fetched a retired entry.
std::array<void *, Capacity> &Records() {
    static auto *value = new std::array<void *, Capacity>{};
    return *value;
}
std::mutex &RegistryMutex() {
    static auto *value = new std::mutex;
    return *value;
}
struct Execution {
    void *record{};
    Execution *previous{};
    bool reset{};
};
thread_local Execution *executing{};
bool Executing(void *record) {
    for (auto *entry = executing; entry; entry = entry->previous)
        if (entry->record == record)
            return true;
    return false;
}
bool ExecutingCall(void *record) {
    for (auto *entry = executing; entry; entry = entry->previous)
        if (entry->record == record && !entry->reset)
            return true;
    return false;
}
bool ImageCode(void *address) {
    MEMORY_BASIC_INFORMATION page{};
    return address && VirtualQuery(address, &page, sizeof page) && page.State == MEM_COMMIT && page.Type == MEM_IMAGE &&
           !(page.Protect & (PAGE_GUARD | PAGE_NOACCESS)) && (page.Protect & 255) == PAGE_EXECUTE_READ;
}
__declspec(noinline) HRESULT NormalPresent(IDXGISwapChain *chain, UINT sync, UINT flags) {
    return chain->Present(sync, flags);
}
__declspec(noinline) HRESULT NormalResize(IDXGISwapChain *chain, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT flags) {
    return chain->ResizeBuffers(n, w, h, f, flags);
}
} // namespace
struct PresentBoundaryBridge::Record {
    std::mutex control;
    std::recursive_mutex operation;
    std::condition_variable drained;
    std::shared_ptr<DevelopmentGraphics> service;
    void *presentReturn{};
    void *resizeReturn{};
    Present present{};
    Resize resize{};
    unsigned active{};
    bool accepting = true, stopped{};
    Phase phase = Phase::Recreating;
    struct Entry {
        Record &record;
        std::shared_ptr<DevelopmentGraphics> service;
        Execution execution;
        bool selected{};
        Entry(Record &value, void *caller, void *expected, bool reset = false)
            : record(value), execution{&value, executing, reset} {
            std::lock_guard lock(record.control);
            ++record.active;
            executing = &execution;
            selected = record.accepting && caller == expected;
            if (selected)
                service = record.service;
        }
        ~Entry() {
            service.reset();
            executing = execution.previous;
            std::lock_guard lock(record.control);
            if (!--record.active)
                record.drained.notify_all();
        }
    };
};
struct PresentBoundaryBridge::ResetScope::Impl {
    Record &record;
    Record::Entry entry;
    std::unique_lock<std::recursive_mutex> operation;
    DWORD owner = GetCurrentThreadId();
    bool accepted{}, completed{};
    HRESULT result = E_FAIL;
    explicit Impl(Record &value) : record(value), entry(value, nullptr, nullptr, true), operation(value.operation) {
        {
            std::lock_guard lock(record.control);
            accepted = entry.service && record.accepting && entry.service->State() == Lifecycle::Active &&
                       record.phase != Phase::Stopping && record.phase != Phase::Stopped;
            if (accepted)
                record.phase = Phase::Resetting;
        }
        if (accepted)
            accepted = entry.service->BeginDeviceResetExclusion(); // queue only; never foreign-thread GPU destruction
    }
    ~Impl() {
        if (!accepted)
            return;
        if (!completed || entry.service->State() != Lifecycle::Active)
            StopAdmission(record);
        if (!entry.service->EndDeviceResetExclusion())
            StopAdmission(record);
        std::lock_guard lock(record.control);
        if (record.phase == Phase::Resetting)
            record.phase = result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET ? Phase::DeviceLost
                                                                                                    : Phase::Recreating;
        // operation unlocks BEFORE entry releases its lifetime/rundown lease.
    }
};
PresentBoundaryBridge::ResetScope::ResetScope(PresentBoundaryBridge &bridge) {
    if (!bridge.m_record)
        return;
    if (Executing(bridge.m_record)) {
        StopAdmission(*bridge.m_record);
        return;
    }
    try {
        m_impl = std::make_unique<Impl>(*bridge.m_record);
    } catch (...) {
        StopAdmission(*bridge.m_record);
        throw;
    }
    if (!m_impl->accepted) {
        StopAdmission(*bridge.m_record);
        m_impl.reset();
    }
}
PresentBoundaryBridge::ResetScope::~ResetScope() {
    if (m_impl && m_impl->owner != GetCurrentThreadId()) {
        // Contract violation: never unlock a mutex on a foreign thread or
        // release the reset lease while an unknown owner may still be active.
        StopAdmission(m_impl->record);
        (void)m_impl.release();
    }
}
bool PresentBoundaryBridge::ResetScope::Accepted() const noexcept {
    return m_impl && m_impl->accepted && m_impl->owner == GetCurrentThreadId();
}
bool PresentBoundaryBridge::ResetScope::Complete(HRESULT result) noexcept {
    if (!m_impl)
        return false;
    if (m_impl->owner != GetCurrentThreadId()) {
        StopAdmission(m_impl->record);
        return false;
    }
    if (m_impl->completed)
        return false;
    m_impl->result = result;
    m_impl->completed = true;
    return true;
    // Admission remains excluded until the scope actually leaves.
}
template <std::size_t I>
__declspec(noinline) HRESULT STDMETHODCALLTYPE PresentBoundaryBridge::PresentEntry(IDXGISwapChain *chain, UINT sync,
                                                                                   UINT flags) {
    auto &record = *static_cast<Record *>(Records()[I]);
    return DispatchPresent(record, _ReturnAddress(), chain, sync, flags);
}
template <std::size_t I>
__declspec(noinline) HRESULT STDMETHODCALLTYPE PresentBoundaryBridge::ResizeEntry(IDXGISwapChain *chain, UINT n, UINT w,
                                                                                  UINT h, DXGI_FORMAT f, UINT flags) {
    auto &record = *static_cast<Record *>(Records()[I]);
    return DispatchResize(record, _ReturnAddress(), chain, n, w, h, f, flags);
}
bool PresentBoundaryBridge::Bind(std::shared_ptr<DevelopmentGraphics> service, void *presentReturn,
                                 void *resizeReturn) {
    if (m_record || !service || service->State() != Lifecycle::Active || !service->ApplicationAcquisition() ||
        !ImageCode(presentReturn) || !ImageCode(resizeReturn))
        return false;
    HMODULE module{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(&PresentEntry<0>), &module))
        return false;
    std::lock_guard lock(RegistryMutex());
    for (std::size_t i = 0; i < Capacity; ++i)
        if (!Records()[i]) {
            auto candidate = std::make_unique<Record>();
            candidate->service = std::move(service);
            candidate->presentReturn = presentReturn;
            candidate->resizeReturn = resizeReturn;
            [&]<std::size_t... N>(std::index_sequence<N...>) {
                const std::array<Present, Capacity> present{&PresentEntry<N>...};
                const std::array<Resize, Capacity> resize{&ResizeEntry<N>...};
                candidate->present = present[i];
                candidate->resize = resize[i];
            }(std::make_index_sequence<Capacity>{});
            // Publication happens before entry addresses are returned to caller.
            Records()[i] = candidate.get();
            m_record = candidate.release();
            return true;
        }
    return false;
}
PresentBoundaryBridge::Present PresentBoundaryBridge::PresentAddress() const noexcept {
    return m_record ? m_record->present : nullptr;
}
PresentBoundaryBridge::Resize PresentBoundaryBridge::ResizeAddress() const noexcept {
    return m_record ? m_record->resize : nullptr;
}
PresentBoundaryBridge::Phase PresentBoundaryBridge::CurrentPhase() const noexcept {
    if (!m_record)
        return Phase::Unbound;
    std::lock_guard lock(m_record->control);
    return m_record->phase;
}
HRESULT PresentBoundaryBridge::DispatchPresent(Record &record, void *caller, IDXGISwapChain *chain, UINT sync,
                                               UINT flags) {
    if (!chain)
        return E_INVALIDARG;
    // A normal COM path must not resolve back into this entry. There is no
    // independent original result to preserve in such a cycle; close graphics
    // rather than recursively invoking a corrupted/misconfigured dispatch.
    if (ExecutingCall(&record) && caller != record.presentReturn) {
        StopAdmission(record);
        return DXGI_ERROR_INVALID_CALL;
    }
    Record::Entry entry(record, caller, record.presentReturn);
    std::lock_guard serial(record.operation);
    bool graphics{};
    {
        std::lock_guard lock(record.control);
        graphics =
            entry.service && record.accepting && !(flags & DXGI_PRESENT_TEST) &&
            (record.phase == Phase::Active || record.phase == Phase::Recreating || record.phase == Phase::DeviceLost);
        if (graphics)
            record.phase = Phase::Presenting;
    }
    std::optional<PresentAdapter::ApplicationFrame> frame;
    if (graphics) {
        try {
            entry.service->ApplicationAcquisition()->BeginPresent(frame, chain, flags, GetTickCount());
        } catch (...) {
            entry.service->RequestStop();
        }
    }
    // This is the receiver's NORMAL COM dispatch. No saved target/relay, no
    // third-party pointer swap and no code-body acceptance policy change.
    HRESULT result{};
    try {
        result = NormalPresent(chain, sync, flags);
    } catch (...) {
        StopAdmission(record);
        throw;
    }
    if (frame)
        frame->Complete(result);
    if (entry.service && entry.service->State() != Lifecycle::Active)
        StopAdmission(record);
    if (graphics) {
        std::lock_guard lock(record.control);
        if (record.phase == Phase::Presenting)
            record.phase = result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET ? Phase::DeviceLost
                           : frame && frame->ResourcesReady()                                       ? Phase::Active
                                                                                                    : Phase::Recreating;
    }
    return result;
}
HRESULT PresentBoundaryBridge::DispatchResize(Record &record, void *caller, IDXGISwapChain *chain, UINT n, UINT w,
                                              UINT h, DXGI_FORMAT f, UINT flags) {
    if (!chain)
        return E_INVALIDARG;
    // A callback cannot wait for its own backbuffer references to disappear.
    // No game provider is admitted until its reset contract excludes this case.
    if (ExecutingCall(&record)) {
        StopAdmission(record);
        return DXGI_ERROR_INVALID_CALL;
    }
    Record::Entry entry(record, caller, record.resizeReturn);
    std::lock_guard serial(record.operation);
    bool standalone{};
    {
        std::lock_guard lock(record.control);
        standalone = entry.service && record.accepting && record.phase != Phase::Resetting;
        if (standalone)
            record.phase = Phase::Resetting;
    }
    if (standalone)
        entry.service->RequestDeviceReset();
    std::optional<PresentAdapter::ApplicationResize> resize;
    if (entry.service) {
        try {
            entry.service->ApplicationAcquisition()->BeginResize(resize, chain);
        } catch (...) {
            entry.service->RequestStop();
        }
    }
    HRESULT result{};
    try {
        result = NormalResize(chain, n, w, h, f, flags);
    } catch (...) {
        StopAdmission(record);
        throw;
    }
    if (resize)
        resize->Complete(result);
    if (entry.service && entry.service->State() != Lifecycle::Active)
        StopAdmission(record);
    if (standalone) {
        std::lock_guard lock(record.control);
        if (record.phase == Phase::Resetting)
            record.phase = result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET ? Phase::DeviceLost
                                                                                                    : Phase::Recreating;
    }
    return result;
}
void PresentBoundaryBridge::StopAdmission(Record &record) noexcept {
    std::shared_ptr<DevelopmentGraphics> service;
    {
        std::lock_guard lock(record.control);
        record.accepting = false;
        service = record.service;
        if (!record.stopped)
            record.phase = Phase::Stopping;
    }
    if (service)
        service->RequestStop();
}
void PresentBoundaryBridge::RequestStop() noexcept {
    if (m_record)
        StopAdmission(*m_record);
}
bool PresentBoundaryBridge::Stop(DWORD timeoutMs) {
    RequestStop();
    if (!m_record)
        return true;
    if (Executing(m_record))
        return false;
    std::shared_ptr<DevelopmentGraphics> service;
    {
        std::unique_lock lock(m_record->control);
        if (!m_record->drained.wait_for(lock, std::chrono::milliseconds(timeoutMs),
                                        [&] { return m_record->active == 0; }))
            return false;
        if (m_record->stopped)
            return true;
        service = m_record->service;
    }
    if (service && !service->Stop(0))
        return false;
    {
        std::lock_guard lock(m_record->control);
        m_record->stopped = true;
        m_record->phase = Phase::Stopped;
        m_record->service.reset();
    }
    return true;
}
} // namespace scripthookv_ce::graphics
