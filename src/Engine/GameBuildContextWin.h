#pragma once
#include "GameBuildResolver.h"
#include "../Diagnostics/Logger.h"
#include "../Runtime/ScriptThreadContext3889.h"
#include <memory>
#include <mutex>
#include <atomic>
#include <initializer_list>
#include <utility>
namespace scripthookv_ce::game {
// Published once, never mutated/replaced/freed while GTA callbacks may execute.
inline std::atomic<const GameBuildContext *> publishedContext{};
inline bool LocalRead(void *, std::uintptr_t address, void *out, std::size_t size) {
    SIZE_T done{};
    return address && address <= UINTPTR_MAX - size &&
           ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void *>(address), out, size, &done) && done == size;
}
enum class PageRole {
    Code,
    Vtable,
    ProfileData
};
inline bool Protection(DWORD protection, PageRole role) noexcept {
    if (protection & (PAGE_GUARD | PAGE_NOACCESS))
        return false;
    const auto p = protection & 255;
    const bool code =
        p == PAGE_EXECUTE || p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
    if (role == PageRole::Code)
        return code;
    return p == PAGE_READONLY || p == PAGE_READWRITE || p == PAGE_WRITECOPY ||
           (role == PageRole::Vtable &&
            (p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY)) ||
           (role == PageRole::ProfileData && p == legacy3889::LiveDataProtection);
}
inline bool ImagePage(const MEMORY_BASIC_INFORMATION &info, std::uintptr_t base, std::uintptr_t address,
                      PageRole role) noexcept {
    const auto region = reinterpret_cast<std::uintptr_t>(info.BaseAddress);
    return base && address >= base && address - base < legacy3889::ImageSize &&
           reinterpret_cast<std::uintptr_t>(info.AllocationBase) == base && address >= region &&
           address - region < info.RegionSize && info.State == MEM_COMMIT && info.Type == MEM_IMAGE &&
           Protection(info.Protect, role);
}
inline bool Memory(std::uintptr_t base, std::uintptr_t address, PageRole role,
                   MEMORY_BASIC_INFORMATION *observed = nullptr) {
    MEMORY_BASIC_INFORMATION info{};
    const auto queried = VirtualQuery(reinterpret_cast<void *>(address), &info, sizeof info);
    if (observed)
        *observed = info;
    return queried && ImagePage(info, base, address, role);
}
inline bool Snapshot(std::uintptr_t base, Image &image) {
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    if (!LocalRead(nullptr, base, &dos, sizeof dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 ||
        dos.e_lfanew > 4096 || !LocalRead(nullptr, base + dos.e_lfanew, &nt, sizeof nt) ||
        nt.Signature != IMAGE_NT_SIGNATURE || nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 ||
        nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt.FileHeader.SizeOfOptionalHeader != sizeof(IMAGE_OPTIONAL_HEADER64) || !nt.FileHeader.NumberOfSections ||
        nt.FileHeader.NumberOfSections > 96 || nt.OptionalHeader.SizeOfImage != legacy3889::ImageSize ||
        nt.OptionalHeader.SizeOfHeaders < sizeof nt || nt.OptionalHeader.SizeOfHeaders > nt.OptionalHeader.SizeOfImage)
        return false;
    image.base = base;
    image.bytes.resize(nt.OptionalHeader.SizeOfImage);
    if (!LocalRead(nullptr, base, image.bytes.data(), nt.OptionalHeader.SizeOfHeaders))
        return false;
    std::vector<IMAGE_SECTION_HEADER> sections(nt.FileHeader.NumberOfSections);
    if (!LocalRead(nullptr, base + dos.e_lfanew + 24 + nt.FileHeader.SizeOfOptionalHeader, sections.data(),
                   sections.size() * sizeof sections[0]))
        return false;
    for (const auto &section : sections) {
        const auto size = section.Misc.VirtualSize;
        if (!size || section.VirtualAddress > image.bytes.size() || size > image.bytes.size() - section.VirtualAddress)
            return false;
        for (const auto &previous : image.sections)
            if (section.VirtualAddress < previous.rva + previous.size && previous.rva < section.VirtualAddress + size)
                return false;
        image.sections.push_back({section.VirtualAddress, size, section.Characteristics});
        // Snapshot readable regions only. Unreadable regions remain zero and
        // cannot satisfy a reference signature or required page validation.
        std::uintptr_t cursor = base + section.VirtualAddress, end = cursor + size;
        while (cursor < end) {
            MEMORY_BASIC_INFORMATION info{};
            if (!VirtualQuery(reinterpret_cast<void *>(cursor), &info, sizeof info))
                return false;
            auto regionEnd = reinterpret_cast<std::uintptr_t>(info.BaseAddress) + info.RegionSize;
            if (regionEnd <= cursor)
                return false;
            const auto next = (std::min)(end, regionEnd);
            if (info.State == MEM_COMMIT && !(info.Protect & (PAGE_NOACCESS | PAGE_GUARD)) &&
                !LocalRead(nullptr, cursor, image.bytes.data() + cursor - base, next - cursor))
                return false;
            cursor = next;
        }
    }
    return true;
}
inline const GameBuildContext *GetGameBuildContext() noexcept {
    return publishedContext.load(std::memory_order_acquire);
}
inline const GameBuildContext *InitializeGameBuildContext(const scripthookv_ce::BuildInfo &build,
                                                          std::uintptr_t base) noexcept {
    static std::mutex mutex;
    static bool attempted{};
    static std::unique_ptr<const GameBuildContext> owned;
    std::lock_guard lock(mutex);
    if (const auto *context = GetGameBuildContext())
        return context->base == base && runtime::story3889::ExactBuild(build) ? context : nullptr;
    if (attempted)
        return nullptr;
    attempted = true;
    auto log = [](const std::string &value) {
        scripthookv_ce::log::Write(scripthookv_ce::log::Level::Info, "AddressResolver." + value);
    };
    try {
        if (!runtime::story3889::ExactBuild(build)) {
            log("Build.Rejected unsupported fingerprint");
            return nullptr;
        }
        Image image;
        if (!Snapshot(base, image)) {
            log("PE.Rejected snapshot/header/range failure");
            return nullptr;
        }
        auto report = Resolve(image, build);
        for (const auto &line : report.diagnostics)
            log(line);
        if (!report.context)
            return nullptr;
        const auto &c = *report.context;
        auto page = [&](const char *name, std::uintptr_t address, PageRole role) {
            MEMORY_BASIC_INFORMATION info{};
            const bool valid = Memory(base, address, role, &info);
            std::ostringstream line;
            line << "Page." << (valid ? "Verified" : "Rejected") << " target=" << name << " rva=0x" << std::hex
                 << (address - base) << " protection=0x" << info.Protect << " state=0x" << info.State << " type=0x"
                 << info.Type << " allocationBase=0x" << reinterpret_cast<std::uintptr_t>(info.AllocationBase);
            log(line.str());
            return valid;
        };
        if (report.context->frameCounter &&
            !page("frameCounter", report.context->frameCounter, PageRole::ProfileData)) {
            report.context->frameCounter = 0;
            log("FrameCounter.Unavailable page validation rejected optional observation");
        }
        for (auto address :
             {c.tick, c.wrapper, c.programLookup, c.dispatchReturn, c.nativeReturn, c.timerEntry, c.timerBody})
            if (!page("code", address, PageRole::Code))
                return nullptr;
        // The proven 3889 image-backed vtable has 0x80 protection despite its
        // non-executable PE section; accept the observed mapping explicitly.
        if (!page("vtable", c.vtable, PageRole::Vtable) || !page("tickSlot", c.tickSlot, PageRole::Vtable))
            return nullptr;
        for (const auto &target :
             std::initializer_list<std::pair<const char *, std::uintptr_t>>{{"registrationTable", c.registrationTable},
                                                                            {"scriptPool", c.scriptPool},
                                                                            {"tlsIndex", c.tlsIndex},
                                                                            {"programTable", c.programTable},
                                                                            {"activeScript", c.activeScript},
                                                                            {"globals", c.globals},
                                                                            {"timerValue", c.timerValue}})
            if (!page(target.first, target.second, PageRole::ProfileData))
                return nullptr;
        const runtime::registration3889::Reader reader{LocalRead, nullptr};
        const auto wait = runtime::registration3889::Find(reader, base, runtime::program3889::WaitHash);
        const auto timer = runtime::registration3889::Find(reader, base, 0x1dd05e817c89c737ull);
        std::uint32_t tls{};
        if (wait.malformed || !wait.handler || !page("waitHandler", wait.handler, PageRole::Code) || timer.malformed ||
            timer.handler != c.timerEntry || !LocalRead(nullptr, c.tlsIndex, &tls, 4) || tls >= 1088 ||
            !runtime::story3889::Inspect(reader, base).Allowed()) {
            log("Runtime.Rejected native/TLS-index/Story/pool invariants");
            return nullptr;
        }
        if (!runtime::thread3889::ConfigureResolvedTls(c)) {
            log("TLS.Rejected resolved static index/layout");
            return nullptr;
        }
        owned = std::make_unique<const GameBuildContext>(c);
        publishedContext.store(owned.get(), std::memory_order_release);
        log("Published immutable Legacy3889 context; native invocation permission unchanged");
        return owned.get();
    } catch (...) {
        try {
            log("Rejected exception; no context published");
        } catch (...) {
        }
        return nullptr;
    }
}
} // namespace scripthookv_ce::game
