#pragma once

#include <eg/editor/IUiBackend.hpp>

namespace eg::editor {

// Headless ImGui integration: no platform backend and no draw-data consumer.
// It keeps ImGui's frame pairing valid so the editor UI code runs unchanged
// with a renderer that does not own ImGui (NullRenderer, GPU-less CI).
class NullUiBackend final : public IUiBackend {
public:
    bool Initialize(void* backendWindow, std::string& error) override;
    void NewFrame(const UiFrameInput& input) override;
    void Render() override;
    void Shutdown() override;
};

} // namespace eg::editor
