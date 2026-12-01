#include "Engine/SignatureAudit.h"
#include "Engine/GameBuildResolver.h"
#include "Engine/PatternScanner.h"
#include "Engine/WindowsImageSnapshot.h"
#include "Engine/BuildCatalog.h"
#include "Runtime/BootstrapDiagnostics3889.h"
#include "Runtime/BuildBackend.h"
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
void Check(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

void Patterns() {
    using namespace scripthookv_ce::engine;
    for (const auto *invalid : {"", " ", "4", "FFF", "GG", "0x48", "48junk", "-1", "?F", "48 0G"})
        Check(!ParseBytePattern(invalid), "Malformed pattern accepted");
    const auto pattern = ParseBytePattern("48\t?\n?? aF");
    Check(pattern && *pattern == BytePattern({0x48, -1, -1, 0xaf}), "Hex/wildcard parsing failed");
    const auto legacy = ParsePattern("48 ?? AF");
    Check(legacy.bytes == std::vector<std::uint8_t>({0x48, 0, 0xaf}) && !legacy.mask[1], "Legacy adapter changed");
    bool threw{};
    try {
        (void)ParsePattern(nullptr);
    } catch (const std::invalid_argument &) {
        threw = true;
    }
    Check(threw, "Null legacy pattern did not fail predictably");

    const std::array<std::uint8_t, 4> bytes{0xaa, 0xaa, 0xaa, 0xbb};
    std::vector<std::size_t> matches;
    VisitPatternMatches(bytes, *ParseBytePattern("AA AA"), [&](std::size_t offset) {
        matches.push_back(offset);
        return true;
    });
    Check(matches == std::vector<std::size_t>({0, 1}), "Overlapping matches changed");
    matches.clear();
    VisitPatternMatches(bytes, *ParseBytePattern("?? BB"), [&](std::size_t offset) {
        matches.push_back(offset);
        return true;
    });
    Check(matches == std::vector<std::size_t>({2}), "End-of-buffer match missed");
    unsigned calls{};
    VisitPatternMatches(bytes, *ParseBytePattern("??"), [&](std::size_t) {
        ++calls;
        return false;
    });
    Check(calls == 1, "Match limit ignored");
    VisitPatternMatches(bytes, BytePattern{}, [&](std::size_t) {
        ++calls;
        return true;
    });
    VisitPatternMatches(bytes, BytePattern(5, -1), [&](std::size_t) {
        ++calls;
        return true;
    });
    Check(calls == 1, "Empty/oversized pattern matched");
}

void BuildSelection() {
    using namespace scripthookv_ce;
    using namespace scripthookv_ce::game;
    const auto &profile = Legacy3889Profile;
    const BuildInfo supported{profile.family,    profile.build,       profile.imageSize,
                              profile.timestamp, profile.fingerprint, true};
    Check(FindBuildProfile(supported) == &profile, "Supported build not selected");
    for (unsigned field = 0; field < 6; ++field) {
        auto changed = supported;
        switch (field) {
        case 0:
            changed.family = GameFamily::Enhanced;
            break;
        case 1:
            ++changed.build;
            break;
        case 2:
            ++changed.imageSize;
            break;
        case 3:
            ++changed.timestamp;
            break;
        case 4:
            changed.sha256[0] ^= 1;
            break;
        case 5:
            changed.valid = false;
            break;
        }
        Check(!FindBuildProfile(changed), "Partial build identity accepted");
        Check(!Resolve({}, changed).context, "Unsupported build reached address resolver");
    }
    auto unclassified = supported;
    unclassified.family = GameFamily::Unknown;
    Check(IdentifyExecutable(unclassified) == GameFamily::Legacy, "Exact disk identity did not classify edition");
    Check(!FindBuildProfile(unclassified), "Unclassified runtime identity authorized");
    Check(!FindBuildProfile({GameFamily::Enhanced, 1158, 0, 0, {}, true}), "Recognized Enhanced version authorized");

    // Exercise future registration without installing a fake supported build.
    auto enhanced = profile;
    enhanced.family = GameFamily::Enhanced;
    enhanced.fingerprint[0] ^= 1;
    enhanced.name = "Synthetic Enhanced fixture";
    const std::array<const BuildProfile *, 2> editions{&profile, &enhanced};
    auto enhancedBuild = supported;
    enhancedBuild.family = GameFamily::Enhanced;
    enhancedBuild.sha256 = enhanced.fingerprint;
    Check(FindBuildProfile(enhancedBuild, editions) == &enhanced, "Edition/version collision selected wrong profile");
    Check(FindBuildProfile(supported, editions) == &profile, "Legacy selection changed with Enhanced entry");
    const std::array<const BuildProfile *, 2> ambiguous{&profile, &profile};
    Check(!FindBuildProfile(supported, ambiguous), "Ambiguous registration selected by order");
    Check(!AuditSignatures({}, {}).Passed(), "Empty signature catalogue passed");
    Check(!runtime::BuildBackend{}.Complete(), "Incomplete backend accepted");
}

void StoryStability() {
    using namespace scripthookv_ce::runtime::story;
    Stability stability;
    Result ready{Reason::Allowed};
    ready.snapshot.persistent = 0x10000;
    ready.snapshot.persistentId = 1;
    Check(!stability.Observe(ready, 100) && !stability.Observe(ready, 2099) && stability.Observe(ready, 2100),
          "Story stability duration changed");
    ready.snapshot.persistentId = 2;
    Check(!stability.Observe(ready, 2101), "New script identity reused old stability window");
    Check(!stability.Observe({Reason::Loading}, 4200) && !stability.Observe(ready, 4201),
          "Rejected Story state did not reset stability");
    Check(!stability.Observe(ready, 0), "Backwards clock retained stability");
}

void SignatureSets() {
    using namespace scripthookv_ce::game;
    Image image{0x100000, {0xaa, 0xbb, 0xcc, 0xdd}, {{0, 4, IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ}}};
    const std::array<GameSignature, 1> first{{{SignatureId::StoryLoading, "First.State", "AA BB", 0}}};
    const std::array<GameSignature, 2> second{{{SignatureId::StoryLoading, "Second.State", "CC DD", 2},
                                               {SignatureId::ProgramLookup, "Second.Lookup", "BB CC", 1}}};
    Check(AuditSignatures(image, first).Passed() && AuditSignatures(image, second).Passed(),
          "Signature audit requires a fixed build's catalogue or count");
    const std::array<GameSignature, 2> duplicate{{first[0], first[0]}};
    Check(!AuditSignatures(image, duplicate).Passed(), "Duplicate semantic signature IDs accepted");
}

void SectionsAndLimits() {
    using namespace scripthookv_ce::game;
    constexpr auto code = IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ;
    Image image{0x100000, {0x48, 0x89, 0x48, 0x89}, {{0, 2, code}, {2, 2, IMAGE_SCN_MEM_READ}}};
    Check(Scan(image, *Parse("48 89"), code) == std::vector<std::uintptr_t>({0}), "Section filtering changed");
    Check(Scan(image, *Parse("89 48"), IMAGE_SCN_MEM_READ).empty(), "Matched across section boundary");
    image.sections.push_back({3, 100, code});
    Check(Scan(image, *Parse("48 89"), code).size() == 1, "Out-of-bounds section scanned");
    image.bytes.assign(5000, 0xaa);
    image.sections = {{0, 5000, code}};
    Check(Scan(image, *Parse("AA"), code).size() == 4097, "Resolver match cap changed");
}

void CatalogueAudit() {
    using namespace scripthookv_ce::game;
    Image image;
    image.base = 0x10000000;
    image.bytes.resize(legacy3889::ImageSize);
    for (const auto &signature : legacy3889::Signatures) {
        const auto pattern = Parse(signature.pattern);
        Check(pattern.has_value(), "Catalogue has malformed signature");
        image.sections.push_back({static_cast<std::uint32_t>(signature.expectedRva),
                                  static_cast<std::uint32_t>(pattern->size()),
                                  IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ});
        for (std::size_t i = 0; i < pattern->size(); ++i)
            image.bytes[signature.expectedRva + i] = static_cast<unsigned char>((*pattern)[i] < 0 ? 0 : (*pattern)[i]);
    }
    Check(AuditSignatures(image, scripthookv_ce::game::Legacy3889Profile.signatures).Passed(),
          "Catalogue anchors rejected");
    // Repeated short instructions are allowed only when the known anchor is present.
    const auto &first = legacy3889::Signatures.front();
    const auto pattern = *Parse(first.pattern);
    std::copy_n(image.bytes.begin() + first.expectedRva, pattern.size(), image.bytes.begin() + 64);
    image.sections.push_back(
        {64, static_cast<std::uint32_t>(pattern.size()), IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ});
    Check(AuditSignatures(image, scripthookv_ce::game::Legacy3889Profile.signatures).Passed(),
          "Verified repeated anchor rejected");
    image.bytes[first.expectedRva] ^= 0xff;
    const auto changed = AuditSignatures(image, scripthookv_ce::game::Legacy3889Profile.signatures);
    Check(!changed.Passed() && !changed.Get(first.id), "Relocated-only pattern accepted");
    Check(changed.diagnostics.size() == legacy3889::Signatures.size(), "Audit stopped at first failure");
    // Matching patterns never authorize a build without the exact fingerprint.
    Check(!Resolve(image, {}).context, "Unknown build authorized");
}

void ResolverEvidence() {
    using namespace scripthookv_ce::game;
    using namespace legacy3889;
    Image image;
    image.base = 0x10000000;
    image.bytes.resize(ImageSize);
    const auto write = [&](std::uintptr_t rva, std::span<const unsigned char> bytes) {
        std::copy(bytes.begin(), bytes.end(), image.bytes.begin() + rva);
    };
    const auto section = [&](std::uintptr_t rva, std::size_t size, std::uint32_t flags) {
        image.sections.push_back({static_cast<std::uint32_t>(rva), static_cast<std::uint32_t>(size), flags});
    };
    constexpr auto code = IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_EXECUTE;
    constexpr auto data = IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE;
    const auto relative = [&](std::uintptr_t rva, std::span<const unsigned char> opcode, std::uintptr_t target) {
        write(rva, opcode);
        const auto displacement =
            static_cast<std::int32_t>(static_cast<std::int64_t>(target) - rva - opcode.size() - 4);
        std::memcpy(image.bytes.data() + rva + opcode.size(), &displacement, sizeof displacement);
    };
    for (const auto &signature : Signatures) {
        const auto pattern = *Parse(signature.pattern);
        for (std::size_t i = 0; i < pattern.size(); ++i)
            image.bytes[signature.expectedRva + i] = static_cast<unsigned char>(pattern[i] < 0 ? 0 : pattern[i]);
        section(signature.expectedRva, pattern.size(), code);
    }
    for (const auto &probe : scripthookv_ce::runtime::bootstrap3889::Probes)
        write(probe.rva, {probe.bytes, probe.size});
    write(ProgressProbe, Evidence_progress);
    write(ActiveProbe, Evidence_active);
    write(StartedProbe, Evidence_started);
    write(LoadingProbe, Evidence_loading);
    write(ActiveCompare, Evidence_activeCompare);
    write(StartedCompare, Evidence_startedCompare);
    write(TimerBody, Evidence_timerBody);
    write(FrameCountBody, Evidence_frameCount);
    write(InputWindowProbe, Evidence_inputWindow);
    constexpr unsigned char lea[]{0x48, 0x8d, 0x0d}, call[]{0xe8}, jump[]{0xe9};
    relative(ProgramLookup + 18, lea, ProgramLock);
    relative(ProgramLookupCall, lea, ProgramTable);
    relative(ProgramLookupCall + 7, call, ProgramLookup);
    relative(TimerEntry, jump, TimerBody);
    relative(FrameCountEntry, jump, FrameCountBody);
    for (auto rva :
         {Tick, Wrapper, Interpreter, NativeResolver, BatchResolver, TimerEntry, DispatchCall, FrameCountEntry})
        section(rva, 32, code);
    section(FrameCountBody, sizeof Evidence_frameCount, code);
    section(InputWindowProbe, sizeof Evidence_inputWindow, code);
    section(InputClientRectImport, 8, code);
    for (auto rva : {Pool, RegistrationTable, ProgramTable, TlsIndex, Globals, ActiveScript, GameState, NetworkProgress,
                     NetworkObject, TimerValue, FrameCounter, InputWindowSlot})
        section(rva, 8, data);
    section(DerivedVtable, 48, IMAGE_SCN_MEM_READ);
    const auto tick = image.base + Tick, wrapper = image.base + Wrapper;
    std::memcpy(image.bytes.data() + DerivedVtable + TickSlot, &tick, sizeof tick);
    std::memcpy(image.bytes.data() + DerivedVtable + WrapperSlot, &wrapper, sizeof wrapper);
    const scripthookv_ce::BuildInfo build{
        scripthookv_ce::GameFamily::Legacy, Build, ImageSize, Timestamp, Fingerprint, true};
    const auto valid = Resolve(image, build);
    if (!valid.context) {
        for (const auto &diagnostic : valid.diagnostics)
            std::cerr << diagnostic << '\n';
    }
    Check(valid.context.has_value(), "Complete supported-build evidence rejected");
    Check(valid.context->programLookup == image.base + ProgramLookup &&
              valid.context->timerValue == image.base + TimerValue &&
              valid.context->nativeReturn == image.base + NativeReturn,
          "Resolved context addresses changed");
    Check(valid.context->frameCounter == image.base + FrameCounter &&
              valid.context->inputWindowSlot == image.base + InputWindowSlot,
          "Optional evidence rejected");

    // Wildcards may still match after an update while the decoded target changed.
    image.bytes[ProgramLookupCall + 3] ^= 1;
    Check(AuditSignatures(image, scripthookv_ce::game::Legacy3889Profile.signatures).Passed() &&
              !Resolve(image, build).context,
          "Incorrect RIP target authorized");
    image.bytes[ProgramLookupCall + 3] ^= 1;
    image.bytes[Tick] ^= 1;
    Check(!Resolve(image, build).context, "Changed exact instruction evidence authorized");
    image.bytes[Tick] ^= 1;
    image.bytes[DerivedVtable + TickSlot] ^= 1;
    Check(!Resolve(image, build).context, "Changed vtable authorized");
    image.bytes[DerivedVtable + TickSlot] ^= 1;
    for (auto &entry : image.sections)
        if (entry.rva == Globals)
            entry.flags |= IMAGE_SCN_MEM_EXECUTE;
    Check(!Resolve(image, build).context, "Executable data section authorized");
}

void ModuleScanner() {
    using namespace scripthookv_ce::engine;
    std::vector<std::uint8_t> bytes(4096);
    auto *dos = reinterpret_cast<IMAGE_DOS_HEADER *>(bytes.data());
    dos->e_magic = IMAGE_DOS_SIGNATURE;
    dos->e_lfanew = sizeof(IMAGE_DOS_HEADER);
    auto *nt = reinterpret_cast<IMAGE_NT_HEADERS64 *>(bytes.data() + dos->e_lfanew);
    nt->Signature = IMAGE_NT_SIGNATURE;
    nt->FileHeader.Machine = IMAGE_FILE_MACHINE_AMD64;
    nt->FileHeader.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER64);
    nt->FileHeader.NumberOfSections = 1;
    nt->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    nt->OptionalHeader.SizeOfImage = static_cast<DWORD>(bytes.size());
    nt->OptionalHeader.SizeOfHeaders = 1024;
    auto *section = IMAGE_FIRST_SECTION(nt);
    section->VirtualAddress = 1024;
    section->Misc.VirtualSize = 8;
    section->Characteristics = IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ;
    bytes[1024] = bytes[1026] = 0xaa;
    const auto module = reinterpret_cast<HMODULE>(bytes.data());
    scripthookv_ce::game::Image snapshot;
    const auto base = reinterpret_cast<std::uintptr_t>(bytes.data());
    Check(!scripthookv_ce::game::Snapshot(base, snapshot, scripthookv_ce::game::Legacy3889Profile.imageSize),
          "Diagnostic image admitted as supported build");
    Check(scripthookv_ce::game::Snapshot(base, snapshot, 0) && snapshot.bytes[1024] == 0xaa,
          "Read-only snapshot of updated image failed");
    nt->OptionalHeader.SizeOfImage = 512u * 1024 * 1024 + 1;
    Check(!scripthookv_ce::game::Snapshot(base, snapshot, 0), "Oversized diagnostic snapshot accepted");
    nt->OptionalHeader.SizeOfImage = static_cast<DWORD>(bytes.size());
    Check(ScanModule(module, ParsePattern("AA"), 0).empty(), "Zero match limit ignored");
    Check(ScanModule(module, ParsePattern("AA"), 1).size() == 1, "Module match limit ignored");
    Check(ScanModule(module, ParsePattern("AA")).size() == 2, "Module matches changed");
    Check(!ScanUnique(module, "AA"), "Ambiguous module match accepted");
    Check(ScanUnique(module, "AA 00 AA").value() == reinterpret_cast<std::uintptr_t>(bytes.data()) + 1024,
          "Unique scan changed");
    section->Misc.VirtualSize = 4096;
    Check(ScanModule(module, ParsePattern("AA")).empty(), "Out-of-image module section scanned");
    Check(!scripthookv_ce::game::Snapshot(base, snapshot, 0), "Out-of-image snapshot section accepted");
    Check(ScanModule(reinterpret_cast<HMODULE>(1), ParsePattern("AA")).empty(), "Invalid module not contained");
    Check(!Address(UINTPTR_MAX).add(1) && !Address(1).add(-1), "Address overflow checks changed");
}
} // namespace

int main() {
    try {
        Patterns();
        BuildSelection();
        StoryStability();
        SignatureSets();
        SectionsAndLimits();
        CatalogueAudit();
        ResolverEvidence();
        ModuleScanner();
        std::cout << "Engine regression checks passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
