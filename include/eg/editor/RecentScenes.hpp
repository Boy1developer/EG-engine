#pragma once

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace eg::editor {

// Recent loose scenes (max ten), most recent first. Paths are stored as
// UTF-8 text in a per-user file so non-ASCII scene locations survive
// restarts. (The previous ANSI storage also crashed on saving to a path
// whose characters are not representable in the system code page:
// path.string() throws for such paths under MSVC.)
class RecentScenes {
public:
    static constexpr std::size_t Capacity = 10;

    bool Load(const std::filesystem::path& storageFile)
    {
        m_paths.clear();
        std::ifstream input(storageFile, std::ios::binary);
        if (!input)
            return false;
        std::vector<std::string> savedPaths;
        std::string line;
        while (std::getline(input, line)) {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (!line.empty())
                savedPaths.push_back(line);
        }
        for (auto entry = savedPaths.rbegin(); entry != savedPaths.rend(); ++entry)
            AddExisting(Utf8Path(*entry));
        return input.eof();
    }

    bool Record(const std::filesystem::path& scenePath,
                const std::filesystem::path& storageFile)
    {
        if (!AddExisting(scenePath))
            return false;
        std::error_code error;
        std::filesystem::create_directories(storageFile.parent_path(), error);
        if (error)
            return false;
        std::ofstream output(storageFile, std::ios::binary | std::ios::trunc);
        if (!output)
            return false;
        for (const std::string& path : m_paths)
            output << path << '\n';
        return static_cast<bool>(output);
    }

    const std::vector<std::string>& Paths() const { return m_paths; }

private:
    static std::string PathToUtf8(const std::filesystem::path& path)
    {
        const std::u8string text = path.generic_u8string();
        return {reinterpret_cast<const char*>(text.data()), text.size()};
    }

    static std::filesystem::path Utf8Path(const std::string& text)
    {
        const auto* begin = reinterpret_cast<const char8_t*>(text.data());
        return std::filesystem::path(std::u8string(begin, begin + text.size()));
    }

    bool AddExisting(const std::filesystem::path& candidate)
    {
        const std::filesystem::path path = candidate.lexically_normal();
        std::error_code error;
        if (!std::filesystem::is_regular_file(path, error) || error)
            return false;
        const std::string normalized = PathToUtf8(path);
        m_paths.erase(std::remove(m_paths.begin(), m_paths.end(), normalized), m_paths.end());
        m_paths.insert(m_paths.begin(), normalized);
        if (m_paths.size() > Capacity)
            m_paths.resize(Capacity);
        return true;
    }

    std::vector<std::string> m_paths;
};

} // namespace eg::editor
