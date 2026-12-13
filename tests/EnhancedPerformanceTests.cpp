#define main ExistingPoolRegressionMain
#include "EnhancedPoolTests.cpp"
#undef main
#include "fixtures/EnhancedPoolBaseline.h"
#include "Engine/BoundedMemoryQuery.h"
#include <bcrypt.h>
#include <fstream>
#include <chrono>
#include <memory>
using Query = scripthookv_ce::game::BoundedMemoryQuery;
namespace before = scripthookv_ce::runtime::enhanced_pools_baseline;
struct Operations {
    std::uint64_t reads{}, roots{}, headers{}, heaps{}, current{}, code{}, digests{}, bitmapReads{}, pointerReads{};
    Query::Counts pages{};
};
template<class Interface, bool Bounded> struct WindowsFixture final : Interface {
    Access model;
    unsigned char *image{}, *heap{};
    Operations counts{};
    std::array<std::array<unsigned char, 32>, 8> expected{};
    WindowsFixture(const char *capture) {
        image = static_cast<unsigned char *>(VirtualAlloc(nullptr, 80u * 1024 * 1024, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        heap = static_cast<unsigned char *>(VirtualAlloc(nullptr, 128u * 1024 * 1024, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Check(image && heap, "Allocate Windows pool fixture");
        std::memset(heap, 0, 128u * 1024 * 1024);
        auto ped = model.Get<p::Header>(Access::Ped);
        ped.capacity = 256; ped.flags = Access::Guid + 0x18000;
        model.Put(Access::Ped, ped); model.Zero(ped.flags, 256);
        for (unsigned i = 1; i < 256; ++i) model.Put(ped.flags + i, std::uint8_t{0x81});
        model.Put(Access::Vehicle + 0x10, std::uint64_t{512});
        model.Zero(Access::VehicleStorage, 512 * 8); model.Zero(Access::VehicleFlags, 64);
        model.Put(Access::VehicleStorage + 511 * 8, Access::VehicleEntity);
        model.Put(Access::VehicleFlags + 15 * 4, std::uint32_t{0x80000000u});
        for (const auto &[at, byte] : model.memory) *Translate(at) = byte;
        std::ifstream file;
        if (capture) { file.open(capture, std::ios::binary); Check(bool(file), "Open saved exact-build capture"); }
        for (unsigned i = 0; i < p::Code.size(); ++i) {
            const auto &probe = p::Code[i];
            auto *target = image + probe.rva;
            if (capture) { file.seekg(static_cast<std::streamoff>(probe.rva)); file.read(reinterpret_cast<char *>(target), static_cast<std::streamsize>(probe.size)); Check(bool(file), "Read captured code probe"); }
            else std::memset(target, 0x90, probe.size);
            Check(BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, target, static_cast<ULONG>(probe.size), expected[i].data(), 32) >= 0,
                  "Fixture code digest");
        }
    }
    ~WindowsFixture() { if (heap) VirtualFree(heap, 0, MEM_RELEASE); if (image) VirtualFree(image, 0, MEM_RELEASE); }
    unsigned char *Translate(std::uintptr_t at) noexcept {
        if (at >= Access::Base && at - Access::Base < 80u * 1024 * 1024) return image + (at - Access::Base);
        if (at >= Access::Guid && at - Access::Guid < 128u * 1024 * 1024) return heap + (at - Access::Guid);
        return nullptr;
    }
    bool Current() noexcept override { ++counts.current; return true; }
    bool Range(std::uintptr_t at, std::size_t size) noexcept {
        auto *actual = Translate(at); if (!actual || !size) return false;
        const auto begin = reinterpret_cast<std::uintptr_t>(actual);
        const auto accept = [](const Query::Page &page) { const auto protection = page.protection & 255;
            return page.type == MEM_PRIVATE && !(page.protection & (PAGE_GUARD | PAGE_NOACCESS)) &&
                (protection == PAGE_READWRITE || protection == PAGE_READONLY || protection == PAGE_WRITECOPY); };
        if constexpr (Bounded) return Query::Range(begin, size, accept, &counts.pages);
        else {
            for (auto cursor = begin; cursor < begin + size;) {
                MEMORY_BASIC_INFORMATION page{}; ++counts.pages.fallbacks;
                if (!VirtualQuery(reinterpret_cast<void *>(cursor), &page, sizeof page) || page.State != MEM_COMMIT) return false;
                const auto next = reinterpret_cast<std::uintptr_t>(page.BaseAddress) + page.RegionSize;
                if (!accept({reinterpret_cast<std::uintptr_t>(page.AllocationBase), next, page.Type, page.Protect}) || next <= cursor) return false;
                cursor = (std::min)(begin + size, next);
            }
            return true;
        }
    }
    bool Code() noexcept override {
        ++counts.code;
        if constexpr (Bounded) {
            std::array<Query::Span, p::Code.size()> spans{};
            for (unsigned i = 0; i < spans.size(); ++i) spans[i] = {reinterpret_cast<std::uintptr_t>(image + p::Code[i].rva), p::Code[i].size};
            if (!Query::Spans(spans, reinterpret_cast<std::uintptr_t>(image), MEM_PRIVATE,
                [](const auto &page) { return page.protection == PAGE_READWRITE; }, &counts.pages)) return false;
        }
        for (unsigned i = 0; i < p::Code.size(); ++i) {
            const auto &probe = p::Code[i];
            std::array<unsigned char, 512> data{}; std::array<unsigned char, 32> hash{};
            ++counts.digests;
            if ((!Bounded && !Range(Access::Base + probe.rva, probe.size)) || !Read(Access::Base + probe.rva, data.data(), probe.size) ||
                BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, data.data(), static_cast<ULONG>(probe.size), hash.data(), 32) < 0 || hash != expected[i]) return false;
        }
        return true;
    }
    bool Read(std::uintptr_t at, void *out, std::size_t size) noexcept override {
        ++counts.reads;
        if (at == Access::Base + p::Guid || at == Access::Base + p::Peds) ++counts.roots;
        if (at == Access::Guid || at == Access::Ped) ++counts.headers;
        if (at >= Access::VehicleFlags && at < Access::VehicleFlags + 64) ++counts.bitmapReads;
        if (at >= Access::VehicleStorage && at < Access::VehicleStorage + 4096) ++counts.pointerReads;
        SIZE_T done{}; auto *source = Translate(at);
        return source && ReadProcessMemory(GetCurrentProcess(), source, out, size, &done) && done == size;
    }
    bool Heap(std::uintptr_t at, std::size_t size) noexcept override { ++counts.heaps; return Range(at, size); }
    bool ImageCode(std::uintptr_t at, std::size_t size) noexcept override { return Range(at, size); }
    bool Writable(int *, std::size_t) noexcept override { return false; }
    bool Write(int *, int) noexcept override { return false; }
    bool Create(std::uintptr_t, int &) noexcept override { return false; }
    void Fault() noexcept override {}
};
template<class Backend, class Fixture> void Measure(const char *label, Fixture &fixture, int handle, bool cold, bool benchmark) {
    Backend warm(fixture, Access::Base);
    const auto wanted = handle == 9 ? Access::PedStorage : Access::VehicleEntity;
    std::vector<double> times;
    for (unsigned i = 0; i < (benchmark ? 103u : 2u); ++i) {
        fixture.counts = {};
        const auto start = std::chrono::steady_clock::now();
        std::uintptr_t address{};
        if (cold) { Backend fresh(fixture, Access::Base); address = fresh.Address(handle); }
        else address = warm.Address(handle);
        Check(address == wanted, "Before/after fixture Address mismatch");
        const auto us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
        if (i >= (benchmark ? 2u : 0u)) times.push_back(us);
    }
    std::sort(times.begin(), times.end()); const auto &c = fixture.counts;
    std::cout << "{\"case\":\"" << label << "\",\"samples\":" << times.size()
              << ",\"median_us\":" << times[times.size()/2] << ",\"p95_us\":" << times[(times.size()-1)*95/100]
              << ",\"p99_us\":" << times[(times.size()-1)*99/100] << ",\"rpm\":" << c.reads
              << ",\"root_reads\":" << c.roots << ",\"header_reads\":" << c.headers << ",\"heap_checks\":" << c.heaps
              << ",\"current\":" << c.current << ",\"digests\":" << c.digests << ",\"bitmap_reads\":" << c.bitmapReads
              << ",\"pointer_reads\":" << c.pointerReads << ",\"virtual_query\":" << c.pages.fallbacks
              << ",\"allocation_queries\":" << c.pages.allocations << ",\"working_set_queries\":" << c.pages.workingSets
              << ",\"pages_examined\":" << c.pages.pages << "}\n";
}
int main(int argc, char **argv) {
    try {
        const bool benchmark = argc > 1; const char *capture = argc > 2 ? argv[2] : nullptr;
        WindowsFixture<before::Access, false> old(capture);
        WindowsFixture<pools::Access, true> fresh(capture);
        Measure<before::Backend>("before_ped", old, 9, false, benchmark);
        Measure<pools::Backend>("after_ped", fresh, 9, false, benchmark);
        Measure<before::Backend>("before_vehicle_cold", old, 268, true, benchmark);
        Measure<pools::Backend>("after_vehicle_cold", fresh, 268, true, benchmark);
        Measure<before::Backend>("before_vehicle_warm", old, 268, false, benchmark);
        Measure<pools::Backend>("after_vehicle_warm", fresh, 268, false, benchmark);
        Check(fresh.counts.bitmapReads <= 2 && fresh.counts.pointerReads <= 2 && !fresh.counts.pages.fallbacks,
              "Warm vehicle hint repeated full scan or full-region queries");
        return 0;
    } catch (const std::exception &e) { std::cerr << e.what() << '\n'; return 1; }
}
