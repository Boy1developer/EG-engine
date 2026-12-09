#pragma once

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace eg::editor {

class RecentScenes {
public:
    static constexpr std::size_t Capacity = 10;

    bool Load(const std::filesystem::path& storageFile)
    {
        m_paths.clear();
        std::ifstream input(storageFile);
        if (!input)
            return false;
        std::vector<std::string> savedPaths;
        std::string path;
        while (std::getline(input, path))
            savedPaths.push_back(path);
        for (auto entry = savedPaths.rbegin(); entry != savedPaths.rend(); ++entry)
            AddExisting(*entry);
        return input.eof();
    }

    bool Record(const std::filesystem::path& scenePath,
                const std::filesystem::path& storageFile)
    {
        if (!AddExisting(scenePath.string()))
            return false;
        std::error_code error;
        std::filesystem::create_directories(storageFile.parent_path(), error);
        if (error)
            return false;
        std::ofstream output(storageFile, std::ios::trunc);
        if (!output)
            return false;
        for (const std::string& path : m_paths)
            output << path << '\n';
        return static_cast<bool>(output);
    }

    const std::vector<std::string>& Paths() const { return m_paths; }

private:
    bool AddExisting(const std::string& rawPath)
    {
        const std::filesystem::path path = std::filesystem::path(rawPath).lexically_normal();
        std::error_code error;
        if (!std::filesystem::is_regular_file(path, error) || error)
            return false;
        const std::string normalized = path.string();
        m_paths.erase(std::remove(m_paths.begin(), m_paths.end(), normalized), m_paths.end());
        m_paths.insert(m_paths.begin(), normalized);
        if (m_paths.size() > Capacity)
            m_paths.resize(Capacity);
        return true;
    }

    std::vector<std::string> m_paths;
};

} // namespace eg::editor
