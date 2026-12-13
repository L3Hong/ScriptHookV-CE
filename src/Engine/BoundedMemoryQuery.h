#pragma once
#include <windows.h>
#include <psapi.h>
#include <array>
#include <algorithm>
#include <cstdint>

namespace scripthookv_ce::game {
// VirtualQuery describes the entire following run of identically protected
// pages. On GTA's large private allocations finding that run is expensive even
// for a one-byte request. Query allocation identity separately, then query ONLY
// the requested pages' CURRENT protection. No mapping/permission is cached.
// Nonresident/unsupported cases retain the original VirtualQuery policy.
class BoundedMemoryQuery {
  public:
    struct Page {
        std::uintptr_t allocation{}, end{};
        DWORD type{}, protection{};
    };
    struct Counts { std::uint64_t allocations{}, workingSets{}, fallbacks{}, pages{}; };
    using RegionQuery = BOOL(WINAPI *)(HANDLE, const VOID *, WIN32_MEMORY_INFORMATION_CLASS, PVOID, SIZE_T, PSIZE_T);
    static RegionQuery RegionFunction() noexcept {
        static const auto function = reinterpret_cast<RegionQuery>(
            GetProcAddress(GetModuleHandleW(L"kernelbase.dll"), "QueryVirtualMemoryInformation"));
        return function;
    }
    static std::size_t PageSize() noexcept {
        static const std::size_t size = [] { SYSTEM_INFO i{}; GetSystemInfo(&i); return std::size_t(i.dwPageSize); }();
        return size;
    }
    static bool One(std::uintptr_t at, Page &out, Counts *counts = nullptr) noexcept {
        return Range(at, 1, [&](const Page &p) noexcept { out = p; return true; }, counts);
    }
    struct Span { std::uintptr_t address{}; std::size_t size{}; };
    template<std::size_t N, class Accept>
    static bool Spans(const std::array<Span, N> &spans, std::uintptr_t owner, DWORD type,
                      Accept accept, Counts *counts = nullptr) noexcept {
        static_assert(N > 0);
        const auto fallback = [&]() noexcept {
            for (const auto &span : spans)
                if (!Range(span.address, span.size, [&](const Page &p) noexcept {
                    return p.allocation == owner && p.type == type && accept(p);
                }, counts)) return false;
            return true;
        };
        const auto query = RegionFunction();
        WIN32_MEMORY_REGION_INFORMATION region{};
        if (counts) ++counts->allocations;
        if (!query || !query(GetCurrentProcess(), reinterpret_cast<void *>(spans[0].address), MemoryRegionInfo,
                            &region, sizeof region, nullptr)) return fallback();
        const auto allocation = reinterpret_cast<std::uintptr_t>(region.AllocationBase);
        const DWORD actualType = region.Private ? MEM_PRIVATE : region.MappedImage ? MEM_IMAGE : MEM_MAPPED;
        if (allocation != owner || actualType != type || !region.RegionSize || region.RegionSize > UINTPTR_MAX - allocation)
            return false;
        const auto pageSize = PageSize();
        std::array<PSAPI_WORKING_SET_EX_INFORMATION, N * 2> pages{};
        std::size_t count{};
        for (const auto &span : spans) {
            if (!span.size || span.size > pageSize || span.address < owner || span.address > UINTPTR_MAX - span.size ||
                span.address + span.size > owner + region.RegionSize) return fallback();
            const auto first = span.address - span.address % pageSize;
            const auto last = (span.address + span.size - 1) - (span.address + span.size - 1) % pageSize;
            for (auto at = first;; at += pageSize) {
                bool found{};
                for (std::size_t i = 0; i < count; ++i) found |= pages[i].VirtualAddress == reinterpret_cast<void *>(at);
                if (!found) pages[count++].VirtualAddress = reinterpret_cast<void *>(at);
                if (at == last) break;
            }
        }
        if (counts) { ++counts->workingSets; counts->pages += count; }
        if (!QueryWorkingSetEx(GetCurrentProcess(), pages.data(), static_cast<DWORD>(count * sizeof pages[0]))) return fallback();
        for (std::size_t i = 0; i < count; ++i) {
            if (!pages[i].VirtualAttributes.Valid || pages[i].VirtualAttributes.Bad) return fallback();
            if (!accept(Page{owner, reinterpret_cast<std::uintptr_t>(pages[i].VirtualAddress) + pageSize, type,
                            static_cast<DWORD>(pages[i].VirtualAttributes.Win32Protection)})) return false;
        }
        return true;
    }
    template <class Accept>
    static bool Range(std::uintptr_t at, std::size_t size, Accept accept, Counts *counts = nullptr) noexcept {
        if (at < 0x10000 || !size || size > UINTPTR_MAX - at)
            return false;
        const auto end = at + size;
        // x64 Windows host pages are 4 KiB; get the actual system size once.
        const auto pageSize = PageSize();
        const auto regionQuery = RegionFunction();
        for (auto cursor = at; cursor < end;) {
            WIN32_MEMORY_REGION_INFORMATION region{};
            if (counts) ++counts->allocations;
            const bool classified = regionQuery && regionQuery(GetCurrentProcess(), reinterpret_cast<void *>(cursor),
                MemoryRegionInfo, &region, sizeof region, nullptr);
            const auto allocation = reinterpret_cast<std::uintptr_t>(region.AllocationBase);
            const bool span = classified && allocation <= cursor && region.RegionSize &&
                region.RegionSize <= UINTPTR_MAX - allocation && cursor < allocation + region.RegionSize;
            const DWORD type = region.Private ? MEM_PRIVATE : region.MappedImage ? MEM_IMAGE : MEM_MAPPED;
            if (span) {
                const auto limit = (std::min)(end, allocation + region.RegionSize);
                // Bounded scratch; no allocation and no touch/locking of pages.
                std::array<PSAPI_WORKING_SET_EX_INFORMATION, 64> pages{};
                const auto begin = cursor - cursor % pageSize;
                const auto count = (std::min)(pages.size(), std::size_t((limit - 1 - begin) / pageSize + 1));
                for (std::size_t i = 0; i < count; ++i)
                    pages[i].VirtualAddress = reinterpret_cast<void *>(begin + i * pageSize);
                if (counts) { ++counts->workingSets; counts->pages += count; }
                if (QueryWorkingSetEx(GetCurrentProcess(), pages.data(), static_cast<DWORD>(count * sizeof pages[0]))) {
                    bool resident = true;
                    for (std::size_t i = 0; i < count; ++i)
                        resident &= pages[i].VirtualAttributes.Valid && !pages[i].VirtualAttributes.Bad;
                    if (resident) {
                        for (std::size_t i = 0; i < count; ++i) {
                            const auto next = (std::min)(limit, begin + (i + 1) * pageSize);
                            if (!accept(Page{allocation, next, type, static_cast<DWORD>(pages[i].VirtualAttributes.Win32Protection)}))
                                return false;
                        }
                        cursor = (std::min)(limit, begin + count * pageSize);
                        continue;
                    }
                }
            }
            MEMORY_BASIC_INFORMATION info{};
            if (counts) ++counts->fallbacks;
            if (!VirtualQuery(reinterpret_cast<void *>(cursor), &info, sizeof info) || info.State != MEM_COMMIT)
                return false;
            const auto begin = reinterpret_cast<std::uintptr_t>(info.BaseAddress);
            if (begin > cursor || !info.RegionSize || info.RegionSize > UINTPTR_MAX - begin || begin + info.RegionSize <= cursor)
                return false;
            const auto next = (std::min)(end, begin + info.RegionSize);
            if (!accept(Page{reinterpret_cast<std::uintptr_t>(info.AllocationBase), next, info.Type, info.Protect}))
                return false;
            cursor = next;
        }
        return true;
    }
};
} // namespace scripthookv_ce::game
