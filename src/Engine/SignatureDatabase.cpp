#include "SignatureDatabase.h"
#include <fstream>
#include <regex>
namespace scripthookv_ce::engine {
bool SignatureDatabase::Add(SignatureSpec s) {
    return m_entries.emplace(s.name, std::move(s)).second;
}
const SignatureSpec *SignatureDatabase::Find(const std::string &n) const {
    auto i = m_entries.find(n);
    return i == m_entries.end() ? nullptr : &i->second;
}
bool SignatureDatabase::LoadFile(const std::wstring &path) {
    std::ifstream f(path);
    if (!f)
        return false;
    std::string text((std::istreambuf_iterator<char>(f)), {});
    std::regex r(R"json("name"\s*:\s*"([^"]+)"\s*,\s*"pattern"\s*:\s*"([^"]+)")json");
    for (std::sregex_iterator i(text.begin(), text.end(), r), e; i != e; ++i)
        Add({(*i)[1].str(), ParsePattern((*i)[2].str().c_str()), 0, 0, false});
    return !m_entries.empty();
}
} // namespace scripthookv_ce::engine
