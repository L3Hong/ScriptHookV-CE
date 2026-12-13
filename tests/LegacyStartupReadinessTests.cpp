#include "Runtime/StoryGate3889.h"
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
using namespace scripthookv_ce::runtime::story3889;
using State = StartupReadiness::State;
void Check(bool ok, const char *message) { if (!ok) throw std::runtime_error(message); }
struct Image {
    static constexpr std::uintptr_t Base = 0x10000000;
    struct Probe { std::uintptr_t rva; std::vector<unsigned char> bytes; };
    std::vector<Probe> probes;
    bool readable{true}; int corrupt{-1}; unsigned reads{};
    Image() {
        using namespace scripthookv_ce::game::legacy3889;
        const auto add = [&](auto rva, const auto &bytes) { probes.push_back({rva,{std::begin(bytes),std::end(bytes)}}); };
        add(ProgressProbe,Evidence_progress); add(ActiveProbe,Evidence_active);
        add(StartedProbe,Evidence_started); add(LoadingProbe,Evidence_loading);
        add(ActiveCompare,Evidence_activeCompare); add(StartedCompare,Evidence_startedCompare);
    }
    static bool Read(void *raw, std::uintptr_t address, void *out, std::size_t size) {
        auto &self = *static_cast<Image *>(raw); ++self.reads;
        if (!self.readable) return false;
        for (std::size_t i=0; i<self.probes.size(); ++i) {
            const auto &p=self.probes[i];
            if (address==Base+p.rva && size==p.bytes.size()) {
                std::memcpy(out,p.bytes.data(),size);
                if (self.corrupt==static_cast<int>(i)) static_cast<unsigned char *>(out)[0]^=1;
                return true;
            }
        }
        return false;
    }
    InstructionEvidence Inspect() { return InspectInstructionEvidence({Read,this},Base); }
};
void UnreadableThenValid() {
    Image image; image.readable=false; StartupReadiness ready(true,100);
    const auto probe=[&]() noexcept { return image.Inspect(); };
    Check(ready.Poll(100,probe)==State::Waiting && ready.LastEvidence()==InstructionEvidence::Unreadable,
          "Unreadable instructions became a permanent configuration failure");
    const auto reads=image.reads;image.readable=true;
    Check(ready.Poll(349,probe)==State::Waiting && image.reads==reads,"Retry pacing ignored");
    Check(ready.Poll(350,probe)==State::Verified,"Delayed readable evidence not admitted");
}
void EveryProbeThenLatch() {
    for (int bad=0;bad<6;++bad) {
        Image image; image.corrupt=bad; StartupReadiness ready(true,0);
        const auto probe=[&]() noexcept { return image.Inspect(); };
        Check(ready.Poll(0,probe)==State::Waiting && ready.LastEvidence()==InstructionEvidence::CodeMismatch,
              "A required instruction probe was bypassed");
        image.corrupt=-1;
        Check(ready.Poll(250,probe)==State::Verified,"CodeMismatch did not recover to valid admission");
        const auto reads=image.reads;image.readable=false;
        for (unsigned tick=0;tick<10000;++tick)
            Check(ready.Poll(500+tick*250ULL,probe)==State::Verified,"Accepted startup evidence was not latched");
        Check(image.reads==reads,"Instruction verification repeated after admission");
    }
}
void DelayedAdmissionAndPermanentFailure() {
    for (const auto failure:{InstructionEvidence::Unreadable,InstructionEvidence::CodeMismatch}) {
        StartupReadiness ready(true,0);unsigned attempts{};
        auto current=failure;
        const auto probe=[&]() noexcept {++attempts;return current;};
        for (std::uint64_t now=0;now<StartupReadiness::TimeoutMs;now+=250)
            Check(ready.Poll(now,probe)==State::Waiting,"Unverified startup was admitted");
        Check(attempts==480,"Startup retries not bounded/paced");
        Check(ready.Poll(120000,probe)==State::TimedOut && ready.LastEvidence()==failure,
              "Permanent evidence failure not distinguished at deadline");
        current=InstructionEvidence::Verified;
        Check(ready.Poll(120250,probe)==State::TimedOut && attempts==480,
              "Expired startup retried or admitted");
    }
    StartupReadiness delayed(true,0);unsigned calls{};
    const auto probe=[&]() noexcept {return ++calls<4?InstructionEvidence::CodeMismatch:InstructionEvidence::Verified;};
    Check(delayed.Poll(0,probe)==State::Waiting && delayed.Poll(250,probe)==State::Waiting &&
          delayed.Poll(500,probe)==State::Waiting && delayed.Poll(750,probe)==State::Verified,
          "Successful delayed startup admission failed");
    StartupReadiness unsupported(false,0);unsigned illegal{};
    Check(unsupported.Poll(0,[&]() noexcept {++illegal;return InstructionEvidence::Verified;})==
              State::UnsupportedConfiguration && !illegal,"Unsupported configuration entered readiness retries");
}
void EnhancedDoesNotEnterLegacyReadiness() {
    using namespace scripthookv_ce; using namespace game;
    const BuildInfo enhanced{Enhanced1158Profile.family,Enhanced1158Profile.build,Enhanced1158Profile.imageSize,
        Enhanced1158Profile.timestamp,Enhanced1158Profile.fingerprint,true};
    Check(Enhanced1158Profile.Matches(enhanced) && !Legacy3889Profile.Matches(enhanced),
          "Accepted Enhanced build entered the Legacy-only startup wait");
    auto unknown=enhanced;unknown.sha256[0]^=1;
    Check(!FindBuildProfile(unknown),"Unknown executable escaped immutable verification");
}
}
int main() {
    try {
        UnreadableThenValid(); EveryProbeThenLatch(); DelayedAdmissionAndPermanentFailure();
        EnhancedDoesNotEnterLegacyReadiness();
        std::cout<<"Legacy startup unreadable/mismatch/delayed/permanent/latch/pacing/Enhanced regressions passed\n";
        return 0;
    } catch(const std::exception &e) {std::cerr<<e.what()<<'\n';return 1;}
}
