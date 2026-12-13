#include "Graphics/GraphicsRuntime.h"
#include <dxgi.h>
#include <iostream>
#include <stdexcept>
#include <vector>
using namespace scripthookv_ce::graphics;
namespace {
Runtime *active{};
std::vector<int> calls;
bool retireSecond{}, addThird{};
unsigned checks{};
void Check(bool ok, const char *message) {
    ++checks;
    if (!ok)
        throw std::runtime_error(message);
}
bool Admit(void *) noexcept { return true; }
void Second(void *) { calls.push_back(2); }
void Third(void *) { calls.push_back(3); }
void First(void *) {
    calls.push_back(1);
    if (retireSecond) {
        retireSecond = false;
        Check(active->RequestUnregister(Second), "Retirement during dispatch refused");
    }
    if (addThird) {
        addThird = false;
        Check(active->Register(Third), "Registration during unlocked callback refused");
    }
}
void Fault(void *) { throw std::runtime_error("Contained plugin failure"); }
} // namespace
int main() {
    try {
        int chain{};
        Runtime runtime({Admit, nullptr});
        active = &runtime;
        bool allowed = true;
        Check(runtime.ConfigurePresentAdmission(
                  {[](void *p) noexcept { return *static_cast<bool *>(p); }, &allowed}), "Configure admission");
        runtime.EnablePresent(true);
        Check(runtime.Work(0) == Runtime::FrameWork::Idle, "Empty runtime is not idle");
        Check(runtime.Register(First) && runtime.Register(Second), "Register ordered callbacks");
        Check(runtime.Work(0) == Runtime::FrameWork::CallbacksOnly, "Callback-only frame incorrectly idle");
        Check(runtime.Dispatch(&chain, 0) && calls == std::vector<int>{1, 2}, "Registration order changed");
        calls.clear();
        retireSecond = addThird = true;
        Check(runtime.Dispatch(&chain, 0) && calls == std::vector<int>{1},
              "Retired or newly published callback entered current dispatch");
        calls.clear();
        Check(runtime.Dispatch(&chain, 0) && calls == std::vector<int>{1, 3},
              "Pending callback was lost or retirement ignored");
        Check(runtime.RequestUnregister(First) && runtime.RequestUnregister(Third), "Retire all callbacks");
        Check(runtime.Work(0) == Runtime::FrameWork::Idle, "Retired callbacks prevent idle");
        calls.clear();
        Check(runtime.Register(Second) && runtime.Register(First), "Re-register after retired entries");
        Check(runtime.Dispatch(&chain, 0) && calls == std::vector<int>{2, 1}, "Reused slots changed ticket order");
        calls.clear();
        Check(!runtime.Dispatch(&chain, DXGI_PRESENT_TEST) && calls.empty(), "TEST Present invoked plugin");
        allowed = false;
        Check(!runtime.Dispatch(&chain, 0) && calls.empty(), "Closed admission invoked callback");
        allowed = true;
        Check(runtime.Dispatch(&chain, 0) && calls == std::vector<int>{2, 1}, "Reopened admission failed");
        Check(runtime.Register(Fault), "Register failing callback");
        Check(!runtime.Dispatch(&chain, 0), "Fault was not contained");
        calls.clear();
        Check(runtime.Dispatch(&chain, 0) && calls.empty(), "Quarantined module callback ran again");
        Check(runtime.Work(0) == Runtime::FrameWork::Idle, "Quarantined registration kept GPU work required");
        runtime.RequestStop();
        Check(runtime.Work(0) == Runtime::FrameWork::Blocked, "Stop request was ignored");
        Check(runtime.Shutdown(), "Callback owner drain failed");
        std::cout << checks << " callback lifecycle, admission, publication and idle checks passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
