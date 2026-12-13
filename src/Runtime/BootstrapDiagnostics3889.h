#include "../Engine/GameBuildProfile3889.h"
#pragma once
#include "Registration3889.h"
#include <windows.h>
#include <array>
#include <cstring>
#include <intrin.h>
namespace scripthookv_ce::runtime::bootstrap3889 {
inline constexpr std::uintptr_t VtableRva = scripthookv_ce::game::legacy3889::DerivedVtable,
                                SlotRva = VtableRva + scripthookv_ce::game::legacy3889::TickSlot,
                                TickRva = scripthookv_ce::game::legacy3889::Tick,
                                WrapperRva = scripthookv_ce::game::legacy3889::Wrapper;
struct Diagnostic {
    const char *reason{};
    const char *branch{};
    const char *api{"none"};
    std::uintptr_t base{}, address{}, expected{}, observed{}, replacement{}, vtable{}, slot{};
    DWORD error{};
    SIZE_T transferred{};
    unsigned bootstrapState{};
    MEMORY_BASIC_INFORMATION memory{};
    DWORD queryError{};
    bool atomicAttempted{}, atomicMatched{}, rollbackAttempted{}, rollbackMatched{};
    std::uintptr_t rollbackObserved{};
    DWORD restoreError{}, writableProtection{}, protectPrevious{}, restoreRequested{};
    bool neighborsChecked{}, neighborsUnchanged{};
    unsigned neighborIndex{};
    std::uintptr_t neighborExpected{}, neighborObserved{};
    std::array<unsigned char, 32> expectedBytes{}, observedBytes{};
    std::size_t byteCount{};
};
using Sink = void (*)(void *, const Diagnostic &) noexcept;
inline void Emit(Sink sink, void *context, Diagnostic detail) noexcept {
    const auto saved = GetLastError();
    if (detail.address) {
        SetLastError(ERROR_SUCCESS);
        if (!VirtualQuery(reinterpret_cast<void *>(detail.address), &detail.memory, sizeof detail.memory))
            detail.queryError = GetLastError();
    }
    if (sink)
        sink(context, detail);
    SetLastError(saved);
}
struct Probe {
    const char *branch;
    std::uintptr_t rva;
    const unsigned char *bytes;
    std::size_t size;
};
inline constexpr auto &TickBytes = scripthookv_ce::game::legacy3889::Evidence_TickBytes;
inline constexpr auto &CallBytes = scripthookv_ce::game::legacy3889::Evidence_CallBytes;
inline constexpr auto &LookupBytes = scripthookv_ce::game::legacy3889::Evidence_LookupBytes;
inline constexpr auto &WrapperBytes = scripthookv_ce::game::legacy3889::Evidence_WrapperBytes;
inline constexpr auto &NativeBytes = scripthookv_ce::game::legacy3889::Evidence_NativeBytes;
inline constexpr std::array<Probe, 5> Probes{
    {{"Probe.Tick", TickRva, TickBytes, sizeof TickBytes},
     {"Probe.DispatchCall", scripthookv_ce::game::legacy3889::DispatchCall, CallBytes, sizeof CallBytes},
     {"Probe.Lookup", scripthookv_ce::game::legacy3889::ProgramLookup, LookupBytes, sizeof LookupBytes},
     {"Probe.Wrapper", WrapperRva, WrapperBytes, sizeof WrapperBytes},
     {"Probe.NativeCall", scripthookv_ce::game::legacy3889::NativeSite, NativeBytes, sizeof NativeBytes}}};
inline bool VerifyCode(const registration3889::Reader &reader, std::uintptr_t base, Sink sink, void *context) noexcept {
    for (const auto &probe : Probes) {
        Diagnostic d{};
        d.base = base;
        d.address = base + probe.rva;
        d.branch = probe.branch;
        d.byteCount = probe.size;
        std::memcpy(d.expectedBytes.data(), probe.bytes, probe.size);
        SetLastError(ERROR_SUCCESS);
        if (!reader.read || !reader.read(reader.context, d.address, d.observedBytes.data(), probe.size)) {
            d.reason = "CodeReadFailed";
            d.api = "ReadProcessMemory";
            d.error = GetLastError();
            Emit(sink, context, d);
            return false;
        }
        if (std::memcmp(probe.bytes, d.observedBytes.data(), probe.size)) {
            d.reason = "CodeMismatch";
            Emit(sink, context, d);
            return false;
        }
    }
    return true;
}
inline bool VerifyVtable(const registration3889::Reader &reader, std::uintptr_t base, Sink sink,
                         void *context) noexcept {
    for (const auto &pair :
         std::array<std::array<std::uintptr_t, 2>, 2>{{{scripthookv_ce::game::legacy3889::WrapperSlot, WrapperRva},
                                                       {scripthookv_ce::game::legacy3889::TickSlot, TickRva}}}) {
        Diagnostic d{};
        d.branch = pair[0] == scripthookv_ce::game::legacy3889::WrapperSlot ? "Vtable.Wrapper" : "Vtable.Tick";
        d.base = base;
        d.vtable = base + VtableRva;
        d.slot = base + SlotRva;
        d.address = d.vtable + pair[0];
        d.expected = base + pair[1];
        SetLastError(ERROR_SUCCESS);
        if (!reader.read || !reader.read(reader.context, d.address, &d.observed, sizeof d.observed)) {
            d.reason = "VtableReadFailed";
            d.api = "ReadProcessMemory";
            d.error = GetLastError();
            Emit(sink, context, d);
            return false;
        }
        d.reason = d.observed == d.expected ? "Verified" : "VtableConflict";
        Emit(sink, context, d);
        if (d.observed != d.expected)
            return false;
    }
    return true;
}
// Injectable Win32 primitives exercise failures offline. Production always uses
// these defaults; no exported test switch or alternate installation policy.
inline PVOID ComparePointer(PVOID volatile *slot, PVOID replacement, PVOID expected) noexcept {
    return InterlockedCompareExchangePointer(slot, replacement, expected);
}
struct SlotApi {
    SIZE_T(WINAPI *query)(LPCVOID, PMEMORY_BASIC_INFORMATION, SIZE_T) = VirtualQuery;
    BOOL(WINAPI *protect)(LPVOID, SIZE_T, DWORD, PDWORD) = VirtualProtect;
    PVOID (*compare)(PVOID volatile *, PVOID, PVOID) = ComparePointer;
    BOOL(WINAPI *read)(HANDLE, LPCVOID, LPVOID, SIZE_T, SIZE_T *) = ReadProcessMemory;
};
inline bool SwapTick(void **slot, void *expected, void *replacement, Sink sink, void *context, std::uintptr_t base = 0,
                     SlotApi api = {}, DWORD imageOriginalProtection = 0,
                     std::uintptr_t vtableRva = VtableRva) noexcept {
    Diagnostic d{};
    d.base = base;
    d.address = d.slot = reinterpret_cast<std::uintptr_t>(slot);
    d.vtable = base && vtableRva <= UINTPTR_MAX - base ? base + vtableRva : 0;
    d.expected = reinterpret_cast<std::uintptr_t>(expected);
    d.replacement = reinterpret_cast<std::uintptr_t>(replacement);
    auto reject = [&](const char *reason, const char *branch, const char *function = "none", DWORD error = 0) {
        d.reason = reason;
        d.branch = branch;
        d.api = function;
        d.error = error;
        if (sink)
            sink(context, d);
        return false;
    };
    if (!slot || d.address % 8)
        return reject("InvalidSlot", "Swap.Alignment");
    SetLastError(ERROR_SUCCESS);
    if (!api.query(slot, &d.memory, sizeof d.memory))
        return reject("QueryFailed", "Swap.Query", "VirtualQuery", GetLastError());
    if (d.memory.State != MEM_COMMIT)
        return reject("Uncommitted", "Swap.State");
    if (d.memory.Protect & (PAGE_GUARD | PAGE_NOACCESS))
        return reject("Inaccessible", "Swap.Access");
    const auto region = reinterpret_cast<std::uintptr_t>(d.memory.BaseAddress);
    if (d.address < region || d.address - region > d.memory.RegionSize ||
        sizeof(void *) > d.memory.RegionSize - (d.address - region))
        return reject("InvalidRange", "Swap.Range");
    const auto protection = d.memory.Protect & 0xff;
    const bool writable = protection == PAGE_READWRITE || protection == PAGE_WRITECOPY;
    // Live 3889 .rdata is MEM_IMAGE/PAGE_EXECUTE_WRITECOPY. Preserve execute
    // permission during the brief page-wide transition; only the aligned slot
    // is written. Other executable protection/type combinations remain rejected.
    const bool executableImageCopy = protection == PAGE_EXECUTE_WRITECOPY && d.memory.Type == MEM_IMAGE;
    // After COW, VirtualQuery reports 0x40 even when VirtualProtect restored the
    // exact 0x80 request. Permit this normalized state only for a previously
    // captured image-copy slot; never authorize arbitrary executable RW pages.
    const bool normalizedImageCopy = protection == PAGE_EXECUTE_READWRITE && d.memory.Type == MEM_IMAGE &&
                                     imageOriginalProtection == PAGE_EXECUTE_WRITECOPY;
    const bool imageCopy = executableImageCopy || normalizedImageCopy;
    if (!writable && protection != PAGE_READONLY && !imageCopy)
        return reject("UnsupportedProtection", "Swap.Protection");
    std::array<std::uintptr_t, 6> neighbors{};
    const bool checkNeighbors = d.vtable && d.vtable <= UINTPTR_MAX - 0x18 && d.slot == d.vtable + 0x18;
    if (checkNeighbors) {
        SIZE_T done{};
        SetLastError(ERROR_SUCCESS);
        const auto read = api.read(GetCurrentProcess(), reinterpret_cast<void *>(d.vtable), neighbors.data(),
                                   sizeof neighbors, &done);
        const auto error = read ? (done == sizeof neighbors ? ERROR_SUCCESS : ERROR_PARTIAL_COPY) : GetLastError();
        d.transferred = done;
        if (!read || done != sizeof neighbors)
            return reject("NeighborReadFailed", "Swap.NeighborsBefore", "ReadProcessMemory", error);
    }
    DWORD previous{}, ignored{};
    if (!writable) {
        SetLastError(ERROR_SUCCESS);
        const DWORD transition = imageCopy ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE;
        if (!api.protect(slot, sizeof(void *), transition, &previous))
            return reject("ProtectFailed", "Swap.MakeWritable", "VirtualProtect", GetLastError());
        d.protectPrevious = previous;
        if (imageCopy && imageOriginalProtection == PAGE_EXECUTE_WRITECOPY)
            previous = imageOriginalProtection;
        d.restoreRequested = previous;
    }
    // Retain the original post-protection writable check before any atomic write.
    MEMORY_BASIC_INFORMATION current{};
    SetLastError(ERROR_SUCCESS);
    const bool queried = api.query(slot, &current, sizeof current) != 0;
    const auto queryError = queried ? ERROR_SUCCESS : GetLastError();
    d.writableProtection = current.Protect;
    const auto currentProtection = current.Protect & 0xff;
    if (!queried || current.State != MEM_COMMIT || (current.Protect & (PAGE_GUARD | PAGE_NOACCESS)) ||
        (currentProtection != PAGE_READWRITE && currentProtection != PAGE_WRITECOPY &&
         !(imageCopy && current.Type == MEM_IMAGE &&
           (currentProtection == PAGE_EXECUTE_READWRITE || currentProtection == PAGE_EXECUTE_WRITECOPY)))) {
        if (!writable) {
            SetLastError(ERROR_SUCCESS);
            if (!api.protect(slot, sizeof(void *), previous, &ignored))
                d.restoreError = GetLastError();
        }
        return reject("WritableCheckFailed", "Swap.WritableCheck", "VirtualQuery", queryError);
    }
    d.atomicAttempted = true;
    d.observed = reinterpret_cast<std::uintptr_t>(api.compare(slot, replacement, expected));
    d.atomicMatched = d.observed == d.expected;
    auto rollback = [&] {
        if (d.atomicMatched) {
            d.rollbackAttempted = true;
            d.rollbackObserved = reinterpret_cast<std::uintptr_t>(api.compare(slot, expected, replacement));
            d.rollbackMatched = d.rollbackObserved == d.replacement;
        }
    };
    if (checkNeighbors) {
        std::array<std::uintptr_t, 6> after{};
        SIZE_T done{};
        SetLastError(ERROR_SUCCESS);
        const auto read =
            api.read(GetCurrentProcess(), reinterpret_cast<void *>(d.vtable), after.data(), sizeof after, &done);
        const auto error = read ? (done == sizeof after ? ERROR_SUCCESS : ERROR_PARTIAL_COPY) : GetLastError();
        d.transferred = done;
        d.neighborsChecked = true;
        d.neighborsUnchanged = read && done == sizeof after;
        if (d.neighborsUnchanged)
            for (unsigned i = 0; i < neighbors.size(); ++i) {
                if (i != 3 && neighbors[i] != after[i]) {
                    d.neighborsUnchanged = false;
                    d.neighborIndex = i;
                    d.neighborExpected = neighbors[i];
                    d.neighborObserved = after[i];
                    break;
                }
            }
        if (!d.neighborsUnchanged) {
            rollback();
            if (!writable) {
                SetLastError(ERROR_SUCCESS);
                if (!api.protect(slot, sizeof(void *), previous, &ignored))
                    d.restoreError = GetLastError();
            }
            return reject(read && done == sizeof after ? "NeighborChanged" : "NeighborReadFailed",
                          "Swap.NeighborsAfter", "ReadProcessMemory", error);
        }
    }
    if (!writable) {
        SetLastError(ERROR_SUCCESS);
        if (!api.protect(slot, sizeof(void *), previous, &ignored)) {
            d.restoreError = GetLastError();
            rollback();
            return reject("RestoreProtectionFailed", "Swap.RestoreProtection", "VirtualProtect", d.restoreError);
        }
    }
    if (!d.atomicMatched)
        return reject("CompareMismatch", "Swap.CompareExchange", "InterlockedCompareExchangePointer");
    d.reason = "Installed";
    d.branch = "Swap.Complete";
    if (sink)
        sink(context, d);
    return true;
}
} // namespace scripthookv_ce::runtime::bootstrap3889
