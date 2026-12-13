#pragma once
#include <filesystem>
#include <algorithm>
#include <cwctype>
#include <vector>
namespace scripthookv_ce::runtime {
inline std::wstring FoldAsiName(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), [](wchar_t c) { return std::towlower(c); });
    return value;
}
inline void SortAsiPaths(std::vector<std::filesystem::path> &paths) {
    std::sort(paths.begin(), paths.end(), [](const auto &a, const auto &b) {
        const auto left = FoldAsiName(a.filename().wstring()), right = FoldAsiName(b.filename().wstring());
        return left == right ? a.native() < b.native() : left < right;
    });
}
// One selection, including on case-sensitive Windows directories. Prefer the
// canonical spelling; never merge differently cased sibling directories.
inline std::filesystem::path SelectAsiDirectory(const std::vector<std::filesystem::path> &candidates) {
    auto paths = candidates;
    std::sort(paths.begin(), paths.end(), [](const auto &a, const auto &b) {
        if ((a.filename() == L"ASI") != (b.filename() == L"ASI"))
            return a.filename() == L"ASI";
        return a.native() < b.native();
    });
    for (const auto &path : paths)
        if (FoldAsiName(path.filename().wstring()) == L"asi")
            return path;
    return {};
}
class AsiDiscovery {
  public:
    enum class State {
        Pending,
        Discovering,
        Missing,
        Empty,
        Ready,
        Failed
    };
    State Status() const noexcept {
        return state_;
    }
    const std::filesystem::path &RootDirectory() const noexcept {
        return root_;
    }
    const std::filesystem::path &Directory() const noexcept {
        return directory_;
    }
    std::size_t Duplicates() const noexcept {
        return duplicates_;
    }
    template <class Load> bool Attempt(const std::filesystem::path &executable, Load &&load) noexcept {
        if (state_ != State::Pending)
            return false;
        state_ = State::Discovering; // Claim before any filesystem operation or callback.
        try {
            if (executable.empty() || !executable.is_absolute()) {
                state_ = State::Failed;
                return true;
            }
            root_ = executable.parent_path();
            std::error_code error;
            std::vector<std::filesystem::path> directories;
            std::vector<std::filesystem::path> paths, extra;
            std::filesystem::directory_iterator it(root_, error), end;
            if (error) {
                state_ = State::Failed;
                return true;
            }
            for (; it != end; it.increment(error)) {
                if (error) {
                    state_ = State::Failed;
                    return true;
                }
                if (FoldAsiName(it->path().filename().wstring()) == L"asi") {
                    const bool isDirectory = it->is_directory(error);
                    if (error) {
                        state_ = State::Failed;
                        return true;
                    }
                    if (isDirectory)
                        directories.push_back(it->path());
                }
                if (FoldAsiName(it->path().extension().wstring()) != L".asi")
                    continue;
                const bool file = it->is_regular_file(error);
                if (error) {
                    state_ = State::Failed;
                    return true;
                }
                if (file)
                    paths.push_back(it->path());
            }
            if (error) {
                state_ = State::Failed;
                return true;
            }
            directory_ = SelectAsiDirectory(directories);
            if (!directory_.empty()) {
                it = std::filesystem::directory_iterator(directory_, error);
                if (error) {
                    state_ = State::Failed;
                    return true;
                }
                for (; it != end; it.increment(error)) {
                    if (error) {
                        state_ = State::Failed;
                        return true;
                    }
                    if (FoldAsiName(it->path().extension().wstring()) != L".asi")
                        continue;
                    const bool file = it->is_regular_file(error);
                    if (error) {
                        state_ = State::Failed;
                        return true;
                    }
                    if (file)
                        extra.push_back(it->path());
                }
            }
            if (error) {
                state_ = State::Failed;
                return true;
            }
            SortAsiPaths(paths);
            SortAsiPaths(extra);
            paths.insert(paths.end(), extra.begin(), extra.end());
            std::vector<std::filesystem::path> selected;
            for (const auto &path : paths) {
                const auto name = FoldAsiName(path.filename().wstring());
                bool duplicate = false;
                for (const auto &previous : selected) {
                    // Root entries precede ASI entries. Also suppress aliases of
                    // one physical file so it cannot acquire two load records.
                    if (name == FoldAsiName(previous.filename().wstring()) ||
                        std::filesystem::equivalent(path, previous, error)) {
                        duplicate = true;
                        break;
                    }
                    if (error) {
                        state_ = State::Failed;
                        return true;
                    }
                }
                if (error) {
                    state_ = State::Failed;
                    return true;
                }
                if (duplicate)
                    ++duplicates_;
                else
                    selected.push_back(path);
            }
            if (selected.empty()) {
                state_ = State::Empty;
                return true;
            }
            // Finish both scans and duplicate checks before any plugin DllMain.
            state_ = load(selected) ? State::Ready : State::Failed;
        } catch (...) {
            state_ = State::Failed;
        }
        return true;
    }

  private:
    State state_{State::Pending};
    std::filesystem::path root_, directory_;
    std::size_t duplicates_{};
};
} // namespace scripthookv_ce::runtime
