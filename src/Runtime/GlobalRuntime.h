#pragma once
#include <cstdint>
#include <atomic>
namespace scripthookv_ce::runtime {
class GlobalRuntime {
  public:
    static GlobalRuntime &Instance();
    void SetResolver(std::uint64_t *(*r)(std::int32_t));
    std::uint64_t *Resolve(std::int32_t) const noexcept;

  private:
    std::atomic<std::uint64_t *(*)(std::int32_t)> m_resolver{};
};
} // namespace scripthookv_ce::runtime
