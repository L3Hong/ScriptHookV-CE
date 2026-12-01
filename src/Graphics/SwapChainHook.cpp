#include "SwapChainHook.h"
#include "DxgiAbi.h"
#include <array>
#include <algorithm>
#include <condition_variable>
#include <chrono>
#include <dxgi1_6.h>
namespace scripthookv_ce::graphics {
namespace {
bool ForwardEntry(void *address, HMODULE image) noexcept {
    MEMORY_BASIC_INFORMATION p{};
    if (!address || !image || !VirtualQuery(address, &p, sizeof p) || p.State != MEM_COMMIT || p.Type != MEM_IMAGE ||
        p.AllocationBase != image || (p.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    const auto a = p.Protect & 255;
    if (a != PAGE_EXECUTE_READ && a != PAGE_EXECUTE_READWRITE && a != PAGE_EXECUTE_WRITECOPY)
        return false;
    HMODULE owner{};
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                              reinterpret_cast<LPCWSTR>(address), &owner) &&
           owner == image;
}
} // namespace
TargetSafety AssessTargetSafety(void *functionAddress, HMODULE expectedModule) noexcept {
    if (!functionAddress)
        return TargetSafety::Invalid;
    MEMORY_BASIC_INFORMATION entryMem{};
    if (!VirtualQuery(functionAddress, &entryMem, sizeof entryMem))
        return TargetSafety::Invalid;
    if (entryMem.State != MEM_COMMIT || entryMem.Type != MEM_IMAGE)
        return TargetSafety::PrivateHeapDetour;
    if (entryMem.Protect & (PAGE_GUARD | PAGE_NOACCESS))
        return TargetSafety::Invalid;
    const auto prot = entryMem.Protect & 0xff;
    if (prot != PAGE_EXECUTE && prot != PAGE_EXECUTE_READ && prot != PAGE_EXECUTE_READWRITE &&
        prot != PAGE_EXECUTE_WRITECOPY)
        return TargetSafety::Invalid;

    HMODULE entryModule = reinterpret_cast<HMODULE>(entryMem.AllocationBase);
    if (expectedModule && entryModule != expectedModule)
        return TargetSafety::ForeignImageDetour;

    std::array<unsigned char, 16> code{};
    SIZE_T read{};
    if (!ReadProcessMemory(GetCurrentProcess(), functionAddress, code.data(), code.size(), &read) || read < 5)
        return TargetSafety::Invalid;

    const auto entry = reinterpret_cast<std::uintptr_t>(functionAddress);
    std::uintptr_t dest = 0;
    bool hasBranch = false;

    if (code[0] == 0xe9) {
        std::int32_t disp{};
        std::memcpy(&disp, code.data() + 1, 4);
        dest = entry + 5 + disp;
        hasBranch = true;
    } else if (code[0] == 0xeb) {
        std::int8_t disp = static_cast<std::int8_t>(code[1]);
        dest = entry + 2 + disp;
        hasBranch = true;
    } else if (code[0] == 0xff && code[1] == 0x25) {
        std::int32_t disp{};
        std::memcpy(&disp, code.data() + 2, 4);
        const auto cell = entry + 6 + disp;
        std::uintptr_t target{};
        if (ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void *>(cell), &target, sizeof target, &read) &&
            read == sizeof target) {
            dest = target;
            hasBranch = true;
        } else
            return TargetSafety::Invalid;
    } else if (code[0] == 0x48 && code[1] == 0xb8 && code[10] == 0xff && code[11] == 0xe0) {
        std::memcpy(&dest, code.data() + 2, 8);
        hasBranch = true;
    } else if (code[0] == 0x49 && code[1] == 0xbb && code[10] == 0x41 && code[11] == 0xff && code[12] == 0xe3) {
        std::memcpy(&dest, code.data() + 2, 8);
        hasBranch = true;
    }

    if (!hasBranch)
        return TargetSafety::Clean;

    MEMORY_BASIC_INFORMATION destMem{};
    if (!VirtualQuery(reinterpret_cast<void *>(dest), &destMem, sizeof destMem))
        return TargetSafety::Invalid;
    if (destMem.State != MEM_COMMIT)
        return TargetSafety::Invalid;
    if (destMem.Type != MEM_IMAGE)
        return TargetSafety::PrivateHeapDetour;

