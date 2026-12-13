#pragma once
#include "SignatureAudit.h"
#include "BuildResolution.h"
#include "../Runtime/StoryGate3889.h"
#include "../Runtime/BootstrapDiagnostics3889.h"
#include <span>
#include <vector>
#include <string>
#include <sstream>
#include <charconv>
#include <optional>
namespace scripthookv_ce::game {
inline Report ResolveLegacy3889(const Image &image, const scripthookv_ce::BuildInfo &build) {
    using namespace legacy3889;
    Report report;
    auto note = [&](const std::string &text) { report.diagnostics.push_back(text); };
    if (!runtime::story3889::ExactBuild(build)) {
        note("Build.Rejected unsupported fingerprint; no fallback");
        return report;
    }
    if (!image.base || image.base > UINTPTR_MAX - image.bytes.size() ||
        (image.bytes.size() != ImageSize && image.bytes.size() != DumpImageSize)) {
        note("PE.Rejected image range/size");
        return report;
    }
    const auto audit = AuditSignatures(image, Legacy3889Profile.signatures);
    for (const auto &diagnostic : audit.diagnostics)
        note(diagnostic);
    if (!audit.Passed())
        return report;
    using Id = SignatureId;
    const auto lookup = audit.Get(Id::ProgramLookup);
    const auto lookupCall = audit.Get(Id::ProgramLookupCall);
    const auto native = audit.Get(Id::InterpreterNative);
    const auto loading = audit.Get(Id::StoryLoading);
    const auto progress = audit.Get(Id::StoryNetwork);
    const auto network = audit.Get(Id::StoryObject);
    const auto timer = audit.Get(Id::TimerBody);
    const runtime::registration3889::Reader reader{Image::Reader, const_cast<Image *>(&image)};
    auto diagnostic = [](void *raw, const runtime::bootstrap3889::Diagnostic &d) noexcept {
        try {
            std::ostringstream line;
            line << d.branch << " reason=" << d.reason << " rva=0x" << std::hex << (d.address - d.base)
                 << " expected=0x" << d.expected << " observed=0x" << d.observed << " bytes=" << std::dec
                 << d.byteCount;
            static_cast<Report *>(raw)->diagnostics.push_back(line.str());
        } catch (...) {
        }
    };
    if (!runtime::story3889::Evidence(reader, image.base)) {
        note("Story.Reference.Rejected loading/network/session code probes");
        return report;
    }
    if (!runtime::bootstrap3889::VerifyCode(reader, image.base, diagnostic, &report) ||
        !runtime::bootstrap3889::VerifyVtable(reader, image.base, diagnostic, &report)) {
        note("Reference.Rejected code/vtable evidence");
        return report;
    }
    note("Reference.Passed Story/dispatch/lookup/wrapper/native instruction probes and vtable identity");
    constexpr unsigned char lea[]{0x48, 0x8d, 0x0d}, mov[]{0x8b, 0x05}, byteMov[]{0x0f, 0xb6, 0x15},
        objectMov[]{0x48, 0x8b, 0x0d}, jump[]{0xe9};
    auto lock = Relative(image, *lookup + 18, lea, 7), table = Relative(image, *lookupCall, lea, 7),
         state = Relative(image, *loading, mov, 6), inProgress = Relative(image, *progress + 3, byteMov, 7);
    constexpr unsigned char call[]{0xe8};
    auto calledLookup = Relative(image, *lookupCall + 7, call, 5);
    auto object = Relative(image, *network, objectMov, 7), value = Relative(image, *timer + 3, mov, 6),
         body = Relative(image, TimerEntry, jump, 5);
    if (!lock || *lock != ProgramLock || !calledLookup || *calledLookup != *lookup || !table ||
        *table != ProgramTable || !state || *state != GameState || !inProgress || *inProgress != NetworkProgress ||
        !object || *object != NetworkObject || !value || *value != TimerValue || !body || *body != *timer) {
        note("Decode.Rejected instruction semantics/RIP target");
        return report;
    }
    std::uintptr_t originalTick{}, originalWrapper{};
    if (!image.Read(DerivedVtable + TickSlot, &originalTick, 8) ||
        !image.Read(DerivedVtable + WrapperSlot, &originalWrapper, 8) || originalTick != image.base + Tick ||
        originalWrapper != image.base + Wrapper ||
        !image.In(DerivedVtable, 48, IMAGE_SCN_MEM_READ, IMAGE_SCN_MEM_WRITE | IMAGE_SCN_MEM_EXECUTE)) {
        note("Vtable.Rejected targets/section");
        return report;
    }
    for (auto rva : {Tick, Wrapper, Interpreter, ProgramLookup, NativeResolver, BatchResolver, TimerEntry, TimerBody,
                     DispatchCall})
        if (!image.In(rva, 8, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE)) {
            note("Code.Rejected target section");
            return report;
        }
    for (auto rva : {Pool, RegistrationTable, ProgramTable, TlsIndex, Globals, ActiveScript, GameState, NetworkProgress,
                     NetworkObject, TimerValue})
        if (!image.In(rva, 8, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE, IMAGE_SCN_MEM_EXECUTE)) {
            note("Data.Rejected target section");
            return report;
        }
    note("Decode.Passed exact LEA/MOV/MOVZX/JMP encodings and RIP targets; sections and vtable targets passed");
    report.context = GameBuildContext{image.base,
                                      originalTick,
                                      originalWrapper,
                                      image.base + DerivedVtable,
                                      image.base + DerivedVtable + TickSlot,
                                      image.base + *lookup,
                                      image.base + *table,
                                      image.base + DispatchReturn,
                                      image.base + *native + 7,
                                      image.base + TimerEntry,
                                      image.base + *timer,
                                      image.base + *value,
                                      image.base + RegistrationTable,
                                      image.base + Pool,
                                      image.base + TlsIndex,
                                      image.base + Globals,
                                      image.base + ActiveScript,
                                      TlsActive,
                                      TlsFlag,
                                      ProgramHash,
                                      ProgramNatives,
                                      ProgramNativeCount,
                                      Build,
                                      image.base + *state,
                                      image.base + *inProgress,
                                      image.base + *object,
                                      SessionState};
    // Optional GET_FRAME_COUNT entry jump and checked RIP-relative dword read.
    // Failure withholds frame identity only; it cannot grant native permission.
    const auto frameBody = Relative(image, FrameCountEntry, jump, 5);
    constexpr unsigned char frameMov[]{0x8b, 0x05};
    const auto frameValue = Relative(image, FrameCountBody + 3, frameMov, 6);
    std::array<unsigned char, sizeof Evidence_frameCount> frameProbe{};
    if (frameBody && *frameBody == FrameCountBody && frameValue && *frameValue == FrameCounter &&
        image.Read(FrameCountBody, frameProbe.data(), frameProbe.size()) &&
        !std::memcmp(frameProbe.data(), Evidence_frameCount, frameProbe.size()) &&
        image.In(FrameCounter, 4, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE, IMAGE_SCN_MEM_EXECUTE)) {
        report.context->frameCounter = image.base + *frameValue;
        note("FrameCounter.Available verified GET_FRAME_COUNT instruction/RIP evidence; not presentation time");
    } else
        note("FrameCounter.Unavailable optional evidence mismatch; no frame identity");
    // Optional window binding cannot relax the established bootstrap gate.
    std::array<unsigned char, sizeof Evidence_inputWindow> windowProbe{};
    constexpr unsigned char indirectCall[]{0xff, 0x15};
    const auto window = Relative(image, InputWindowProbe, objectMov, 7);
    const auto clientRect = Relative(image, InputWindowProbe + 11, indirectCall, 6);
    if (window && *window == InputWindowSlot && clientRect && *clientRect == InputClientRectImport &&
        image.Read(InputWindowProbe, windowProbe.data(), windowProbe.size()) &&
        !std::memcmp(windowProbe.data(), Evidence_inputWindow, windowProbe.size()) &&
        image.In(InputWindowSlot, sizeof(std::uintptr_t), IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE,
                 IMAGE_SCN_MEM_EXECUTE) &&
        image.In(InputClientRectImport, sizeof(std::uintptr_t), IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE)) {
        report.context->inputWindowSlot = image.base + *window;
        note("InputWindow.Available original HWND row102; exact GetClientRect instruction/RIP evidence verified");
    } else
        note("InputWindow.Unavailable optional evidence mismatch; keyboard binding denied");
    // A mismatch disables the entire new allowlist while preserving timer-only
    // compatibility; addresses are published only as one fully verified set.
    for (const auto &section : image.sections) {
        if ((section.flags & (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE)) !=
            (IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE))
            continue;
        if (report.context->codeRangeCount == report.context->codeRanges.size() || section.rva > image.bytes.size() ||
            section.size > image.bytes.size() - section.rva) {
            note("CodeRanges.Rejected section bounds/count");
            report.context.reset();
            return report;
        }
        report.context->codeRanges[report.context->codeRangeCount++] = {section.rva, section.size};
    }
    note("Compatibility.Allowed exact Legacy3889; runtime Story/TLS/native checks remain mandatory");
    return report;
}
} // namespace scripthookv_ce::game
