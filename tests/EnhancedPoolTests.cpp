#include "Runtime/EnhancedEntityPools.h"
#include <map>
#include <vector>
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace scripthookv_ce;
namespace pools = runtime::enhanced_pools;
namespace p = game::enhanced1158::pools;
namespace {
void Check(bool value, const char *message) {
    if (!value)
        throw std::runtime_error(message);
}
struct Access final : pools::Access {
    static constexpr std::uintptr_t Base = 0x140000000, Guid = 0x240000000, GuidStorage = 0x240001000,
                                    GuidFlags = 0x240003000, Ped = 0x240004000, Object = 0x240005000,
                                    Pickup = 0x240006000, VehicleOuter = 0x240007000, Vehicle = 0x240007100,
                                    PedStorage = 0x240008000, ObjectStorage = 0x240009000, PickupStorage = 0x24000a000,
                                    VehicleStorage = 0x24000b000, VehicleFlags = 0x24000c000,
                                    VehicleEntity = 0x24000d000, Node = 0x24000e000;
    std::map<std::uintptr_t, unsigned char> memory;
    bool current = true, code = true, failCreate{}, corruptCreate{}, anyOutput{};
    unsigned creates{}, faults{}, writes{}, audits{}, reads{}, heaps{};
    int *output{};
    std::size_t outputBytes{};
    pools::Backend *backend{};
    p::Header guid{};
    void (*afterRead)(Access &, std::uintptr_t, std::size_t) noexcept {};
    template <class T> void Put(std::uintptr_t at, const T &value) {
        const auto *bytes = reinterpret_cast<const unsigned char *>(&value);
        for (std::size_t i = 0; i < sizeof value; ++i)
            memory[at + i] = bytes[i];
    }
    template <class T> T Get(std::uintptr_t at) {
        T result{};
        Check(Read(at, &result, sizeof result), "Missing fixture bytes");
        return result;
    }
    void Zero(std::uintptr_t at, std::size_t size) {
        for (std::size_t i = 0; i < size; ++i)
            memory[at + i] = 0;
    }
    static p::EncodedRoot Encode(std::uintptr_t value, p::Encoding kind) {
        p::EncodedRoot out{1, 0, 0x123456789abcdef0ull};
        const auto key = std::rotl(out.key, kind == p::Encoding::Pickup ? 31 : 30);
        auto bits = ~std::uint64_t(value);
        if (kind == p::Encoding::GuidOrPed)
            bits = std::rotr(std::rotr(bits, int((key & 31) + 2)), 32);
        else
            bits = std::rotr(std::rotr(bits, 32), int((key & 31) + (kind == p::Encoding::Object ? 3 : 5)));
        out.value = bits ^ key;
        return out;
    }
    Access() {
        for (auto pair : {std::pair{Base + p::Guid, Guid}, std::pair{Base + p::Peds, Ped}})
            Put(pair.first, Encode(pair.second, p::Encoding::GuidOrPed));
        Put(Base + p::Objects, Encode(Object, p::Encoding::Object));
        Put(Base + p::Pickups, Encode(Pickup, p::Encoding::Pickup));
        for (auto entry :
             {std::pair{Ped, PedStorage}, std::pair{Object, ObjectStorage}, std::pair{Pickup, PickupStorage}}) {
            p::Header header{Base + 0x500, entry.second, entry.second + 0x800, 4, 0x80, 1, 3, 1, 0};
            Put(entry.first, header);
            Zero(entry.second, 4 * 0x80);
            Zero(header.flags, 4);
            for (unsigned i = 1; i < 4; ++i)
                Put(header.flags + i, std::uint8_t{0x81});
        }
        Put(Base + p::Vehicles, VehicleOuter);
        Put(VehicleOuter, Vehicle);
        Zero(Vehicle, 0x40);
        Put(Vehicle + 8, VehicleStorage);
        Put(Vehicle + 0x10, std::uint64_t{4});
        Put(Vehicle + 0x38, VehicleFlags);
        Zero(VehicleStorage, 32);
        Put(VehicleStorage, VehicleEntity);
        Put(VehicleFlags, std::uint32_t{1});
        Zero(VehicleEntity, 0x80);
        guid = {Base + 0x500, GuidStorage, GuidFlags, 300, 16, 2, 299, 2, 0};
        Put(Guid, guid);
        Zero(GuidStorage, 300 * 16);
        Zero(GuidFlags, 300);
        for (unsigned i = 2; i < 300; ++i) {
            Put(GuidStorage + i * 16, i == 299 ? -1 : int(i + 1));
            Put(GuidFlags + i, std::uint8_t{0x81});
        }
        Put(Base + p::ComponentType, std::uint32_t{42});
        Existing(0, PedStorage, Node, 9);
        Existing(1, VehicleEntity, Node + 0x20, 12);
    }
    void Existing(unsigned index, std::uintptr_t entity, std::uintptr_t node, std::uint8_t flag) {
        Put(GuidStorage + index * 16, Base + p::GuidVtable);
        Put(GuidStorage + index * 16 + 8, entity);
        Put(GuidFlags + index, flag);
        Put(entity + 0x10, node);
        Put(node, GuidStorage + index * 16);
        Put(node + 8, std::uintptr_t{});
    }
    bool Current() noexcept override {
        return current;
    }
    bool Code() noexcept override {
        return code;
    }
    bool Read(std::uintptr_t at, void *out, std::size_t n) noexcept override {
        ++reads;
        if (at == GuidStorage && n == 300 * 16)
            ++audits;
        for (std::size_t i = 0; i < n; ++i) {
            auto it = memory.find(at + i);
            if (it == memory.end())
                return false;
            static_cast<unsigned char *>(out)[i] = it->second;
        }
        if (afterRead) afterRead(*this, at, n);
        return true;
    }
    bool Heap(std::uintptr_t at, std::size_t n) noexcept override {
        ++heaps;
        return at >= 0x240000000 && n && n <= UINTPTR_MAX - at && at + n <= 0x240020000;
    }
    bool ImageCode(std::uintptr_t at, std::size_t n) noexcept override {
        return at >= Base && n && at + n < Base + game::enhanced1158::ImageSize;
    }
    bool Writable(int *at, std::size_t n) noexcept override {
        auto a = reinterpret_cast<std::uintptr_t>(at), b = reinterpret_cast<std::uintptr_t>(output);
        return anyOutput || (a >= b && n <= outputBytes && a - b <= outputBytes - n);
    }
    bool Write(int *at, int value) noexcept override {
        if (!Writable(at, 4))
            return false;
        *at = value;
        ++writes;
        return true;
    }
    bool Create(std::uintptr_t entity, int &handle) noexcept override {
        ++creates;
        if (failCreate)
            return false;
        if (backend && backend->Address(9))
            return false; // reentry must be denied
        auto h = Get<p::Header>(Guid);
        const auto index = unsigned(h.head);
        const auto next = Get<int>(h.storage + index * 16);
        h.head = next;
        if (next == -1)
            h.tail = -1;
        ++h.used;
        Put(Guid, h);
        Existing(index, entity, Node + 0x100 + index * 16, 2);
        handle = int((index << 8) | 2);
        if (corruptCreate)
            Put(ObjectStorage + 0x800, std::uint8_t{0x83});
        return true;
    }
    void Fault() noexcept override {
        ++faults;
        current = false;
    }
    template <std::size_t N> void Output(std::array<int, N> &array) {
        output = array.data();
        outputBytes = sizeof array;
    }
};
void Run() {
    Access access;
    pools::Backend backend(access, Access::Base);
    access.backend = &backend;
    std::array<int, 8> out{};
    access.Output(out);
    Check(backend.Enumerate(pools::Kind::Peds, out.data(), 8) == 1 && out[0] == 9 && access.creates == 0,
          "Existing ped GUID not reused");
    Check(backend.Enumerate(pools::Kind::Vehicles, out.data(), 8) == 1 && out[0] == 268 && access.creates == 0,
          "Vehicle bitmap/handle failed");
    Check(backend.Enumerate(pools::Kind::Objects, out.data(), 8) == 1 && out[0] == 514 && access.creates == 1,
          "Object GUID creation failed");
    Check(backend.Enumerate(pools::Kind::Pickups, out.data(), 8) == 1 && out[0] == 770 && access.creates == 2,
          "Pickup GUID creation failed");
    Check(backend.Address(9) == Access::PedStorage && backend.Address(268) == Access::VehicleEntity &&
              backend.Address(514) == Access::ObjectStorage && backend.Address(770) == Access::PickupStorage,
          "SDK handle resolution failed");
    Check(!backend.Address(-1) && !backend.Address(8) && !backend.Address(0x7fffffff), "Invalid/stale handle resolved");
    access.Put(Access::GuidFlags, std::uint8_t{0x89});
    Check(!backend.Address(9), "Vacant GUID resolved");
    access.Put(Access::GuidFlags, std::uint8_t{9});
    bool foreign = true;
    std::thread thread([&] { foreign = backend.Address(9) != 0; });
    thread.join();
    Check(!foreign, "Foreign owner resolved entity");
    access.current = false;
    Check(!backend.Address(9) && !backend.Enumerate(pools::Kind::Objects, out.data(), 8),
          "Closed admission accessed pool");
    access.current = true;
    access.code = false;
    Check(!backend.Address(9), "Modified code admitted pool call");
    access.code = true;
    Check(!backend.Enumerate(pools::Kind::Peds, nullptr, 8) && !backend.Enumerate(pools::Kind::Peds, out.data(), -1),
          "Invalid output admitted");
    access.anyOutput = true;
    Check(!backend.Enumerate(pools::Kind::Peds, reinterpret_cast<int *>(Access::GuidStorage), 1),
          "GUID output overlap admitted");
    Check(!backend.Enumerate(pools::Kind::Peds, reinterpret_cast<int *>(Access::VehicleStorage), 1),
          "Cross-category output overlap admitted");
    access.anyOutput = false;
    Access reserve;
    pools::Backend reserved(reserve, Access::Base);
    reserve.Output(out);
    auto h = reserve.Get<p::Header>(Access::Guid);
    h.used = 44;
    reserve.Put(Access::Guid, h);
    Check(reserved.Enumerate(pools::Kind::Peds, out.data(), 8) == 1 &&
              !reserved.Enumerate(pools::Kind::Objects, out.data(), 8) && !reserve.creates,
          "GUID reserve protection or reuse failed");
    Access cycle;
    pools::Backend cyclic(cycle, Access::Base);
    cycle.Output(out);
    cycle.Put(Access::GuidStorage + 2 * 16, int{2});
    Check(!cyclic.Enumerate(pools::Kind::Objects, out.data(), 8) && !cycle.creates,
          "Corrupt allocator free chain invoked helper");
    Access nodes;
    pools::Backend bounded(nodes, Access::Base);
    nodes.Output(out);
    nodes.Put(Access::ObjectStorage + 0x10, Access::Node + 0x800);
    nodes.Put(Access::Node + 0x800, Access::ObjectStorage);
    nodes.Put(Access::Node + 0x808, Access::Node + 0x800);
    Check(!bounded.Enumerate(pools::Kind::Objects, out.data(), 8) && !nodes.creates,
          "Unknown component invoked allocating helper");
    Access typed;
    pools::Backend typedBackend(typed, Access::Base);
    typed.Output(out);
    const auto node = Access::Node + 0x800, component = Access::Node + 0x900, vtable = Access::Base + 0x1000,
               getter = Access::Base + 0x1100;
    typed.Put(Access::ObjectStorage + 0x10, node);
    typed.Put(node, component);
    typed.Put(node + 8, std::uintptr_t{});
    typed.Put(component, vtable);
    typed.Put(vtable + 0x18, getter);
    const std::array<unsigned char, 8> getterBytes{0xb8, 7, 0, 0, 0, 0xc3, 0, 0};
    typed.Put(getter, getterBytes);
    Check(typedBackend.Enumerate(pools::Kind::Objects, out.data(), 8) == 1 && typed.creates == 1,
          "Proven non-GUID component blocked creation");
    Access linked;
    pools::Backend linkedBackend(linked, Access::Base);
    linked.Output(out);
    linked.Put(Access::ObjectStorage + 0x10, node);
    linked.Put(node, component);
    linked.Put(node + 8, node);
    linked.Put(component, vtable);
    linked.Put(vtable + 0x18, getter);
    linked.Put(getter, getterBytes);
    Check(!linkedBackend.Enumerate(pools::Kind::Objects, out.data(), 8) && !linked.creates,
          "Cyclic component list was not bounded");
    Access batch;
    pools::Backend batched(batch, Access::Base);
    batch.Output(out);
    batch.Put(Access::ObjectStorage + 0x801, std::uint8_t{5});
    auto objectHeader = batch.Get<p::Header>(Access::Object);
    objectHeader.used = 2;
    objectHeader.head = 2;
    batch.Put(Access::Object, objectHeader);
    Check(batched.Enumerate(pools::Kind::Objects, out.data(), 8) == 2 && batch.creates == 2 && batch.audits == 1,
          "Call-scoped allocator audit did not advance through verified single-pop transitions");
    Access holes;
    pools::Backend sparse(holes, Access::Base);
    holes.Output(out);
    holes.Put(Access::VehicleFlags, std::uint32_t{7});
    holes.Put(Access::VehicleStorage + 16, Access::VehicleEntity + 0x100);
    holes.Zero(Access::VehicleEntity + 0x100, 0x80);
    Check(sparse.Enumerate(pools::Kind::Vehicles, out.data(), 8) == 2,
          "Null vehicle slot stopped enumeration before later entries");
    Access mutation;
    pools::Backend stopped(mutation, Access::Base);
    mutation.Output(out);
    mutation.corruptCreate = true;
    Check(!stopped.Enumerate(pools::Kind::Objects, out.data(), 8) && mutation.creates == 1 && mutation.faults == 1 &&
              !stopped.Enumerate(pools::Kind::Objects, out.data(), 8) && mutation.creates == 1,
          "Uncertain mutation retried or published stale handle");
    Access failure;
    pools::Backend failed(failure, Access::Base);
    failure.Output(out);
    failure.failCreate = true;
    Check(!failed.Enumerate(pools::Kind::Objects, out.data(), 8) && failure.creates == 1 && failure.faults == 1,
          "Helper failure was not quarantined");

    Access hints;
    pools::Backend hinted(hints, Access::Base);
    hints.Put(Access::Vehicle + 0x10, std::uint64_t{128});
    hints.Zero(Access::VehicleStorage, 128 * 8);
    hints.Zero(Access::VehicleFlags, 16);
    hints.Put(Access::VehicleFlags + 12, std::uint32_t{0x80000000u});
    hints.Put(Access::VehicleStorage + 127 * 8, Access::VehicleEntity);
    hints.reads = 0;
    Check(hinted.Address(268) == Access::VehicleEntity, "Cold batched vehicle resolution failed");
    const auto coldReads = hints.reads;
    hints.reads = 0;
    Check(hinted.Address(268) == Access::VehicleEntity && hints.reads < coldReads,
          "Warm slot hint repeated capacity traversal");
    hints.Put(Access::VehicleFlags + 12, std::uint32_t{});
    Check(!hinted.Address(268), "Deleted hinted vehicle returned");
    hints.Put(Access::VehicleFlags + 12, std::uint32_t{0x80000000u});
    hints.Put(Access::VehicleStorage + 127 * 8, Access::VehicleEntity + 0x100);
    Check(!hinted.Address(268), "Reused slot authorized old GUID owner");
    hints.Put(Access::GuidStorage + 16 + 8, Access::VehicleEntity + 0x100);
    hints.Put(Access::GuidFlags + 1, std::uint8_t{13});
    Check(!hinted.Address(268) && hinted.Address(269) == Access::VehicleEntity + 0x100,
          "Changed generation/owner reused stale handle");
    hints.Put(Access::Vehicle + 0x10, std::uint64_t{64});
    Check(!hinted.Address(269), "Changed capacity retained out-of-range hint");
    hints.Put(Access::Vehicle + 0x10, std::uint64_t{128});
    hints.Put(Access::VehicleFlags + 12, std::uint32_t{});
    hints.Put(Access::VehicleFlags + 4, std::uint32_t{0x80000000u});
    hints.Put(Access::VehicleStorage + 63 * 8, Access::VehicleEntity + 0x100);
    Check(hinted.Address(269) == Access::VehicleEntity + 0x100, "Moved vehicle did not fall back from stale hint");
    hints.Put(Access::VehicleOuter, std::uintptr_t{});
    Check(!hinted.Address(269), "Replaced vehicle root retained hint permission");

    // A teleport job keeps identity across WAIT, never membership permission.
    Access streaming;
    pools::Backend teleported(streaming, Access::Base);
    Check(teleported.Address(268) == Access::VehicleEntity, "Teleport source vehicle identity unavailable");
    streaming.current = false;
    Check(!teleported.Address(268), "Address hint survived loss of WAIT admission");
    streaming.current = true;
    streaming.Put(Access::GuidFlags + 1, std::uint8_t{13});
    Check(!teleported.Address(268) && teleported.Address(269) == Access::VehicleEntity,
          "Streaming/WAIT reentry accepted a stale vehicle generation");
    streaming.Put(Access::VehicleOuter, std::uintptr_t{});
    Check(!teleported.Address(269), "Streaming root removal retained teleport target permission");
    streaming.Put(Access::VehicleOuter, Access::Vehicle);
    Check(teleported.Address(269) == Access::VehicleEntity, "Stable stream-in failed fresh membership resolution");

    Access changedOwner;
    pools::Backend checkedOwner(changedOwner, Access::Base);
    changedOwner.afterRead = [](Access &a, std::uintptr_t at, std::size_t) noexcept {
        if (at == Access::PedStorage + 0x800) a.Put(Access::GuidFlags, std::uint8_t{10});
    };
    Check(!checkedOwner.Address(9), "Generation changed during membership escaped final GUID view");
    Access changedRoot;
    pools::Backend checkedRoot(changedRoot, Access::Base);
    changedRoot.afterRead = [](Access &a, std::uintptr_t at, std::size_t) noexcept {
        if (at == Access::PedStorage + 0x800) a.Put(Access::Base + p::Guid, p::EncodedRoot{});
    };
    Check(!checkedRoot.Address(9), "GUID root changed during membership escaped final view");
    Access changedCapacity;
    pools::Backend checkedCapacity(changedCapacity, Access::Base);
    changedCapacity.afterRead = [](Access &a, std::uintptr_t at, std::size_t) noexcept {
        if (at == Access::PedStorage + 0x800) a.Put(Access::Ped + 0x18, std::uint32_t{3});
    };
    Check(!checkedCapacity.Address(9), "Category changed during membership escaped Same");
}
} // namespace
int main() {
    try {
        Run();
        std::cout << "Enhanced pools: four categories, handles, allocation, reserve, owner, lifetime and fault checks "
                     "passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
