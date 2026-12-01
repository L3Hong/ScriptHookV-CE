#pragma once
#include "GameBuildProfile3889.h"
#include "GameBuildContext.h"
#include "../Runtime/StoryGate3889.h"
#include "../Runtime/BootstrapDiagnostics3889.h"
#include <span>
#include <vector>
#include <string>
#include <sstream>
#include <charconv>
#include <optional>
namespace scripthookv_ce::game {
struct Section {
    std::uint32_t rva{}, size{}, flags{};
};
struct Image {
    std::uintptr_t base{};
    std::vector<unsigned char> bytes;
    std::vector<Section> sections;
    bool Read(std::uintptr_t rva, void *out, std::size_t count) const noexcept {
        if (!out || rva > bytes.size() || count > bytes.size() - rva)
            return false;
        std::memcpy(out, bytes.data() + rva, count);
        return true;
    }
    bool In(std::uintptr_t rva, std::size_t count, std::uint32_t required, std::uint32_t forbidden = 0) const noexcept {
        for (const auto &s : sections)
            if (rva >= s.rva && rva - s.rva <= s.size && count <= s.size - (rva - s.rva))
                return (s.flags & required) == required && !(s.flags & forbidden);
        return false;
    }
    static bool Reader(void *p, std::uintptr_t address, void *out, std::size_t n) {
        const auto &image = *static_cast<Image *>(p);
        return address >= image.base && image.Read(address - image.base, out, n);
    }
};
using Pattern = std::vector<int>;
inline std::optional<Pattern> Parse(std::string_view text) {
    Pattern result;
    std::istringstream stream{std::string(text)};
    std::string token;
    while (stream >> token) {
        if (token == "?" || token == "??") {
            result.push_back(-1);
            continue;
        }
        unsigned value{};
        auto parsed = std::from_chars(token.data(), token.data() + token.size(), value, 16);
        if (token.size() != 2 || parsed.ec != std::errc{} || parsed.ptr != token.data() + 2 || value > 255)
            return {};
        result.push_back(value);
    }
    if (result.empty())
        return {};
    return result;
}
inline std::vector<std::uintptr_t> Scan(const Image &image, const Pattern &pattern, std::uint32_t required,
                                        std::uint32_t forbidden = 0) {
    std::vector<std::uintptr_t> result;
    if (pattern.empty())
        return result;
    for (const auto &s : image.sections) {
        if ((s.flags & required) != required || (s.flags & forbidden) || s.rva > image.bytes.size() ||
            s.size > image.bytes.size() - s.rva || pattern.size() > s.size)
            continue;
        for (std::size_t i = 0; i <= s.size - pattern.size(); ++i) {
            bool match = true;
            for (std::size_t j = 0; j < pattern.size(); ++j)
                if (pattern[j] >= 0 && image.bytes[s.rva + i + j] != pattern[j]) {
                    match = false;
                    break;
                }
            if (match) {
                result.push_back(s.rva + i);
                if (result.size() > 4096)
                    return result;
            }
        }
    }
    return result;
}
// A bounded semantic decoder for the exact supported encodings. Never guesses
// instruction lengths and never searches inside an instruction for displacement.
inline std::optional<std::uintptr_t> Relative(const Image &image, std::uintptr_t rva,
                                              std::span<const unsigned char> opcode, unsigned length) {
    if (length != opcode.size() + 4 || !image.In(rva, length, IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ))
        return {};
    unsigned char bytes[16]{};
    if (length > sizeof bytes || !image.Read(rva, bytes, length) || std::memcmp(bytes, opcode.data(), opcode.size()))
        return {};
    std::int32_t displacement{};
    std::memcpy(&displacement, bytes + opcode.size(), 4);
    const auto target = static_cast<std::int64_t>(rva) + length + displacement;
    if (target < 0 || static_cast<std::uint64_t>(target) >= image.bytes.size())
        return {};
    return static_cast<std::uintptr_t>(target);
}
struct Report {
    std::optional<GameBuildContext> context;
    std::vector<std::string> diagnostics;
};
inline Report Resolve(const Image &image, const scripthookv_ce::BuildInfo &build) {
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
    auto find = [&](const char *name, const char *signature, std::uintptr_t expected) -> std::optional<std::uintptr_t> {
        auto pattern = Parse(signature);
        if (!pattern) {
            note(std::string(name) + ".Rejected malformed signature");
            return {};
        }
        auto matches = Scan(image, *pattern, IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ);
        std::ostringstream line;
        line << name << " matches=" << matches.size() << " expectedRva=0x" << std::hex << expected;
        if (matches.size() > 4096) {
            line << " rejected=match_limit";
            note(line.str());
            return {};
        }
        // Known fingerprint + independently verified path select an anchor when
        // a short instruction is legitimately repeated. Unknown builds never get here.
        unsigned selected{};
        for (auto match : matches)
            if (match == expected)
                ++selected;
        if (selected != 1) {
            line << " rejected=reference_anchor_missing";
            note(line.str());
            return {};
        }
        line << (matches.size() == 1 ? " selected=unique" : " selected=verified_reference_path");
        note(line.str());
        return expected;
    };
    auto lookup = find("Program.Lookup", SignatureProgramLookup, ProgramLookup);
    auto lookupCall = find("Program.LookupCall", SignatureProgramLookupCall, ProgramLookupCall);
    auto native = find("Interpreter.Native", SignatureInterpreterNative, NativeSite);
    auto loading = find("Story.Loading", SignatureStoryLoading, LoadingProbe);
    auto progress = find("Story.Network", SignatureStoryNetwork, ProgressProbe);
    auto network = find("Story.Object", SignatureStoryObject, ActiveProbe);
    auto timer = find("Timer.Body", SignatureTimerBody, TimerBody);
    if (!lookup || !lookupCall || !native || !loading || !progress || !network || !timer)
        return report;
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
