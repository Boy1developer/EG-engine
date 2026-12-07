#pragma once

#include <eg/engine/Scene.hpp>

#include <cstdint>

namespace eg::editor {

class EditorPanels {
public:
    void Draw(Scene& scene);
    std::uint64_t SelectedObjectId() const { return m_selectedObjectId; }

private:
    void DrawObjectList(Scene& scene);
    void DrawViewport();
    void DrawProperties(Scene& scene);

    std::uint64_t m_selectedObjectId = 0;
};

} // namespace eg::editor
