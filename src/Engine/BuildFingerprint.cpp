#include "BuildFingerprint.h"
#include <bcrypt.h>
#include <algorithm>
#include <cwctype>
#include <iomanip>
#include <sstream>
#include <vector>
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "version.lib")

namespace scripthookv_ce::engine {
namespace {

bool ReadExact(HANDLE file, void *destination, DWORD bytes) noexcept {
    auto *out = static_cast<unsigned char *>(destination);
    DWORD total = 0;
    while (total < bytes) {
        DWORD got = 0;
        if (!ReadFile(file, out + total, bytes - total, &got, nullptr) || got == 0)
            return false;
        total += got;
    }
    return true;
}

bool SeekAbsolute(HANDLE file, std::uint64_t offset) noexcept {
    LARGE_INTEGER pos{};
    pos.QuadPart = static_cast<LONGLONG>(offset);
    return SetFilePointerEx(file, pos, nullptr, FILE_BEGIN) != FALSE;
}

bool Sha256Handle(HANDLE file, std::array<std::uint8_t, 32> &digest) noexcept {
    BCRYPT_ALG_HANDLE alg{};
    BCRYPT_HASH_HANDLE hash{};
    PUCHAR object = nullptr;
    PUCHAR buffer = nullptr;
    DWORD objectSize = 0;
    DWORD cbResult = 0;
    bool success = false;

    do {
        if (!SeekAbsolute(file, 0))
            break;
        if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0)
            break;
        if (BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objectSize), sizeof(objectSize),
                              &cbResult, 0) < 0)
            break;
        object = static_cast<PUCHAR>(HeapAlloc(GetProcessHeap(), 0, objectSize));
        if (!object)
            break;
        if (BCryptCreateHash(alg, &hash, object, objectSize, nullptr, 0, 0) < 0)
            break;

        constexpr DWORD bufferSize = 1024 * 1024;
        buffer = static_cast<PUCHAR>(HeapAlloc(GetProcessHeap(), 0, bufferSize));
        if (!buffer)
            break;
        for (;;) {
            DWORD got = 0;
            if (!ReadFile(file, buffer, bufferSize, &got, nullptr))
                break;
            if (got == 0) {
                success = BCryptFinishHash(hash, digest.data(), static_cast<ULONG>(digest.size()), 0) >= 0;
                break;
            }
            if (BCryptHashData(hash, buffer, got, 0) < 0)
                break;
        }
    } while (false);

    if (hash)
        BCryptDestroyHash(hash);
    if (object)
        HeapFree(GetProcessHeap(), 0, object);
    if (buffer)
        HeapFree(GetProcessHeap(), 0, buffer);
    if (alg)
        BCryptCloseAlgorithmProvider(alg, 0);
    return success;
}

std::uint32_t ReadBuildNumber(const VS_FIXEDFILEINFO &fi) noexcept {
    return static_cast<std::uint32_t>(HIWORD(fi.dwFileVersionLS));
}

GameFamily FamilyForBuild(std::uint32_t build) noexcept {
    if (build == 3889)
        return GameFamily::Legacy;
    if (build == 1158)
        return GameFamily::Enhanced;
    return GameFamily::Unknown;
}

BuildInfo ReadVersionInfo(const std::wstring &path) {
    BuildInfo b{};
    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &ignored);
    if (!size)
        return b;
    std::vector<unsigned char> data(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data()))
        return b;

    VS_FIXEDFILEINFO *fi = nullptr;
    UINT length = 0;
    if (VerQueryValueW(data.data(), L"\\", reinterpret_cast<void **>(&fi), &length) && fi &&
        length >= sizeof(VS_FIXEDFILEINFO) && fi->dwSignature == 0xFEEF04BD) {
        b.build = ReadBuildNumber(*fi);
        b.family = FamilyForBuild(b.build);
    }
    return b;
}

} // namespace

BuildInfo InspectExecutable(const std::wstring &path) {
    BuildInfo b = ReadVersionInfo(path);

    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return b;

    do {
        IMAGE_DOS_HEADER dos{};
        if (!SeekAbsolute(file, 0) || !ReadExact(file, &dos, sizeof(dos)))
            break;
        if (dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0)
            break;

        LARGE_INTEGER size{};
        if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0)
            break;
        const auto ntOffset = static_cast<std::uint64_t>(dos.e_lfanew);
        if (ntOffset > static_cast<std::uint64_t>(size.QuadPart) ||
            sizeof(IMAGE_NT_HEADERS64) > static_cast<std::uint64_t>(size.QuadPart) - ntOffset)
            break;

        IMAGE_NT_HEADERS64 nt{};
        if (!SeekAbsolute(file, ntOffset) || !ReadExact(file, &nt, sizeof(nt)))
            break;
        if (nt.Signature != IMAGE_NT_SIGNATURE || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
            nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64)
            break;

        b.imageSize = nt.OptionalHeader.SizeOfImage;
        b.timestamp = nt.FileHeader.TimeDateStamp;
        if (!Sha256Handle(file, b.sha256))
            break;
        b.valid = true;
    } while (false);

    CloseHandle(file);
    return b;
}

bool FileSha256(const wchar_t *path, std::array<std::uint8_t, 32> &digest) noexcept {
    if (!path)
        return false;
    const auto file =
        CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    const bool okay = Sha256Handle(file, digest);
    CloseHandle(file);
    return okay;
}
BuildInfo DetectBuild(HMODULE module) {
    if (!module)
        return {};
    std::wstring path(32768, L'\0');
    const DWORD count = GetModuleFileNameW(module, path.data(), static_cast<DWORD>(path.size()));
    if (!count || count >= path.size())
        return {};
    path.resize(count);
    return InspectExecutable(path);
}

std::wstring FileVersionString(const std::wstring &path) {
    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &ignored);
    if (!size)
        return L"unknown";
    std::vector<unsigned char> data(size);
    if (!GetFileVersionInfoW(path.c_str(), 0, size, data.data()))
        return L"unknown";
    VS_FIXEDFILEINFO *fi = nullptr;
    UINT length = 0;
    if (!VerQueryValueW(data.data(), L"\\", reinterpret_cast<void **>(&fi), &length) || !fi ||
        length < sizeof(VS_FIXEDFILEINFO))
        return L"unknown";

    std::wostringstream out;
    out << HIWORD(fi->dwFileVersionMS) << L'.' << LOWORD(fi->dwFileVersionMS) << L'.' << HIWORD(fi->dwFileVersionLS)
        << L'.' << LOWORD(fi->dwFileVersionLS);
    return out.str();
}

std::string Sha256Hex(const std::array<std::uint8_t, 32> &digest) {
    std::ostringstream out;
    out << std::hex << std::setfill('0');
    for (const auto byte : digest)
        out << std::setw(2) << static_cast<unsigned>(byte);
    return out.str();
}

bool IsStoryModeProcess() {
    std::wstring path(32768, L'\0');
    const DWORD count = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    if (!count || count >= path.size())
        return false;
    path.resize(count);
    std::transform(path.begin(), path.end(), path.begin(),
                   [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return path.find(L"gta5") != std::wstring::npos || path.find(L"gtav") != std::wstring::npos;
}

} // namespace scripthookv_ce::engine