    HMODULE destModule = reinterpret_cast<HMODULE>(destMem.AllocationBase);
    if (destModule == entryModule)
        return TargetSafety::SameModuleBranch;
    return TargetSafety::ForeignImageDetour;
}

namespace {
constexpr unsigned Limit = 32, MaxSlots = 64;
using Resize = HRESULT(STDMETHODCALLTYPE *)(IDXGISwapChain *, UINT, UINT, UINT, DXGI_FORMAT, UINT);
struct Record {
    std::mutex mutex;
    std::condition_variable drained;
    std::array<void *, MaxSlots> table{};
    void **original{};
    PresentAdapter::Forward present{};
    Resize resize{};
    Microsoft::WRL::ComPtr<IDXGISwapChain> chain;
    std::shared_ptr<GraphicsSession> session;
    DWORD owner{};
    unsigned active{};
    bool accepting{}, restored{}, published{}, cleaning{}, dispatching{}, retiring{};
};
// Immutable entry tables/original targets survive CRT/plugin teardown and stale
// prefetched wrapper pointers. Slots are never reused (bounded, fail closed).
Record &At(unsigned index) {
    static auto *records = new std::array<Record, Limit>;
    return (*records)[index];
}
std::atomic<unsigned> next{};
template <class T> void Extent(IDXGISwapChain *chain, unsigned version, std::size_t &slots) {
    Microsoft::WRL::ComPtr<T> extension;
    if (SUCCEEDED(chain->QueryInterface(IID_PPV_ARGS(&extension))) &&
        static_cast<void *>(extension.Get()) == static_cast<void *>(chain))
        slots = SwapChainInterfaceSlots(version);
}
bool Pin(void *address) {
    MEMORY_BASIC_INFORMATION page{};
    if (!VirtualQuery(address, &page, sizeof page) || page.State != MEM_COMMIT || page.Type != MEM_IMAGE ||
        (page.Protect & (PAGE_GUARD | PAGE_NOACCESS)))
        return false;
    const auto protection = page.Protect & 0xff;
    if (protection != PAGE_EXECUTE && protection != PAGE_EXECUTE_READ && protection != PAGE_EXECUTE_READWRITE &&
        protection != PAGE_EXECUTE_WRITECOPY)
        return false;
    HMODULE module{};
    return GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                              reinterpret_cast<LPCWSTR>(address), &module) != FALSE;
}
bool Exchange(IDXGISwapChain *chain, void **expected, void **replacement) noexcept {
    __try {
        return InterlockedCompareExchangePointer(reinterpret_cast<void *volatile *>(chain), replacement, expected) ==
               expected;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool FinishOnOwner(Record &);
struct Entry {
    Record &record;
    PresentAdapter *adapter{};
    bool entered{}, exclusive{};
    Entry *previous{};
    inline static thread_local Entry *current{};
    explicit Entry(Record &r) : record(r) {
        std::lock_guard lock(r.mutex);
        // Nonblocking admission, including stale forwarders. Never wait for a
        // callback/overlay which may synchronously reenter on this thread.
        if (r.cleaning)
            return;
        // A released session is terminal: no callbacks or GPU resources can
        // be readmitted on this record. Stale wrappers retain their immutable,
        // pinned original targets; callback exclusion must not reject native
        // overlap/reentry after completed owner-side retirement. The caller
        // still owns the receiver, as for every ordinary COM invocation.
        // A callback may synchronously reenter Present on the same owner
        // thread.  It must still reach the immutable original target exactly
        // once, while a concurrent/foreign dispatch remains fail-closed.
        if (r.session) {
            if (r.dispatching && !ActiveOnThisThread(r))
                return;
            if (!r.dispatching) {
                r.dispatching = true;
                exclusive = true;
            }
        }
        entered = true;
        ++r.active;
        if (r.accepting)
            adapter = &r.session->adapter;
        previous = current;
        current = this;
    }
    static bool ActiveOnThisThread(const Record &r) noexcept {
        for (auto *entry = current; entry; entry = entry->previous)
            if (&entry->record == &r)
                return true;
        return false;
    }
    ~Entry() {
        if (entered) {
            current = previous;
            bool finish{};
            {
                std::lock_guard lock(record.mutex);
                if (exclusive)
                    record.dispatching = false;
                if (!--record.active) {
                    record.drained.notify_all();
                    finish = !record.accepting;
                }
            }
            if (finish)
                try {
                    FinishOnOwner(record);
                } catch (...) {
                }
        }
    }
};
bool FinishOnOwner(Record &r) {
    std::shared_ptr<GraphicsSession> session;
    DWORD installer{};
    {
        std::lock_guard lock(r.mutex);
        if (!r.session)
            return r.restored && !r.chain;
        if (r.accepting || r.active || r.cleaning || r.retiring)
            return false;
        session = r.session;
        installer = r.owner;
    }
    const auto renderOwner = session->adapter.Owner();
    if (GetCurrentThreadId() != (renderOwner ? renderOwner : installer))
        return false;
    {
        std::lock_guard lock(r.mutex);
        if (r.accepting || r.active || r.cleaning || r.retiring || r.session != session)
            return false;
        if (!r.restored) {
            if (!Exchange(r.chain.Get(), r.table.data(), r.original))
                return false;
            r.restored = true;
        }
        r.cleaning = true;
    }
    const bool stopped = session->adapter.Shutdown();
    Microsoft::WRL::ComPtr<IDXGISwapChain> release;
    {
        std::lock_guard lock(r.mutex);
        r.cleaning = false;
        if (!stopped)
            return false;
        r.session.reset();
        release.Swap(r.chain);
    }
    release.Reset();
    return true;
}
template <unsigned Index> HRESULT STDMETHODCALLTYPE PresentEntry(IDXGISwapChain *chain, UINT sync, UINT flags) {
    auto &record = At(Index);
    Entry entry(record);
    if (!entry.entered)
        return DXGI_ERROR_INVALID_CALL;
    if (entry.adapter)
        return entry.adapter->Present(chain, sync, flags, record.present, GetTickCount());
    const auto result = record.present(chain, sync, flags);
    // A stopped entry forwards only. Its actual render owner can complete the
    // deferred GPU rundown even when installation happened on a creator thread.
    try {
        FinishOnOwner(record);
    } catch (...) {
    }
    return result;
}
template <unsigned Index>
HRESULT STDMETHODCALLTYPE ResizeEntry(IDXGISwapChain *chain, UINT count, UINT width, UINT height, DXGI_FORMAT format,
                                      UINT flags) {
    auto &record = At(Index);
    Entry entry(record);
    if (!entry.entered)
        return DXGI_ERROR_INVALID_CALL;
    if (entry.adapter)
        return entry.adapter->Resize(chain, count, width, height, format, flags, record.resize);
    return record.resize(chain, count, width, height, format, flags);
}
template <std::size_t... I> auto Presents(std::index_sequence<I...>) {
    return std::array<PresentAdapter::Forward, Limit>{PresentEntry<static_cast<unsigned>(I)>...};
}
template <std::size_t... I> auto Resizes(std::index_sequence<I...>) {
    return std::array<Resize, Limit>{ResizeEntry<static_cast<unsigned>(I)>...};
}
} // namespace
bool SwapChainHook::ImmutableModuleTable(IDXGISwapChain *chain, void *const *methods, std::size_t count) noexcept {
    if (!chain || !methods || count < 18 || count > MaxSlots)
        return false;
    void **table{};
    SIZE_T copied{};
    if (!ReadProcessMemory(GetCurrentProcess(), chain, &table, sizeof table, &copied) || copied != sizeof table)
        return false;
    MEMORY_BASIC_INFORMATION p{};
    if (!VirtualQuery(table, &p, sizeof p) || p.State != MEM_COMMIT || p.Type != MEM_IMAGE ||
        p.Protect != PAGE_READONLY)
        return false;
    const auto offset = reinterpret_cast<std::uintptr_t>(table) - reinterpret_cast<std::uintptr_t>(p.BaseAddress);
    if (offset > p.RegionSize || count * sizeof(void *) > p.RegionSize - offset)
        return false;
    HMODULE module{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                            reinterpret_cast<LPCWSTR>(table), &module) ||
        module != p.AllocationBase)
        return false;
    std::array<void *, MaxSlots> observed{};
    if (!ReadProcessMemory(GetCurrentProcess(), table, observed.data(), count * sizeof(void *), &copied) ||
        copied != count * sizeof(void *))
        return false;
    return std::equal(observed.begin(), observed.begin() + count, methods);
}
bool SwapChainHook::Install(IDXGISwapChain *chain, std::shared_ptr<GraphicsSession> session, HookProof proof) {
    if (reinterpret_cast<std::uintptr_t>(chain) % alignof(void *))
        return false;
    if (m_slot != ~0u || !chain || !session || proof.owner != GetCurrentThreadId() || !proof.verify)
        return false;
    for (unsigned i = 0; i < (std::min)(next.load(), Limit); ++i) {
        auto &existing = At(i);
        std::lock_guard lock(existing.mutex);
        if (existing.published && !existing.restored && existing.chain.Get() == chain)
            return false;
    }
    const auto slots = BaseSwapChainSlots();
    if (proof.slots < slots.count || proof.slots > MaxSlots)
        return false;
    // Caller already owns a COM reference; this AddRef is not a license to read
    // an unvalidated pointer decoded from a GTA global.
    Microsoft::WRL::ComPtr<IDXGISwapChain> retained = chain;
    auto extent = slots.count;
    Extent<IDXGISwapChain1>(chain, 1, extent);
    Extent<IDXGISwapChain2>(chain, 2, extent);
    Extent<IDXGISwapChain3>(chain, 3, extent);
    Extent<IDXGISwapChain4>(chain, 4, extent);
    if (proof.slots != extent)
        return false; // never truncate known extended interfaces
    void **original{};
    SIZE_T copied{};
    if (!ReadProcessMemory(GetCurrentProcess(), chain, &original, sizeof original, &copied) ||
        copied != sizeof original)
        return false;
    std::array<void *, MaxSlots> table{};
    if (!ReadProcessMemory(GetCurrentProcess(), original, table.data(), proof.slots * sizeof(void *), &copied) ||
        copied != proof.slots * sizeof(void *) || !proof.verify(chain, table.data(), proof.slots))
        return false;
    MEMORY_BASIC_INFORMATION page{};
    if (!VirtualQuery(chain, &page, sizeof page) || page.State != MEM_COMMIT ||
        (page.Protect & (PAGE_GUARD | PAGE_NOACCESS)) ||
        ((page.Protect & 0xff) != PAGE_READWRITE && (page.Protect & 0xff) != PAGE_EXECUTE_READWRITE))
        return false;
    auto present = reinterpret_cast<PresentAdapter::Forward>(table[slots.present]);
    auto resize = reinterpret_cast<Resize>(table[slots.resize]);
    static const auto presents = Presents(std::make_index_sequence<Limit>{});
    static const auto resizes = Resizes(std::make_index_sequence<Limit>{});
    for (unsigned i = 0; i < Limit; ++i)
        if (present == presents[i] || resize == resizes[i])
            return false; // never layer over our own wrapper

    // Conservative foreign-detour detection:
    // If original function branches to unbacked private heap memory (e.g. MinHook VirtualAlloc trampoline),
    // its lifetime cannot be guaranteed. Fail closed immediately before enabling dependent graphics functionality.
    if (proof.forwardImage) {
        if (!ForwardEntry(reinterpret_cast<void *>(present), proof.forwardImage) ||
            !ForwardEntry(reinterpret_cast<void *>(resize), proof.forwardImage))
            return false;
    } else {
        const auto safetyPresent = AssessTargetSafety(reinterpret_cast<void *>(present));
        const auto safetyResize = AssessTargetSafety(reinterpret_cast<void *>(resize));
        if (safetyPresent == TargetSafety::PrivateHeapDetour || safetyPresent == TargetSafety::Invalid ||
            safetyResize == TargetSafety::PrivateHeapDetour || safetyResize == TargetSafety::Invalid)
            return false;
    }

    if (!present || !resize || !Pin(reinterpret_cast<void *>(present)) || !Pin(reinterpret_cast<void *>(resize)))
        return false;
    unsigned index = next.load();
    while (index < Limit && !next.compare_exchange_weak(index, index + 1)) {
    }
    if (index >= Limit)
        return false; // saturate; never wrap/reuse retired wrapper identities
    if (!Pin(reinterpret_cast<void *>(presents[index])))
        return false;
    auto &r = At(index);
    std::unique_lock publication(r.mutex);
    r.original = original;
    r.present = present;
    r.resize = resize;
    r.owner = proof.owner;
    r.table = table;
    r.table[slots.present] = reinterpret_cast<void *>(presents[index]);
    r.table[slots.resize] = reinterpret_cast<void *>(resizes[index]);
    r.chain = retained;
    r.session = std::move(session);
    r.accepting = true;
    if (!Exchange(chain, original, r.table.data())) {
        r.accepting = false;
        auto releaseSession = std::move(r.session);
        Microsoft::WRL::ComPtr<IDXGISwapChain> releaseChain;
        releaseChain.Swap(r.chain);
        publication.unlock();
        return false;
    }
    r.published = true;
    m_slot = index;
    return true;
}
void SwapChainHook::RequestStop() noexcept {
    if (m_slot == ~0u)
        return;
    auto &r = At(m_slot);
    std::lock_guard lock(r.mutex);
    r.accepting = false;
    r.retiring = false;
    if (r.session)
        r.session->adapter.RequestStop();
}
bool SwapChainHook::RetireGenerationOnOwner() {
    if (m_slot == ~0u)
        return false;
    auto &r = At(m_slot);
    std::shared_ptr<GraphicsSession> session;
    {
        std::lock_guard lock(r.mutex);
        if (!r.session)
            return r.restored && !r.chain;
        r.accepting = false;
        r.retiring = true;
        const auto owner = r.session->adapter.Owner();
        if (r.active || r.cleaning || GetCurrentThreadId() != (owner ? owner : r.owner))
            return false;
        // Conditional restoration only after every admitted forward drains.
        if (!r.restored) {
            if (!Exchange(r.chain.Get(), r.table.data(), r.original))
                return false;
            r.restored = true;
        }
        r.cleaning = true;
        session = r.session;
    }
    const bool retired = session->adapter.RetireGeneration(r.chain.Get());
    Microsoft::WRL::ComPtr<IDXGISwapChain> release;
    {
        std::lock_guard lock(r.mutex);
        r.cleaning = false;
        if (!retired)
            return false;
        r.session.reset();
        release.Swap(r.chain);
    }
    return true;
}
SwapChainHook::Removal SwapChainHook::RestoreAndDrain(DWORD timeout) {
    if (m_slot == ~0u)
        return Removal::NotInstalled;
    if (g_processTerminating.load(std::memory_order_acquire))
        return Removal::Restored;
    RequestStop();
    auto &r = At(m_slot);
    std::unique_lock lock(r.mutex);
    // A caller cannot drain itself. Keep interception installed until its
    // owner-side epilogue can restore after callback/forward completion.
    if (Entry::ActiveOnThisThread(r))
        return Removal::Busy;
    if (!r.drained.wait_for(lock, std::chrono::milliseconds(timeout), [&] { return r.active == 0; }))
        return Removal::Busy;
    // Do not expose the original vtable while an admitted callback can still
    // hold backbuffer resources: direct ResizeBuffers would bypass admission.
    if (!r.restored) {
        if (!Exchange(r.chain.Get(), r.table.data(), r.original))
            return Removal::Conflict;
        r.restored = true;
    }
    return Removal::Restored;
}
bool SwapChainHook::ReleaseOnOwner() {
    return m_slot != ~0u && FinishOnOwner(At(m_slot));
}
bool SwapChainHook::Installed() const {
    if (m_slot == ~0u)
        return false;
    auto &r = At(m_slot);
    std::lock_guard lock(r.mutex);
    return r.published && !r.restored;
}
DWORD SwapChainHook::CleanupOwner() const {
    if (m_slot == ~0u)
        return 0;
    auto &r = At(m_slot);
    std::lock_guard lock(r.mutex);
    if (!r.session)
        return 0;
    const auto render = r.session->adapter.Owner();
    return render ? render : r.owner;
}
} // namespace scripthookv_ce::graphics
