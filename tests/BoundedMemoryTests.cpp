#include "Engine/BoundedMemoryQuery.h"
#include <iostream>
#include <vector>
#include <stdexcept>
#include <chrono>
#include <cstring>
using Query = scripthookv_ce::game::BoundedMemoryQuery;
void Check(bool value, const char *message) { if (!value) throw std::runtime_error(message); }
bool Old(std::uintptr_t at, Query::Page &out) {
    MEMORY_BASIC_INFORMATION p{};
    if (!VirtualQuery(reinterpret_cast<void *>(at), &p, sizeof p) || p.State != MEM_COMMIT) return false;
    out = {reinterpret_cast<std::uintptr_t>(p.AllocationBase),
           reinterpret_cast<std::uintptr_t>(p.BaseAddress) + p.RegionSize, p.Type, p.Protect};
    return true;
}
void Equivalent(std::uintptr_t at) {
    Query::Page a{}, b{};
    const auto old = Old(at, a), fresh = Query::One(at, b);
    Check(old == fresh, "Commit-state query differs");
    if (old) Check(a.allocation == b.allocation && a.type == b.type && a.protection == b.protection,
                   "Fresh allocation/type/protection differs from VirtualQuery");
}
template<class Function> void Benchmark(const char *name, Function function, unsigned calls = 30) {
    std::vector<double> values;
    for (unsigned n = 0; n < 103; ++n) {
        const auto begin = std::chrono::steady_clock::now();
        for (unsigned i = 0; i < calls; ++i) function();
        const auto us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - begin).count();
        if (n >= 2) values.push_back(us);
    }
    std::sort(values.begin(), values.end());
    std::cout << "{\"benchmark\":\"" << name << "\",\"samples\":" << values.size()
              << ",\"calls_per_sample\":" << calls << ",\"median_us\":" << values[50]
              << ",\"p95_us\":" << values[95] << ",\"p99_us\":" << values[99] << "}\n";
}
int main() {
    try {
        constexpr std::size_t bytes = 128u * 1024 * 1024;
        auto *memory = static_cast<unsigned char *>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Check(memory != nullptr, "Allocate resident large-region fixture");
        struct Release { void *p; ~Release() { VirtualFree(p, 0, MEM_RELEASE); } } release{memory};
        std::memset(memory, 1, bytes);
        const auto at = reinterpret_cast<std::uintptr_t>(memory);
        Equivalent(at); Equivalent(at + bytes - 1);
        Query::Counts counts{}; Query::Page info{};
        Check(Query::One(at, info, &counts), "Resident bounded query failed");
        Check(counts.allocations == 1 && counts.workingSets == 1 && counts.pages == 1 && !counts.fallbacks,
              "Resident query regressed to full-region VirtualQuery");
        for (DWORD protection : {PAGE_READONLY, PAGE_READWRITE, PAGE_NOACCESS, PAGE_READWRITE | PAGE_GUARD,
                                  PAGE_EXECUTE_READ, PAGE_EXECUTE_READWRITE, PAGE_EXECUTE}) {
            DWORD prior{};
            Check(VirtualProtect(memory + 4096, 4096, protection, &prior) != 0, "Protect fixture");
            Equivalent(at + 4096); // no dereference; guard remains unconsumed
            const std::array<Query::Span, 2> sites{{{at, 16}, {at + 4096, 16}}};
            const bool allowed = Query::Spans(sites, at, MEM_PRIVATE, [](const auto &p) {
                return !(p.protection & (PAGE_GUARD | PAGE_NOACCESS)) &&
                    ((p.protection & 255) == PAGE_READONLY || (p.protection & 255) == PAGE_READWRITE);
            });
            Check(allowed == (protection == PAGE_READONLY || protection == PAGE_READWRITE),
                  "Batched proof skipped changed protection or guard");
            MEMORY_BASIC_INFORMATION after{};
            Check(VirtualQuery(memory + 4096, &after, sizeof after) && after.Protect == protection,
                  "Query changed protection or consumed guard");
        }
        DWORD prior{}; Check(VirtualProtect(memory + 4096, 4096, PAGE_READWRITE, &prior) != 0, "Restore page");
        memory[4096] = 1;
        Check(VirtualFree(memory + 8192, 4096, MEM_DECOMMIT) != 0, "Decommit page");
        Equivalent(at + 8192);
        Check(!Query::Range(at, 16384, [](const auto &p) { return p.type == MEM_PRIVATE && p.protection == PAGE_READWRITE; }),
              "Range skipped decommitted interior page");
        Check(VirtualAlloc(memory + 8192, 4096, MEM_COMMIT, PAGE_READWRITE) != nullptr, "Recommit page");
        memory[8192] = 1;
        Check(!Query::Range(UINTPTR_MAX - 4, 8, [](const auto &) { return true; }), "Overflow span accepted");
        const auto mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 4096, nullptr);
        Check(mapping != nullptr, "Create mapped fixture");
        auto *view = MapViewOfFile(mapping, FILE_MAP_WRITE, 0, 0, 4096); Check(view != nullptr, "Map fixture");
        *static_cast<unsigned char *>(view) = 1;
        Equivalent(reinterpret_cast<std::uintptr_t>(view));
        Query::Page mapped{}; Check(Query::One(reinterpret_cast<std::uintptr_t>(view), mapped) && mapped.type == MEM_MAPPED,
                                    "Mapped data misclassified as private heap");
        UnmapViewOfFile(view); CloseHandle(mapping);
        Equivalent(reinterpret_cast<std::uintptr_t>(view));
        const auto image = reinterpret_cast<std::uintptr_t>(&main);
        Equivalent(image);
        const auto module = LoadLibraryExW(L"version.dll", nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
        Check(module != nullptr, "Load read-only image fixture");
        const auto imageBase = reinterpret_cast<std::uintptr_t>(module) & ~std::uintptr_t{3};
        Equivalent(imageBase); FreeLibrary(module); Equivalent(imageBase);
        Benchmark("large_private_old_30_queries", [&] { Query::Page p{}; Check(Old(at, p), "Old benchmark"); });
        Benchmark("large_private_bounded_30_queries", [&] { Query::Page p{}; Check(Query::One(at, p), "Bounded benchmark"); });
        Benchmark("image_page_old_30_queries", [&] { Query::Page p{}; Check(Old(image, p), "Old image"); });
        Benchmark("image_page_bounded_30_queries", [&] { Query::Page p{}; Check(Query::One(image, p), "Bounded image"); });
        std::cout << "PASS fresh protections, guard, decommit/recommit, mapping replacement/unload and bounded query counts\n";
        return 0;
    } catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; }
}
