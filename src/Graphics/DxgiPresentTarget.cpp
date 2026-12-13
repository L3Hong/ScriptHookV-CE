#include "PresentCapture.h"
#include "DxgiTargetEvidence.h"
#include "../Diagnostics/Logger.h"
#include "../Engine/BuildFingerprint.h"
#include "../Engine/DxgiBuildProfile26100.h"
#include <bcrypt.h>
#include <array>
#include <algorithm>
#include <cwctype>
#include <cstring>
#include <cstdio>
#include <string>
#include <vector>
#include <psapi.h>
#include <wintrust.h>
#include <softpub.h>
#pragma comment(lib, "wintrust.lib")
#pragma comment(lib, "version.lib")
namespace scripthookv_ce::graphics {
namespace {
// Captured GTA receiver 0x207d3c45240 -> table dxgi+0xcd688 -> [8].
// Exact DXGI profile for Windows 10.0.26100.9711.
using namespace dxgi26100;
bool Read(std::uintptr_t at, void *out, std::size_t n) {
    SIZE_T got{};
    return ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void *>(at), out, n, &got) && got == n;
}
bool Page(HMODULE image, std::uintptr_t at, DWORD protection) {
    MEMORY_BASIC_INFORMATION p{};
    return VirtualQuery(reinterpret_cast<void *>(at), &p, sizeof p) && p.State == MEM_COMMIT && p.Type == MEM_IMAGE &&
           p.AllocationBase == image && p.Protect == protection;
}
} // namespace
BranchEvidence DecodeRelativeBranch(std::uintptr_t entry, std::span<const unsigned char> bytes) noexcept {
    BranchEvidence b{};
    if (bytes.empty())
        return b;
    unsigned offset{};
    bool wide{};
    if (bytes[0] == 0xe9 || bytes[0] == 0xe8) {
        b.kind = bytes[0] == 0xe9 ? RelativeBranch::Jump32 : RelativeBranch::Call32;
        b.length = 5;
        offset = 1;
        wide = true;
    } else if (bytes[0] == 0xeb) {
        b.kind = RelativeBranch::Jump8;
        b.length = 2;
        offset = 1;
    } else if (bytes[0] >= 0x70 && bytes[0] <= 0x7f) {
        b.kind = RelativeBranch::Conditional8;
        b.length = 2;
        offset = 1;
    } else if (bytes.size() >= 2 && bytes[0] == 0x0f && bytes[1] >= 0x80 && bytes[1] <= 0x8f) {
        b.kind = RelativeBranch::Conditional32;
        b.length = 6;
        offset = 2;
        wide = true;
    } else
        return b;
    if (bytes.size() < b.length)
        return b;
    if (wide)
        std::memcpy(&b.displacement, bytes.data() + offset, 4);
    else
        b.displacement = static_cast<std::int8_t>(bytes[offset]);
    if (entry > UINTPTR_MAX - b.length)
        return b;
    const auto next = entry + b.length;
    const auto magnitude = b.displacement < 0 ? static_cast<std::uint64_t>(-static_cast<std::int64_t>(b.displacement))
                                              : static_cast<std::uint64_t>(b.displacement);
    if (b.displacement < 0) {
        if (next < magnitude)
            return b;
        b.destination = next - static_cast<std::uintptr_t>(magnitude);
    } else {
        if (magnitude > UINTPTR_MAX - next)
            return b;
        b.destination = next + static_cast<std::uintptr_t>(magnitude);
    }
    b.valid = true;
    return b;
}
bool DxgiPresentBodyMatches(std::uintptr_t entry, std::span<const unsigned char> body,
                            DxgiTargetEvidence *evidence) noexcept {
    if (evidence)
        *evidence = {};
    if (body.size() != dxgi26100::PresentBytes)
        return false;
    std::array<std::uint8_t, 32> digest{};
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(body.data()),
                   static_cast<ULONG>(body.size()), digest.data(), static_cast<ULONG>(digest.size())) < 0)
        return false;
    try {
        if (engine::Sha256Hex(digest) == dxgi26100::PresentSha256)
            return true;
        if (evidence) {
            evidence->bodyMismatch = true;
            evidence->entry = entry;
            evidence->tick = GetTickCount64();
            evidence->size = static_cast<unsigned>(evidence->bytes.size());
            std::copy_n(body.begin(), evidence->bytes.size(), evidence->bytes.begin());
            evidence->observedHash = digest;
        }
    } catch (...) {
    }
    return false;
}
bool DecodeInlineAbsoluteRelay(std::span<const unsigned char> bytes, std::uintptr_t &target) noexcept {
    target = 0;
    constexpr std::array<unsigned char, 6> prefix{0xff, 0x25, 0, 0, 0, 0};
    if (bytes.size() != 14 || !std::equal(prefix.begin(), prefix.end(), bytes.begin()))
        return false;
    static_assert(sizeof(target) == 8);
    std::memcpy(&target, bytes.data() + 6, 8);
    return true;
}
namespace {
std::string Hex(std::uint64_t n) {
    char text[24]{};
    std::snprintf(text, sizeof text, "0x%llx", static_cast<unsigned long long>(n));
    return text;
}
std::string Quoted(const wchar_t *value) {
    std::string result = "\"";
    // Escape control bytes and quotes so paths cannot create forged log rows.
    const int size = WideCharToMultiByte(CP_UTF8, 0, value, -1, nullptr, 0, nullptr, nullptr);
    if (size > 0 && size <= 4 * 32768) {
        std::string utf(static_cast<std::size_t>(size), '\0');
        WideCharToMultiByte(CP_UTF8, 0, value, -1, utf.data(), size, nullptr, nullptr);
        for (int i = 0; i < size - 1; ++i) {
            const auto c = static_cast<unsigned char>(utf[static_cast<std::size_t>(i)]);
            if (c == '"' || c == '\\') {
                result += '\\';
                result += static_cast<char>(c);
            } else if (c < 32 || c == 127) {
                char escaped[7]{};
                std::snprintf(escaped, sizeof escaped, "\\u%04x", c);
                result += escaped;
            } else
                result += static_cast<char>(c);
        }
    }
    return result + '"';
}
struct ModuleLease {
    HMODULE value{};
    ~ModuleLease() {
        if (value)
            FreeLibrary(value);
    }
};
struct FileLease {
    HANDLE value{INVALID_HANDLE_VALUE};
    ~FileLease() {
        if (value != INVALID_HANDLE_VALUE)
            CloseHandle(value);
    }
};
std::string ModuleIdentity(HMODULE module) {
    // Disk identity is sampled, not a claim that loaded code matches the file.
    std::array<wchar_t, 32768> path{};
    const auto count = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (!count || count >= path.size())
        return " pathAvailable=0 identity=Unavailable diskSha256=Unavailable fileVersion=Unavailable "
               "signature=Unavailable";
    std::string result = " pathAvailable=1 path=" + Quoted(path.data());
    MODULEINFO info{};
    if (K32GetModuleInformation(GetCurrentProcess(), module, &info, sizeof info))
        result += " imageBase=" + Hex(reinterpret_cast<std::uintptr_t>(info.lpBaseOfDll)) +
                  " imageSize=" + Hex(info.SizeOfImage);
    // Deny file replacement/writes during hash/version/signature observations.
    FileLease file{CreateFileW(path.data(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (file.value == INVALID_HANDLE_VALUE)
        return result +
               " diskIdentity=Unavailable diskSha256=Unavailable fileVersion=Unavailable signature=Unavailable "
               "fileError=" +
               Hex(GetLastError());
    LARGE_INTEGER bytes{};
    if (!GetFileSizeEx(file.value, &bytes) || bytes.QuadPart < 0 || bytes.QuadPart > 512ll * 1024 * 1024)
        return result +
               " diskIdentity=SkippedSizeLimit diskSha256=Unavailable fileVersion=Unavailable signature=Unavailable";
    std::array<std::uint8_t, 32> hash{};
    result += " diskSha256=" + (engine::FileSha256(path.data(), hash) ? engine::Sha256Hex(hash) : "Unavailable");
    DWORD ignored{};
    const auto size = GetFileVersionInfoSizeW(path.data(), &ignored);
    bool versionKnown{};
    if (size && size <= 1024 * 1024) {
        std::vector<unsigned char> data(size);
        VS_FIXEDFILEINFO *version{};
        UINT length{};
        if (GetFileVersionInfoW(path.data(), 0, size, data.data()) &&
            VerQueryValueW(data.data(), L"\\", reinterpret_cast<void **>(&version), &length) &&
            length >= sizeof(*version) && version->dwSignature == 0xfeef04bd) {
            result += " fileVersion=" + std::to_string(HIWORD(version->dwFileVersionMS)) + "." +
                      std::to_string(LOWORD(version->dwFileVersionMS)) + "." +
                      std::to_string(HIWORD(version->dwFileVersionLS)) + "." +
                      std::to_string(LOWORD(version->dwFileVersionLS));
            versionKnown = true;
        }
    }
    if (!versionKnown)
        result += " fileVersion=Unavailable";
    WINTRUST_FILE_INFO target{};
    target.cbStruct = sizeof target;
    target.pcwszFilePath = path.data();
    target.hFile = file.value;
    WINTRUST_DATA trust{};
    trust.cbStruct = sizeof trust;
    trust.dwUIChoice = WTD_UI_NONE;
    trust.fdwRevocationChecks = WTD_REVOKE_NONE;
    trust.dwUnionChoice = WTD_CHOICE_FILE;
    trust.pFile = &target;
    trust.dwStateAction = WTD_STATEACTION_VERIFY;
    trust.dwProvFlags = WTD_CACHE_ONLY_URL_RETRIEVAL | WTD_REVOCATION_CHECK_NONE;
    GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    const LONG status = WinVerifyTrust(reinterpret_cast<HWND>(INVALID_HANDLE_VALUE), &policy, &trust);
    trust.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(reinterpret_cast<HWND>(INVALID_HANDLE_VALUE), &policy, &trust);
    const char *label = status == ERROR_SUCCESS         ? "VerifiedCacheOnly"
                        : status == TRUST_E_NOSIGNATURE ? "NoEmbeddedSignature"
                                                        : "VerificationFailed";
    return result + " signature=" + label + " trustStatus=" + Hex(static_cast<std::uint32_t>(status)) +
           " revocation=NotChecked identityScope=DiskSnapshot";
}
void ObservePrivateRelay(std::uintptr_t address, const MEMORY_BASIC_INFORMATION &memory) {
    // Query/read are separate observations. Never claim an atomic snapshot or
    // infer the writer from a final destination's containing module.
    std::string row = "Graphics.DxgiRelaySnapshot address=" + Hex(address);
    const auto access = memory.Protect & 0xff;
    const auto base = reinterpret_cast<std::uintptr_t>(memory.BaseAddress);
    const bool readable =
        memory.State == MEM_COMMIT && memory.Type == MEM_PRIVATE && !(memory.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
        (access == PAGE_EXECUTE_READ || access == PAGE_EXECUTE_READWRITE || access == PAGE_EXECUTE_WRITECOPY) &&
        address >= base && address <= UINTPTR_MAX - 14 && memory.RegionSize >= 14 &&
        address - base <= memory.RegionSize - 14;
    std::array<unsigned char, 14> bytes{};
    SIZE_T copied{};
    bool read{};
    if (readable)
        read = ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<void *>(address), bytes.data(), bytes.size(),
                                 &copied) &&
               copied == bytes.size();
    const auto error = readable && !read ? GetLastError() : ERROR_SUCCESS;
    row += " readAttempted=" + std::to_string(readable) + " readComplete=" + std::to_string(read) +
           " bytesRequested=" + std::to_string(readable ? 14 : 0) + " readError=" + Hex(error);
    std::uintptr_t target{};
    bool decoded{};
    if (read) {
        std::string hex;
        constexpr char digits[] = "0123456789ABCDEF";
        for (auto b : bytes) {
            hex += digits[b >> 4];
            hex += digits[b & 15];
        }
        row += " observedBytes=" + hex;
        decoded = DecodeInlineAbsoluteRelay(bytes, target);
    }
    row += " format=" + std::string(decoded ? "RipIndirectInline64" : "Unclassified") +
           " embeddedTarget=" + (decoded ? Hex(target) : "Unavailable");
    if (decoded) {
        MEMORY_BASIC_INFORMATION page{};
        ModuleLease owner;
        if (VirtualQuery(reinterpret_cast<void *>(target), &page, sizeof page) && page.State == MEM_COMMIT &&
            page.Type == MEM_IMAGE &&
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(target),
                               &owner.value) &&
            owner.value == page.AllocationBase)
            row += " targetOwnership=LoadedImage targetRva=" +
                   Hex(target - reinterpret_cast<std::uintptr_t>(owner.value)) + ModuleIdentity(owner.value);
        else
            row += " targetOwnership=Unknown";
    }
    log::Write(log::Level::Warning,
               row + " targetReads=0 execution=0 installer=Unknown snapshotAtomic=0 decision=Rejected");
}
} // namespace
void LogRejectedDxgiPresent(const DxgiTargetEvidence &e) noexcept {
    if (!e.bodyMismatch)
        return;
    try {
        std::string bytes;
        constexpr char digits[] = "0123456789ABCDEF";
        for (unsigned i = 0; i < (std::min)(e.size, static_cast<unsigned>(e.bytes.size())); ++i) {
            bytes += digits[e.bytes[i] >> 4];
            bytes += digits[e.bytes[i] & 15];
        }
        const auto branch = DecodeRelativeBranch(
            e.entry, std::span(e.bytes).first((std::min)(e.size, static_cast<unsigned>(e.bytes.size()))));
        constexpr const char *kinds[]{"None",      "JumpRel32",        "JumpRel8",
                                      "CallRel32", "ConditionalRel32", "ConditionalRel8"};
        log::Write(
            log::Level::Warning,
            "Graphics.DxgiTargetEvidence schema=1 decision=Rejected reason=BodyHashMismatch entry=" + Hex(e.entry) +
                " observedBytes=" + bytes + " observedSha256=" + engine::Sha256Hex(e.observedHash) +
                " expectedSha256=" + dxgi26100::PresentSha256 + " captureTick=" + std::to_string(e.tick) +
                " branch=" + kinds[static_cast<unsigned>(branch.kind)] +
                " branchLength=" + std::to_string(branch.length) + " branchValid=" + std::to_string(branch.valid) +
                " displacement=" + std::to_string(branch.displacement) +
                " destination=" + (branch.valid ? Hex(branch.destination) : "Unavailable") +
                " relayObservation=SeparateRow detourFollowed=0");
        if (branch.valid) {
            MEMORY_BASIC_INFORMATION memory{};
            const auto queried = VirtualQuery(reinterpret_cast<void *>(branch.destination), &memory, sizeof memory);
            const DWORD error = queried ? ERROR_SUCCESS : GetLastError();
            std::string row = "Graphics.DxgiDestination querySucceeded=" + std::to_string(queried != 0) +
                              " queryError=" + Hex(error) + " destination=" + Hex(branch.destination);
            if (queried) {
                row += " state=" + Hex(memory.State) + " protection=" + Hex(memory.Protect) +
                       " type=" + Hex(memory.Type) +
                       " allocationBase=" + Hex(reinterpret_cast<std::uintptr_t>(memory.AllocationBase)) +
                       " regionBase=" + Hex(reinterpret_cast<std::uintptr_t>(memory.BaseAddress)) +
                       " regionSize=" + Hex(memory.RegionSize);
                ModuleLease owner;
                bool identified{};
                if (memory.State == MEM_COMMIT && memory.Type == MEM_IMAGE &&
                    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                                       reinterpret_cast<LPCWSTR>(branch.destination), &owner.value) &&
                    owner.value == memory.AllocationBase) {
                    row += " ownership=LoadedImage" + ModuleIdentity(owner.value);
                    identified = true;
                }
                if (!identified)
                    row += memory.State != MEM_COMMIT   ? " ownership=UnknownUncommitted"
                           : memory.Type == MEM_PRIVATE ? " ownership=UnknownPrivate"
                           : memory.Type == MEM_MAPPED  ? " ownership=UnknownMapped"
                                                        : " ownership=UnknownImage";
            } else
                row += " ownership=Unknown";
            log::Write(log::Level::Warning, row + " installer=Unknown snapshotAtomic=0");
            if (queried && branch.kind == RelativeBranch::Jump32 && memory.Type == MEM_PRIVATE)
                ObservePrivateRelay(branch.destination, memory);
        }
        // Known-name observations only; no injected-module absence claim.
        for (const auto name : {L"socialclub.dll", L"SocialClubD3D12Renderer.dll", L"GameOverlayRenderer64.dll",
                                L"DiscordHook64.dll", L"DiscordHook.dll", L"discord_partner_sdk.dll"}) {
            ModuleLease module;
            const bool present = GetModuleHandleExW(0, name, &module.value) != FALSE;
            log::Write(log::Level::Warning,
                       "Graphics.OverlayModule name=" + Quoted(name) + " present=" + std::to_string(present) +
                           (present ? ModuleIdentity(module.value) : "") + " scope=KnownLoadedModuleNames");
        }
        log::Flush();
    } catch (...) {
        try {
            log::Write(log::Level::Warning, "Graphics.DxgiTargetEvidence collection=Incomplete decision=Rejected");
        } catch (...) {
        }
    }
}
bool VerifiedDxgiPresentSlot(PresentAdapter::Forward *&slot, PresentAdapter::Forward &original, HMODULE &image,
                             DxgiTargetEvidence *evidence, IDXGISwapChain *receiver) noexcept {
    slot = nullptr;
    original = nullptr;
    image = nullptr;
    if (evidence)
        *evidence = {};
    try {
        const auto module = GetModuleHandleW(L"dxgi.dll");
        if (!module)
            return false;
        wchar_t path[32768]{};
        const auto length = GetModuleFileNameW(module, path, 32768);
        if (!length || length >= 32768)
            return false;
        std::wstring expected = path;
        wchar_t system[MAX_PATH]{};
        if (!GetSystemDirectoryW(system, MAX_PATH))
            return false;
        std::wstring genuine = std::wstring(system) + L"\\dxgi.dll";
        std::transform(expected.begin(), expected.end(), expected.begin(), towlower);
        std::transform(genuine.begin(), genuine.end(), genuine.begin(), towlower);
        if (expected != genuine)
            return false;
        const auto base = reinterpret_cast<std::uintptr_t>(module);
        IMAGE_DOS_HEADER dos{};
        DWORD nt{};
        IMAGE_FILE_HEADER fh{};
        IMAGE_OPTIONAL_HEADER64 oh{};
        if (!Read(base, &dos, sizeof dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < sizeof dos ||
            dos.e_lfanew > 0x1000 || !Read(base + dos.e_lfanew, &nt, 4) || nt != IMAGE_NT_SIGNATURE ||
            !Read(base + dos.e_lfanew + 4, &fh, sizeof fh) ||
            !Read(base + dos.e_lfanew + 4 + sizeof fh, &oh, sizeof oh) || oh.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
            oh.SizeOfImage < 0x1000 || oh.SizeOfImage > 512u * 1024u * 1024u)
            return false;
        const auto inImage = [&](std::uintptr_t p) { return p >= base && p - base < oh.SizeOfImage; };
        const auto execImage = [&](std::uintptr_t p) {
            MEMORY_BASIC_INFORMATION m{};
            return inImage(p) && VirtualQuery(reinterpret_cast<void *>(p), &m, sizeof m) && m.State == MEM_COMMIT &&
                   m.Type == MEM_IMAGE && m.AllocationBase == module && !(m.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
                   ((m.Protect & 255) == PAGE_EXECUTE_READ || (m.Protect & 255) == PAGE_EXECUTE_READWRITE ||
                    (m.Protect & 255) == PAGE_EXECUTE_WRITECOPY);
        };
        const auto readOnlyImage = [&](std::uintptr_t p) {
            MEMORY_BASIC_INFORMATION m{};
            return inImage(p) && VirtualQuery(reinterpret_cast<void *>(p), &m, sizeof m) && m.State == MEM_COMMIT &&
                   m.Type == MEM_IMAGE && m.AllocationBase == module && !(m.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
                   ((m.Protect & 255) == PAGE_READONLY || (m.Protect & 255) == PAGE_WRITECOPY);
        };
        if (!receiver)
            return false;
        void **table{};
        if (!Read(reinterpret_cast<std::uintptr_t>(receiver), &table, sizeof table) || !table ||
            !readOnlyImage(reinterpret_cast<std::uintptr_t>(table)))
            return false;
        std::array<void *, 23> entries{};
        if (!Read(reinterpret_cast<std::uintptr_t>(table), entries.data(), entries.size() * sizeof(void *)) ||
            !execImage(reinterpret_cast<std::uintptr_t>(entries[8])) ||
            !execImage(reinterpret_cast<std::uintptr_t>(entries[13])) ||
            !execImage(reinterpret_cast<std::uintptr_t>(entries[22])))
            return false;
        HMODULE self{}, owner{};
        if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                               reinterpret_cast<LPCWSTR>(&VerifiedDxgiPresentSlot), &self) &&
            GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS, reinterpret_cast<LPCWSTR>(entries[8]), &owner) &&
            owner == self)
            return false;
        log::Write(log::Level::Info, "Graphics.DxgiStructuralProof module=" + ModuleIdentity(module) +
                                         " tableRva=" + Hex(reinterpret_cast<std::uintptr_t>(table) - base) +
                                         " slot8Rva=" + Hex(reinterpret_cast<std::uintptr_t>(entries[8]) - base) +
                                         " slot13Rva=" + Hex(reinterpret_cast<std::uintptr_t>(entries[13]) - base) +
                                         " slot22Rva=" + Hex(reinterpret_cast<std::uintptr_t>(entries[22]) - base) +
                                         " entry8=" + Hex(reinterpret_cast<std::uintptr_t>(entries[8])) +
                                         " entry13=" + Hex(reinterpret_cast<std::uintptr_t>(entries[13])) +
                                         " entry22=" + Hex(reinterpret_cast<std::uintptr_t>(entries[22])) +
                                         " detourShape=diagnostic-only forwardImage=1");
        log::Flush();
        image = module;
        slot = reinterpret_cast<PresentAdapter::Forward *>(table + 8);
        original = reinterpret_cast<PresentAdapter::Forward>(entries[8]);
        return true;
    } catch (...) {
        return false;
    }
}
} // namespace scripthookv_ce::graphics
