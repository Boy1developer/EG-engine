// Temporary Linux file dialogs: the editor links against these symbols but
// the real GTK/portal dialog arrives in the platform-behaviors step of the
// Linux port (L8 in the plan). Every call reports "cancelled" until then.
#include <eg/editor/NativeFileDialog.hpp>

namespace eg::editor {

std::optional<std::filesystem::path> OpenFileDialog(std::uintptr_t, std::wstring_view,
                                                    std::span<const FileDialogFilter>)
{
    return std::nullopt;
}

std::optional<std::filesystem::path> PickFolderDialog(std::uintptr_t, std::wstring_view)
{
    return std::nullopt;
}

std::optional<std::filesystem::path> SaveFileDialog(std::uintptr_t, std::wstring_view,
                                                    std::span<const FileDialogFilter>,
                                                    std::wstring_view)
{
    return std::nullopt;
}

} // namespace eg::editor
