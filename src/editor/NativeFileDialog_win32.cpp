#include <eg/editor/NativeFileDialog.hpp>

#include <windows.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <string>
#include <vector>

namespace eg::editor {

namespace {

// The public dialog API is UTF-8; the Win32 dialog API is UTF-16.
std::wstring Widen(const std::string_view text)
{
    if (text.empty())
        return {};
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                           static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0)
        return {};
    std::wstring wide(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(),
                        length);
    return wide;
}

} // namespace

std::optional<std::filesystem::path> OpenFileDialog(
    const std::uintptr_t ownerWindow, const std::string_view title,
    const std::span<const FileDialogFilter> filters)
{
    using Microsoft::WRL::ComPtr;
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog))))
        return std::nullopt;

    DWORD options = 0;
    if (FAILED(dialog->GetOptions(&options)) ||
        FAILED(dialog->SetOptions(options | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST |
                                  FOS_NOCHANGEDIR | FOS_FORCEFILESYSTEM)))
        return std::nullopt;

    const std::wstring dialogTitle = Widen(title);
    if (FAILED(dialog->SetTitle(dialogTitle.c_str())))
        return std::nullopt;

    std::vector<std::wstring> labels;
    std::vector<std::wstring> patterns;
    std::vector<COMDLG_FILTERSPEC> specifications;
    labels.reserve(filters.size());
    patterns.reserve(filters.size());
    specifications.reserve(filters.size());
    for (const FileDialogFilter& filter : filters) {
        labels.emplace_back(Widen(filter.label));
        patterns.emplace_back(Widen(filter.pattern));
    }
    for (std::size_t index = 0; index < filters.size(); ++index)
        specifications.push_back({labels[index].c_str(), patterns[index].c_str()});
    if (!specifications.empty() &&
        FAILED(dialog->SetFileTypes(static_cast<UINT>(specifications.size()), specifications.data())))
        return std::nullopt;

    if (FAILED(dialog->Show(reinterpret_cast<HWND>(ownerWindow))))
        return std::nullopt;

    ComPtr<IShellItem> result;
    if (FAILED(dialog->GetResult(&result)))
        return std::nullopt;
    PWSTR displayPath = nullptr;
    if (FAILED(result->GetDisplayName(SIGDN_FILESYSPATH, &displayPath)))
        return std::nullopt;
    const std::filesystem::path path(displayPath);
    CoTaskMemFree(displayPath);
    return path;
}

std::optional<std::filesystem::path> PickFolderDialog(const std::uintptr_t ownerWindow,
                                                      const std::string_view title)
{
    using Microsoft::WRL::ComPtr;
    ComPtr<IFileOpenDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog))))
        return std::nullopt;

    DWORD options = 0;
    if (FAILED(dialog->GetOptions(&options)) ||
        FAILED(dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_NOCHANGEDIR |
                                  FOS_FORCEFILESYSTEM)))
        return std::nullopt;

    const std::wstring dialogTitle = Widen(title);
    if (FAILED(dialog->SetTitle(dialogTitle.c_str())))
        return std::nullopt;

    if (FAILED(dialog->Show(reinterpret_cast<HWND>(ownerWindow))))
        return std::nullopt;

    ComPtr<IShellItem> result;
    if (FAILED(dialog->GetResult(&result)))
        return std::nullopt;
    PWSTR displayPath = nullptr;
    if (FAILED(result->GetDisplayName(SIGDN_FILESYSPATH, &displayPath)))
        return std::nullopt;
    const std::filesystem::path path(displayPath);
    CoTaskMemFree(displayPath);
    return path;
}

std::optional<std::filesystem::path> SaveFileDialog(
    const std::uintptr_t ownerWindow, const std::string_view title,
    const std::span<const FileDialogFilter> filters, const std::string_view defaultFileName)
{
    using Microsoft::WRL::ComPtr;
    ComPtr<IFileSaveDialog> dialog;
    if (FAILED(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&dialog))))
        return std::nullopt;

    DWORD options = 0;
    if (FAILED(dialog->GetOptions(&options)) ||
        FAILED(dialog->SetOptions(options | FOS_OVERWRITEPROMPT | FOS_NOCHANGEDIR |
                                  FOS_FORCEFILESYSTEM)))
        return std::nullopt;

    const std::wstring dialogTitle = Widen(title);
    if (FAILED(dialog->SetTitle(dialogTitle.c_str())))
        return std::nullopt;

    if (!defaultFileName.empty()) {
        const std::wstring name = Widen(defaultFileName);
        if (FAILED(dialog->SetFileName(name.c_str())))
            return std::nullopt;
    }

    std::vector<std::wstring> labels;
    std::vector<std::wstring> patterns;
    std::vector<COMDLG_FILTERSPEC> specifications;
    labels.reserve(filters.size());
    patterns.reserve(filters.size());
    specifications.reserve(filters.size());
    for (const FileDialogFilter& filter : filters) {
        labels.emplace_back(Widen(filter.label));
        patterns.emplace_back(Widen(filter.pattern));
    }
    for (std::size_t index = 0; index < filters.size(); ++index)
        specifications.push_back({labels[index].c_str(), patterns[index].c_str()});
    if (!specifications.empty() &&
        FAILED(dialog->SetFileTypes(static_cast<UINT>(specifications.size()), specifications.data())))
        return std::nullopt;

    if (FAILED(dialog->Show(reinterpret_cast<HWND>(ownerWindow))))
        return std::nullopt;

    ComPtr<IShellItem> result;
    if (FAILED(dialog->GetResult(&result)))
        return std::nullopt;
    PWSTR displayPath = nullptr;
    if (FAILED(result->GetDisplayName(SIGDN_FILESYSPATH, &displayPath)))
        return std::nullopt;
    const std::filesystem::path path(displayPath);
    CoTaskMemFree(displayPath);
    return path;
}

} // namespace eg::editor
