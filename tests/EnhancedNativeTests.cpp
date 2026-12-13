#include "Engine/Enhanced1158NativeProfile.h"
#include "Runtime/Enhanced1158NativeResolver.h"
#include <iostream>
#include <stdexcept>
void RunEnhancedRuntimeTests();

namespace {
using Resolver = scripthookv_ce::runtime::Enhanced1158NativeResolver;
using namespace scripthookv_ce;
void Check(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
void Bytes(game::Image &image, std::uintptr_t at, std::initializer_list<unsigned char> bytes) {
    std::copy(bytes.begin(), bytes.end(), image.bytes.begin() + at);
}
struct Fixture {
    game::Image image{0x140000000,
                      std::vector<unsigned char>(game::enhanced1158::ImageSize),
                      {{0x91bf20, 0x20000, IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ},
                       {0x3ed4c20, 2048, IMAGE_SCN_MEM_READ | IMAGE_SCN_MEM_WRITE}}};
    std::array<unsigned char, 0xc4> node{}, other{};
    static constexpr std::uintptr_t Node = 0x240000000, Other = Node + 0x1000;
    BuildInfo build{GameFamily::Enhanced,          game::enhanced1158::Build,       game::enhanced1158::ImageSize,
                    game::enhanced1158::Timestamp, game::enhanced1158::Fingerprint, true};
    static constexpr std::uint64_t Wait = 0x4ede34fbadd967a6ull;
    std::uintptr_t handler = image.base + 0x920ea0;

    Fixture() {
        Bytes(image, 0x91bf20, {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x83, 0x79, 0x2c, 0x00});
        Bytes(image, 0x91bf39, {0x4c, 0x8d, 0x0d, 0xe0, 0x8c, 0x5b, 0x03});
        Bytes(image, 0x91bf90, {0x8b, 0x57, 0x08, 0x31, 0xfa, 0x8b, 0x37, 0x31, 0xd6, 0x33, 0x57,
                                0x04, 0x48, 0xc1, 0xe2, 0x20, 0x48, 0x09, 0xf2, 0x48, 0x89, 0xd7});
        Bytes(image, 0x91bfa8, {0x48, 0x8d, 0x5f, 0x48, 0x8b, 0x57, 0x48, 0x33, 0x57, 0x4c, 0x31, 0xda});
        Bytes(image, 0x91bfd0, {0x8b, 0x74, 0x57, 0x5c, 0x31, 0xee, 0x8b, 0x5c, 0x57, 0x54, 0x31, 0xf3,
                                0x33, 0x74, 0x57, 0x58, 0x48, 0xc1, 0xe6, 0x20, 0x48, 0x09, 0xf3});
        SetEntry(Wait);
    }
    void SetEntry(std::uint64_t hash) {
        node.fill(0);
        image.bytes[0x920ea0] = 0xc3;
        std::memcpy(image.bytes.data() + game::enhanced1158::RegistrationTable + (hash & 255) * 8, &Node, 8);
        Encode(node, Node, 0, 0);
        Count(node, Node, 1);
        Encode(node, Node, 0x54, hash);
        std::memcpy(node.data() + 0x10, &handler, 8);
    }
    static void Count(std::array<unsigned char, 0xc4> &data, std::uintptr_t address, std::uint32_t count) {
        count ^= static_cast<std::uint32_t>(address + 0x48);
        std::memcpy(data.data() + 0x48, &count, 4);
    }
    static void Encode(std::array<unsigned char, 0xc4> &data, std::uintptr_t address, std::size_t offset,
                       std::uint64_t value) {
        const std::uint32_t key = static_cast<std::uint32_t>(address + offset);
        const std::uint32_t lo = static_cast<std::uint32_t>(value) ^ key;
        const std::uint32_t hi = static_cast<std::uint32_t>(value >> 32) ^ key;
        std::memcpy(data.data() + offset, &lo, 4);
        std::memcpy(data.data() + offset + 4, &hi, 4);
    }
    static bool Read(void *raw, std::uintptr_t address, void *out, std::size_t size) {
        auto &fixture = *static_cast<Fixture *>(raw);
        for (auto pair : {std::pair{Node, &fixture.node}, std::pair{Other, &fixture.other}}) {
            if (address >= pair.first && address - pair.first <= pair.second->size() &&
                size <= pair.second->size() - (address - pair.first)) {
                std::memcpy(out, pair.second->data() + address - pair.first, size);
                return true;
            }
        }
        return game::Image::Reader(&fixture.image, address, out, size);
    }
    Resolver::Reader Reader() {
        return {Read, this};
    }
};

void Run() {
    Fixture fixture;
    auto resolver = Resolver::Create(fixture.image, fixture.build);
    Check(resolver.has_value(), "Exact Enhanced native context rejected");
    auto result = resolver->Lookup(fixture.Reader(), Fixture::Wait);
    Check(result.status == Resolver::Status::Resolved && result.handler == fixture.handler,
          "Registered unchanged native failed");
    Check(resolver->Lookup(fixture.Reader(), 0).status == Resolver::Status::InvalidHash, "Zero native accepted");
    Check(resolver->Lookup({}, Fixture::Wait).status == Resolver::Status::MalformedTable, "Missing reader accepted");
    Check(resolver->Lookup(fixture.Reader(), 0x123456789abcdef1ull).status == Resolver::Status::NotRegistered,
          "Missing hash resolved to a handler");

    for (unsigned i = 0; i < 6; ++i) {
        auto build = fixture.build;
        switch (i) {
        case 0:
            build.family = GameFamily::Legacy;
            break;
        case 1:
            ++build.build;
            break;
        case 2:
            ++build.imageSize;
            break;
        case 3:
            ++build.timestamp;
            break;
        case 4:
            build.sha256[0] ^= 1;
            break;
        case 5:
            build.valid = false;
            break;
        }
        Check(!Resolver::Create(fixture.image, build), "Partial build identity authorized native lookup");
    }
    for (auto rva : {0x91bf20, 0x91bf39, 0x91bf90, 0x91bfa8, 0x91bfd0}) {
        fixture.image.bytes[rva] ^= 1;
        Check(!Resolver::Create(fixture.image, fixture.build), "Changed resolver instruction accepted");
        fixture.image.bytes[rva] ^= 1;
    }
    fixture.image.sections[1].flags |= IMAGE_SCN_MEM_EXECUTE;
    Check(!Resolver::Create(fixture.image, fixture.build), "Executable registration table accepted");
    fixture.image.sections[1].flags &= ~IMAGE_SCN_MEM_EXECUTE;
    fixture.image.base = UINTPTR_MAX - 16;
    Check(!Resolver::Create(fixture.image, fixture.build), "Overflowing image base accepted");
    fixture.image.base = 0x140000000;

    fixture.SetEntry(0x1dd05e817c89c737ull);
    result = resolver->Lookup(fixture.Reader(), 0x1dd05e817c89c737ull);
    Check(result.status == Resolver::Status::Resolved && result.translatedHash == 0x1dd05e817c89c737ull,
          "Independent modern timer handler not resolved for Enhanced");

    fixture.SetEntry(Fixture::Wait);
    Fixture::Count(fixture.node, Fixture::Node, 8);
    Check(resolver->Lookup(fixture.Reader(), Fixture::Wait).status == Resolver::Status::MalformedTable,
          "Oversized node accepted");
    fixture.SetEntry(Fixture::Wait);
    const auto dataHandler = fixture.image.base + game::enhanced1158::RegistrationTable;
    std::memcpy(fixture.node.data() + 0x10, &dataHandler, 8);
    Check(resolver->Lookup(fixture.Reader(), Fixture::Wait).status == Resolver::Status::InvalidHandler,
          "Non-code handler accepted");
    fixture.SetEntry(Fixture::Wait);
    Fixture::Count(fixture.node, Fixture::Node, 0);
    Fixture::Count(fixture.other, Fixture::Other, 0);
    Fixture::Encode(fixture.node, Fixture::Node, 0, Fixture::Other);
    Fixture::Encode(fixture.other, Fixture::Other, 0, Fixture::Node);
    result = resolver->Lookup(fixture.Reader(), Fixture::Wait);
    Check(result.status == Resolver::Status::MalformedTable && result.nodesVisited < 10,
          "Multi-node cycle was not bounded");
}
} // namespace

int main() {
    try {
        Run();
        RunEnhancedRuntimeTests();
        std::cout << "Enhanced native regressions passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
