#pragma once
#include "GameBuildResolver.h"
#include "BuildCatalog.h"
#include "../Runtime/StoryGate3889.h"
#include "GameBuildContextWin.h"
#include "WindowsImageSnapshot.h"
#include "../Diagnostics/Logger.h"
#include "../Runtime/ScriptThreadContext3889.h"
#include <memory>
#include <mutex>
#include <atomic>
#include <initializer_list>
#include <utility>
namespace scripthookv_ce::game {
// Published once, never mutated/replaced/freed while GTA callbacks may execute.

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
inline const GameBuildContext *InitializeLegacy3889Context(const scripthookv_ce::BuildInfo &build,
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
        if (!Snapshot(base, image, Legacy3889Profile.imageSize)) {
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
