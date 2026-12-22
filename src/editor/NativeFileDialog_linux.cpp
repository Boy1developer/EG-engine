// Linux file dialogs through GTK 3 when it is available at build time
// (EG_ENGINE_HAS_GTK). Without GTK the editor still links and runs; every
// dialog then reports "cancelled". wchar_t is UTF-32 on Linux, so all strings
// are converted to UTF-8 for GTK.
#include <eg/editor/NativeFileDialog.hpp>

#include <eg/editor/StartupDiagnostics.hpp>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#ifdef EG_ENGINE_HAS_GTK
#include <gtk/gtk.h>
#endif

namespace eg::editor {

#ifdef EG_ENGINE_HAS_GTK
namespace {

bool EnsureGtk()
{
    static const bool ready = gtk_init_check(nullptr, nullptr) == TRUE;
    return ready;
}

void AddFilters(GtkFileChooser* chooser, const std::span<const FileDialogFilter> filters)
{
    for (const FileDialogFilter& filter : filters) {
        GtkFileFilter* gtkFilter = gtk_file_filter_new();
        const std::string label = WideToUtf8(filter.label);
        gtk_file_filter_set_name(gtkFilter, label.c_str());
        // The patterns use the Windows style ("*.png;*.jpg"): split on ';'.
        const std::string patterns = WideToUtf8(filter.pattern);
        std::size_t start = 0;
        while (start < patterns.size()) {
            const std::size_t separator = patterns.find(';', start);
            const std::string pattern = patterns.substr(
                start, separator == std::string::npos ? std::string::npos : separator - start);
            if (!pattern.empty())
                gtk_file_filter_add_pattern(gtkFilter, pattern.c_str());
            if (separator == std::string::npos)
                break;
            start = separator + 1;
        }
        gtk_file_chooser_add_filter(chooser, gtkFilter);
    }
}

std::optional<std::filesystem::path> RunChooser(const GtkFileChooserAction action,
                                               const std::wstring_view title,
                                               const std::span<const FileDialogFilter> filters,
                                               const std::wstring_view defaultName)
{
    if (!EnsureGtk())
        return std::nullopt;
    const std::string titleUtf8 = WideToUtf8(title);
    GtkFileChooserNative* dialog = gtk_file_chooser_native_new(
        titleUtf8.c_str(), nullptr, action,
        action == GTK_FILE_CHOOSER_ACTION_SAVE ? "_Save" : "_Open", "_Cancel");
    if (dialog == nullptr)
        return std::nullopt;
    GtkFileChooser* chooser = GTK_FILE_CHOOSER(dialog);
    AddFilters(chooser, filters);
    if (!defaultName.empty()) {
        const std::string name = WideToUtf8(defaultName);
        gtk_file_chooser_set_current_name(chooser, name.c_str());
    }
    std::optional<std::filesystem::path> result;
    if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        char* filename = gtk_file_chooser_get_filename(chooser);
        if (filename != nullptr) {
            result = std::filesystem::path(filename);
            g_free(filename);
        }
    }
    g_object_unref(dialog);
    return result;
}

} // namespace
#endif

std::optional<std::filesystem::path> OpenFileDialog(std::uintptr_t,
                                                    const std::wstring_view title,
                                                    const std::span<const FileDialogFilter> filters)
{
#ifdef EG_ENGINE_HAS_GTK
    return RunChooser(GTK_FILE_CHOOSER_ACTION_OPEN, title, filters, {});
#else
    (void)title;
    (void)filters;
    return std::nullopt;
#endif
}

std::optional<std::filesystem::path> PickFolderDialog(std::uintptr_t,
                                                      const std::wstring_view title)
{
#ifdef EG_ENGINE_HAS_GTK
    return RunChooser(GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER, title, {}, {});
#else
    (void)title;
    return std::nullopt;
#endif
}

std::optional<std::filesystem::path> SaveFileDialog(std::uintptr_t,
                                                    const std::wstring_view title,
                                                    const std::span<const FileDialogFilter> filters,
                                                    const std::wstring_view defaultFileName)
{
#ifdef EG_ENGINE_HAS_GTK
    return RunChooser(GTK_FILE_CHOOSER_ACTION_SAVE, title, filters, defaultFileName);
#else
    (void)title;
    (void)filters;
    (void)defaultFileName;
    return std::nullopt;
#endif
}

void ShowErrorMessageBox(const std::wstring_view title, const std::wstring_view message)
{
#ifdef EG_ENGINE_HAS_GTK
    if (!EnsureGtk())
        return;
    GtkWidget* dialog = gtk_message_dialog_new(
        nullptr, GTK_DIALOG_MODAL, GTK_MESSAGE_ERROR, GTK_BUTTONS_OK, "%s",
        WideToUtf8(message).c_str());
    const std::string titleUtf8 = WideToUtf8(title);
    gtk_window_set_title(GTK_WINDOW(dialog), titleUtf8.c_str());
    gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
#else
    (void)title;
    (void)message;
#endif
}

} // namespace eg::editor
