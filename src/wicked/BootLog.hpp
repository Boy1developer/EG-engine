#pragma once

#include <filesystem>

namespace eg::wicked {

// Breadcrumb log written next to the executable. A crash inside a graphics driver kills the
// process before the regular engine log can be flushed, so every startup step is appended to
// disk as it happens and the last line tells us where the process died.
void BootLogOpen(const std::filesystem::path& path);
void BootLog(const char* message);

// Registers a process-wide handler that writes the exception code, the faulting address and the
// module that address belongs to (for example igvk64.dll) before the process is terminated.
void BootLogInstallCrashHandler();

}  // namespace eg::wicked
