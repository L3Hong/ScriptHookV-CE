#pragma once
#include "PatternScanner.h"
#include "BuildFingerprint.h"
#include <string>
#include <unordered_map>
namespace scripthookv_ce::engine {
struct SignatureSpec {
    std::string name;
    Pattern pattern;
    std::size_t displacementOffset{};
    std::size_t instructionLength{};
    bool ripRelative{};
};
class SignatureDatabase {
  public:
    bool LoadFile(const std::wstring &path);
    bool Add(SignatureSpec spec);
    const SignatureSpec *Find(const std::string &name) const;

  private:
    std::unordered_map<std::string, SignatureSpec> m_entries;
};
} // namespace scripthookv_ce::engine
