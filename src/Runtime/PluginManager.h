#pragma once
#include <windows.h>
#include <vector>
#include <mutex>
#include <filesystem>
namespace scripthookv_ce::runtime {
class PluginManager {
  public:
    static PluginManager &Instance();
    bool LoadPaths(const std::vector<std::filesystem::path> &paths);
    void UnloadAll();

  private:
    std::mutex m_mutex;
    std::vector<HMODULE> m_modules, m_productionPinned;
    DWORD m_owner{};
};
} // namespace scripthookv_ce::runtime
