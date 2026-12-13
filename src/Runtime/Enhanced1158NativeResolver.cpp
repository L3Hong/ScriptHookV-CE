#include "Enhanced1158NativeResolver.h"
#include "NativeRuntime.h"
#include "../Engine/Enhanced1158NativeProfile.h"
#include <cstring>

namespace scripthookv_ce::runtime {
namespace {
constexpr std::size_t NodeExtent = 0xc4, BucketCount = 256, EntryCount = 7;
constexpr unsigned MaxNodes = 4096;
std::uint32_t Word(const unsigned char *data) noexcept {
    std::uint32_t value{};
    std::memcpy(&value, data, sizeof value);
    return value;
}
std::uint64_t Encoded(const unsigned char *data, std::uintptr_t address, std::size_t offset) noexcept {
    const auto key = Word(data + offset + 8) ^ static_cast<std::uint32_t>(address + offset);
    return std::uint64_t(Word(data + offset) ^ key) | (std::uint64_t(Word(data + offset + 4) ^ key) << 32);
}
template <std::size_t N>
bool Instruction(const game::Image &image, std::uintptr_t rva, const unsigned char (&expected)[N]) noexcept {
    std::array<unsigned char, N> bytes{};
    return image.In(rva, N, IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ) && image.Read(rva, bytes.data(), N) &&
           std::memcmp(bytes.data(), expected, N) == 0;
}
} // namespace

std::optional<Enhanced1158NativeResolver> Enhanced1158NativeResolver::Create(const game::Image &image,
                                                                             const BuildInfo &build) noexcept {
    using namespace game::enhanced1158;
    if (!Matches(build) || image.bytes.size() != ImageSize || !image.base || image.base > UINTPTR_MAX - ImageSize)
        return {};
    constexpr unsigned char prologue[]{0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56,
                                       0x57, 0x55, 0x53, 0x83, 0x79, 0x2c, 0x00};
    constexpr unsigned char next[]{0x8b, 0x57, 0x08, 0x31, 0xfa, 0x8b, 0x37, 0x31, 0xd6, 0x33, 0x57,
                                   0x04, 0x48, 0xc1, 0xe2, 0x20, 0x48, 0x09, 0xf2, 0x48, 0x89, 0xd7};
    constexpr unsigned char count[]{0x48, 0x8d, 0x5f, 0x48, 0x8b, 0x57, 0x48, 0x33, 0x57, 0x4c, 0x31, 0xda};
    constexpr unsigned char hash[]{0x8b, 0x74, 0x57, 0x5c, 0x31, 0xee, 0x8b, 0x5c, 0x57, 0x54, 0x31, 0xf3,
                                   0x33, 0x74, 0x57, 0x58, 0x48, 0xc1, 0xe6, 0x20, 0x48, 0x09, 0xf3};
    std::array<unsigned char, 7> reference{};
    if (!image.In(RegistrationReference, reference.size(), IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ) ||
        !image.Read(RegistrationReference, reference.data(), reference.size()) || reference[0] != 0x4c ||
        reference[1] != 0x8d || reference[2] != 0x0d)
        return {};
    std::int32_t displacement{};
    std::memcpy(&displacement, reference.data() + 3, sizeof displacement);
    const auto target = static_cast<std::int64_t>(RegistrationReference + reference.size()) + displacement;
    if (target != RegistrationTable ||
        !image.In(RegistrationTable, BucketCount * sizeof(std::uintptr_t), IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE,
                  IMAGE_SCN_MEM_EXECUTE) ||
        !Instruction(image, NativeResolver, prologue) || !Instruction(image, 0x91bf90, next) ||
        !Instruction(image, 0x91bfa8, count) || !Instruction(image, 0x91bfd0, hash))
        return {};

    Enhanced1158NativeResolver resolver;
    resolver.base_ = image.base;
    resolver.table_ = image.base + RegistrationTable;
    for (const auto &section : image.sections) {
        if (section.rva > image.bytes.size() || section.size > image.bytes.size() - section.rva)
            return {};
        if ((section.flags & (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ)) !=
            (IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ))
            continue;
        if (resolver.codeCount_ == resolver.code_.size())
            return {};
        resolver.code_[resolver.codeCount_++] = {section.rva, section.size};
    }
    return resolver;
}

bool Enhanced1158NativeResolver::ContainsCode(std::uintptr_t address) const noexcept {
    if (address < base_)
        return false;
    const auto rva = address - base_;
    for (std::size_t i = 0; i < codeCount_; ++i)
        if (rva >= code_[i].rva && rva - code_[i].rva < code_[i].size)
            return true;
    return false;
}

Enhanced1158NativeResolver::Result Enhanced1158NativeResolver::Resolve(const Reader &reader,
                                                                       std::uint64_t incoming) const noexcept {
    const auto translated = NativeRuntime::Instance().Translate(incoming);
    if (!translated.PermitsLookup())
        return {.translatedHash = translated.hash};
    return Lookup(reader, translated.hash);
}
Enhanced1158NativeResolver::Result Enhanced1158NativeResolver::Lookup(const Reader &reader,
                                                                      std::uint64_t hash) const noexcept {
    Result result{.translatedHash = hash};
    if (!hash)
        return result;
    result.status = Status::MalformedTable;
    std::uintptr_t node{};
    if (!reader.read || !reader.read(reader.context, table_ + (hash & 255) * sizeof node, &node, sizeof node))
        return result;
    auto checkpoint = node;
    unsigned distance{}, power = 1;
    while (node && result.nodesVisited < MaxNodes) {
        if (node < 0x10000 || node % alignof(std::uintptr_t) || node > UINTPTR_MAX - NodeExtent)
            return result;
        std::array<unsigned char, NodeExtent> bytes{};
        if (!reader.read(reader.context, node, bytes.data(), bytes.size()))
            return result;
        ++result.nodesVisited;
        const auto count =
            Word(bytes.data() + 0x48) ^ Word(bytes.data() + 0x4c) ^ static_cast<std::uint32_t>(node + 0x48);
        if (count > EntryCount)
            return result;
        for (unsigned i = 0; i < count; ++i) {
            const auto value = Encoded(bytes.data(), node, 0x54 + 16 * i);
            if ((value & 255) != (hash & 255))
                return result;
            if (value != hash)
                continue;
            std::uintptr_t handler{};
            std::memcpy(&handler, bytes.data() + 0x10 + 8 * i, sizeof handler);
            result.status = Status::InvalidHandler;
            unsigned char first{};
            if (!ContainsCode(handler) || !reader.read(reader.context, handler, &first, sizeof first))
                return result;
            result.handler = handler;
            result.status = Status::Resolved;
            return result;
        }
        node = static_cast<std::uintptr_t>(Encoded(bytes.data(), node, 0));
        if (node && node == checkpoint)
            return result;
        if (++distance == power) {
            checkpoint = node;
            distance = 0;
            power *= 2;
        }
    }
    if (!node)
        result.status = Status::NotRegistered;
    return result;
}
} // namespace scripthookv_ce::runtime
