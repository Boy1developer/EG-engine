#include <eg/editor/NativeFileDialog.hpp>

#include <nfd.h>

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace eg::editor {
namespace {

// NFD needs Init/Quit around its use; the dialogs are modal and rare, so a
// per-call session is the simplest correct lifetime.
class NfdSession {
public:
    NfdSession() : m_initialized(NFD_Init() == NFD_OKAY) {}
    ~NfdSession()
    {
        if (m_initialized)
            NFD_Quit();
    }
    NfdSession(const NfdSession&) = delete;
    NfdSession& operator=(const NfdSession&) = delete;
    bool Initialized() const { return m_initialized; }

private:
    bool m_initialized = false;
};

// "*.png;*.jpg" (the editor's glob syntax) -> "png,jpg" (NFD's extension
// list without dots).
std::string ToNfdSpec(const std::string_view pattern)
{
    std::string spec;
    std::size_t start = 0;
    while (start < pattern.size()) {
        const std::size_t end = pattern.find(';', start);
        std::string token(pattern.substr(
            start, end == std::string_view::npos ? std::string_view::npos : end - start));
        if (token.rfind("*.", 0) == 0)
            token.erase(0, 2);
        else if (!token.empty() && token.front() == '*')
            token.erase(0, 1);
        if (!token.empty()) {
            if (!spec.empty())
                spec += ',';
            spec += token;
        }
        if (end == std::string_view::npos)
            break;
        start = end + 1;
    }
    return spec;
}

// NFD keeps pointers into the filter labels/specs while the dialog runs, so
// the strings must outlive the dialog call.
struct NfdFilters {
    std::vector<std::string> labels;
    std::vector<std::string> specs;
    std::vector<nfdu8filteritem_t> items;
};

NfdFilters BuildFilters(const std::span<const FileDialogFilter> filters)
{
    NfdFilters result;
    result.labels.reserve(filters.size());
    result.specs.reserve(filters.size());
    result.items.reserve(filters.size());
    for (const FileDialogFilter& filter : filters) {
        result.labels.emplace_back(filter.label);
        result.specs.push_back(ToNfdSpec(filter.pattern));
    }
    for (std::size_t index = 0; index < filters.size(); ++index) {
        result.items.push_back(
            {result.labels[index].c_str(), result.specs[index].c_str()});
    }
    return result;
}

std::optional<std::filesystem::path> TakePath(nfdu8char_t* path)
{
    if (path == nullptr)
        return std::nullopt;
    const std::filesystem::path result(path);
    NFD_FreePathU8(path);
    return result;
}

} // namespace

std::optional<std::filesystem::path> OpenFileDialog(
    const std::uintptr_t ownerWindow, const std::string_view title,
    const std::span<const FileDialogFilter> filters)
{
    // GTK dialogs are not owned by the editor window, and NFD has no title.
    (void)ownerWindow;
    (void)title;
    NfdSession session;
    if (!session.Initialized())
        return std::nullopt;
    const NfdFilters built = BuildFilters(filters);
    nfdu8char_t* path = nullptr;
    if (NFD_OpenDialogU8(&path, built.items.data(),
                        static_cast<nfdfiltersize_t>(built.items.size()),
                        nullptr) != NFD_OKAY)
        return std::nullopt;
    return TakePath(path);
}

std::optional<std::filesystem::path> PickFolderDialog(const std::uintptr_t ownerWindow,
                                                      const std::string_view title)
{
    (void)ownerWindow;
    (void)title;
    NfdSession session;
    if (!session.Initialized())
        return std::nullopt;
    nfdu8char_t* path = nullptr;
    if (NFD_PickFolderU8(&path, nullptr) != NFD_OKAY)
        return std::nullopt;
    return TakePath(path);
}

std::optional<std::filesystem::path> SaveFileDialog(
    const std::uintptr_t ownerWindow, const std::string_view title,
    const std::span<const FileDialogFilter> filters,
    const std::string_view defaultFileName)
{
    (void)ownerWindow;
    (void)title;
    NfdSession session;
    if (!session.Initialized())
        return std::nullopt;
    const NfdFilters built = BuildFilters(filters);
    const std::string defaultName(defaultFileName);
    nfdu8char_t* path = nullptr;
    if (NFD_SaveDialogU8(&path, built.items.data(),
                         static_cast<nfdfiltersize_t>(built.items.size()), nullptr,
                         defaultName.empty() ? nullptr : defaultName.c_str()) != NFD_OKAY)
        return std::nullopt;
    return TakePath(path);
}

} // namespace eg::editor
