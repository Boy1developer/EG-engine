#include <eg/editor/EditorApp.hpp>

#include <eg/engine/MouseCode.hpp>

#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <thread>

namespace eg::editor {

void ApplyEditorTheme()
{
    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 0.0F;
    style.ChildRounding = 12.0F;
    style.FrameRounding = 7.0F;
    style.PopupRounding = 8.0F;
    style.ScrollbarRounding = 8.0F;
    style.GrabRounding = 6.0F;
    style.WindowBorderSize = 0.0F;
    style.ChildBorderSize = 2.0F;
    style.FrameBorderSize = 0.0F;
    style.WindowPadding = ImVec2(9.0F, 8.0F);
    style.FramePadding = ImVec2(9.0F, 6.0F);
    style.ItemSpacing = ImVec2(7.0F, 6.0F);
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0.018F, 0.045F, 0.085F, 1.0F);
    style.Colors[ImGuiCol_ChildBg] = ImVec4(0.025F, 0.075F, 0.135F, 1.0F);
    style.Colors[ImGuiCol_PopupBg] = ImVec4(0.035F, 0.085F, 0.15F, 0.98F);
    style.Colors[ImGuiCol_Border] = ImVec4(0.02F, 0.43F, 0.88F, 0.95F);
    style.Colors[ImGuiCol_FrameBg] = ImVec4(0.055F, 0.14F, 0.24F, 1.0F);
    style.Colors[ImGuiCol_FrameBgHovered] = ImVec4(0.07F, 0.28F, 0.48F, 1.0F);
    style.Colors[ImGuiCol_FrameBgActive] = ImVec4(0.02F, 0.38F, 0.68F, 1.0F);
    style.Colors[ImGuiCol_TitleBg] = ImVec4(0.018F, 0.045F, 0.085F, 1.0F);
    style.Colors[ImGuiCol_TitleBgActive] = ImVec4(0.025F, 0.09F, 0.17F, 1.0F);
    style.Colors[ImGuiCol_Button] = ImVec4(0.035F, 0.24F, 0.42F, 1.0F);
    style.Colors[ImGuiCol_ButtonHovered] = ImVec4(0.02F, 0.48F, 0.82F, 1.0F);
    style.Colors[ImGuiCol_ButtonActive] = ImVec4(0.0F, 0.34F, 0.64F, 1.0F);
    style.Colors[ImGuiCol_Header] = ImVec4(0.025F, 0.26F, 0.46F, 0.8F);
    style.Colors[ImGuiCol_HeaderHovered] = ImVec4(0.02F, 0.43F, 0.72F, 0.9F);
    style.Colors[ImGuiCol_HeaderActive] = ImVec4(0.02F, 0.36F, 0.64F, 1.0F);
    style.Colors[ImGuiCol_CheckMark] = ImVec4(0.10F, 0.68F, 1.0F, 1.0F);
    style.Colors[ImGuiCol_SliderGrab] = ImVec4(0.05F, 0.52F, 0.9F, 1.0F);
    style.Colors[ImGuiCol_SliderGrabActive] = ImVec4(0.2F, 0.72F, 1.0F, 1.0F);
    style.Colors[ImGuiCol_Separator] = ImVec4(0.08F, 0.27F, 0.43F, 0.8F);
    style.Colors[ImGuiCol_SeparatorHovered] = ImVec4(0.04F, 0.54F, 0.88F, 1.0F);
    style.Colors[ImGuiCol_ResizeGrip] = ImVec4(0.04F, 0.43F, 0.76F, 0.4F);
    style.Colors[ImGuiCol_ResizeGripHovered] = ImVec4(0.04F, 0.58F, 0.95F, 0.8F);
    style.Colors[ImGuiCol_ResizeGripActive] = ImVec4(0.1F, 0.68F, 1.0F, 1.0F);
    style.Colors[ImGuiCol_Text] = ImVec4(0.9F, 0.95F, 1.0F, 1.0F);
    style.Colors[ImGuiCol_TextDisabled] = ImVec4(0.48F, 0.61F, 0.72F, 1.0F);
}

void EditorApp::BeginFrame(const EditorFrameInput& input)
{
    m_panels.AddRawMouseDelta(
        (std::clamp)(input.rawMouseDeltaX, -eg::kMaxMouseDeltaPerFrame,
                     eg::kMaxMouseDeltaPerFrame),
        (std::clamp)(input.rawMouseDeltaY, -eg::kMaxMouseDeltaPerFrame,
                     eg::kMaxMouseDeltaPerFrame));
    m_panels.SetMouseDebugCounters(input.rawEvents, input.rawBatches, input.cursorCalls);
}

void EditorApp::ProcessActions(const std::uintptr_t ownerWindow,
                               eg::render::IRenderer& renderer)
{
    m_panels.ProcessPendingActions(ownerWindow, m_scene, renderer);
}

void EditorApp::DrawUi(eg::render::IRenderer& renderer)
{
    m_panels.Draw(m_scene, m_viewport, renderer);
}

eg::CursorMode EditorApp::WantedCursorMode() const
{
    return m_panels.WantedCursorMode();
}

bool EditorApp::HasPendingFileDialog() const
{
    return m_panels.HasPendingFileDialog();
}

int RunEditorLoop(eg::platform::IPlatform& platform, eg::render::IRenderer& renderer,
                  eg::render::IUiBackend& ui, const EditorRunOptions& options,
                  const std::function<void()>& platformUiFrame)
{
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    platform.GetFramebufferSize(width, height);
    if (options.benchMode)
        return RunBench(options.benchOptions, renderer, &ui, width, height);

    ApplyEditorTheme();
    ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;

    EditorApp app;
    int renderedFrames = 0;
    while (!platform.ShouldClose()) {
        platform.PumpEvents();
        const eg::platform::PlatformEvents& events = platform.Events();
        if (events.minimized) {
            std::this_thread::sleep_for(std::chrono::milliseconds(16));
            continue;
        }

        if (platformUiFrame)
            platformUiFrame();
        EditorFrameInput input;
        input.rawMouseDeltaX = static_cast<float>(events.rawDeltaX);
        input.rawMouseDeltaY = static_cast<float>(events.rawDeltaY);
        input.rawEvents = static_cast<std::uint64_t>(events.keyEvents) +
                          events.mouseButtonEvents;
        app.BeginFrame(input);

        // File dialogs are modal; run queued actions between completed ImGui
        // frames. The cursor is released before a dialog so it is usable there.
        if (app.HasPendingFileDialog())
            platform.SetCursorMode(eg::CursorMode::Normal);
        app.ProcessActions(reinterpret_cast<std::uintptr_t>(platform.Handle().window),
                           renderer);
        renderer.BeginFrame();
        ui.NewUiFrame(events.framebufferWidth, events.framebufferHeight);
        app.DrawUi(renderer);
        ui.RenderUi();
        if (app.Panels().ConsumeWindowTitleChanged())
            platform.SetWindowTitle(app.Panels().WindowTitle());
        platform.SetCursorMode(events.focused ? app.WantedCursorMode()
                                              : eg::CursorMode::Normal);
        renderer.EndFrame();
        ++renderedFrames;
        if (options.maxFrames > 0 && renderedFrames >= options.maxFrames)
            platform.RequestClose();
    }
    platform.SetCursorMode(eg::CursorMode::Normal);
    return 0;
}

} // namespace eg::editor
