#pragma once

#include "GameImage.h"
#include <algorithm>

namespace scripthookv_ce::game {

inline bool LocalRead(void *, std::uintptr_t address, void *out, std::size_t size) {
    SIZE_T done{};
    return address && size <= UINTPTR_MAX - address &&
           ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void *>(address), out, size, &done) &&
           done == size;
}

// The runtime supplies its profile's exact image size. A zero expected
// size is for read-only diagnostics on an updated executable, never admission.
inline bool Snapshot(std::uintptr_t base, Image &image, std::uint32_t expectedImageSize) {
    image = {};
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    if (!LocalRead(nullptr, base, &dos, sizeof dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 ||
        dos.e_lfanew > 4096 || base > UINTPTR_MAX - static_cast<unsigned>(dos.e_lfanew) ||
        !LocalRead(nullptr, base + dos.e_lfanew, &nt, sizeof nt) || nt.Signature != IMAGE_NT_SIGNATURE ||
        nt.FileHeader.Machine != IMAGE_FILE_MACHINE_AMD64 || nt.OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC ||
        nt.FileHeader.SizeOfOptionalHeader != sizeof(IMAGE_OPTIONAL_HEADER64) || !nt.FileHeader.NumberOfSections ||
        nt.FileHeader.NumberOfSections > 96 ||
        (expectedImageSize && nt.OptionalHeader.SizeOfImage != expectedImageSize) || !nt.OptionalHeader.SizeOfImage ||
        nt.OptionalHeader.SizeOfImage > 512u * 1024 * 1024 || base > UINTPTR_MAX - nt.OptionalHeader.SizeOfImage ||
        nt.OptionalHeader.SizeOfHeaders < sizeof nt || nt.OptionalHeader.SizeOfHeaders > nt.OptionalHeader.SizeOfImage)
        return false;
    const auto sectionRva = static_cast<std::size_t>(dos.e_lfanew) + 24 + nt.FileHeader.SizeOfOptionalHeader;
    std::vector<IMAGE_SECTION_HEADER> sections(nt.FileHeader.NumberOfSections);
    const auto sectionBytes = sections.size() * sizeof sections[0];
    if (sectionRva > nt.OptionalHeader.SizeOfHeaders || sectionBytes > nt.OptionalHeader.SizeOfHeaders - sectionRva ||
        !LocalRead(nullptr, base + sectionRva, sections.data(), sectionBytes))
        return false;
    image.base = base;
    image.bytes.resize(nt.OptionalHeader.SizeOfImage);
    if (!LocalRead(nullptr, base, image.bytes.data(), nt.OptionalHeader.SizeOfHeaders))
        return false;
    for (const auto &section : sections) {
        const auto size = section.Misc.VirtualSize;
        if (!size || section.VirtualAddress > image.bytes.size() || size > image.bytes.size() - section.VirtualAddress)
            return false;
        for (const auto &previous : image.sections)
            if (section.VirtualAddress < previous.rva + previous.size && previous.rva < section.VirtualAddress + size)
                return false;
        image.sections.push_back({section.VirtualAddress, size, section.Characteristics});
        // Unreadable regions remain zero. Final admission independently verifies
        // instruction evidence and live pages before publishing any address.
        std::uintptr_t cursor = base + section.VirtualAddress, end = cursor + size;
        while (cursor < end) {
            MEMORY_BASIC_INFORMATION info{};
            if (!VirtualQuery(reinterpret_cast<void *>(cursor), &info, sizeof info))
                return false;
            const auto region = reinterpret_cast<std::uintptr_t>(info.BaseAddress);
            if (info.RegionSize > UINTPTR_MAX - region)
                return false;
            const auto regionEnd = region + info.RegionSize;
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

} // namespace scripthookv_ce::game
