#include <eg/editor/EditorTheme.hpp>

#include <imgui.h>

namespace eg::editor {

void ApplyEditorStyle(const float scale)
{
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable | ImGuiConfigFlags_NavEnableKeyboard;
    // Dragging inside the viewport must select, not move the panel.
    io.ConfigWindowsMoveFromTitleBarOnly = true;

    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowPadding = {8.0F, 8.0F};
    style.FramePadding = {8.0F, 4.0F};
    style.ItemSpacing = {6.0F, 6.0F};
    style.FrameRounding = 4.0F;
    style.PopupRounding = 4.0F;
    style.TabRounding = 4.0F;
    style.GrabRounding = 4.0F;
    style.WindowBorderSize = 1.0F;
    style.ScrollbarSize = 12.0F;
    style.WindowMenuButtonPosition = ImGuiDir_None;

    const ImVec4 background{0.125F, 0.130F, 0.145F, 1.0F};
    const ImVec4 dark{0.090F, 0.095F, 0.105F, 1.0F};
    const ImVec4 control{0.200F, 0.210F, 0.235F, 1.0F};
    const ImVec4 hovered{0.260F, 0.280F, 0.320F, 1.0F};
    const ImVec4 accent{0.220F, 0.420F, 0.700F, 1.0F};
    ImVec4* colors = style.Colors;
    colors[ImGuiCol_WindowBg] = background;
    colors[ImGuiCol_PopupBg] = background;
    colors[ImGuiCol_MenuBarBg] = dark;
    colors[ImGuiCol_Border] = {0.05F, 0.05F, 0.06F, 1.0F};
    colors[ImGuiCol_FrameBg] = dark;
    colors[ImGuiCol_FrameBgHovered] = control;
    colors[ImGuiCol_FrameBgActive] = hovered;
    colors[ImGuiCol_TitleBg] = dark;
    colors[ImGuiCol_TitleBgActive] = dark;
    colors[ImGuiCol_Button] = control;
    colors[ImGuiCol_ButtonHovered] = hovered;
    colors[ImGuiCol_ButtonActive] = accent;
    colors[ImGuiCol_Header] = control;
    colors[ImGuiCol_HeaderHovered] = hovered;
    colors[ImGuiCol_HeaderActive] = accent;
    colors[ImGuiCol_Tab] = dark;
    colors[ImGuiCol_TabHovered] = hovered;
    colors[ImGuiCol_TabSelected] = background;
    colors[ImGuiCol_TabSelectedOverline] = accent;
    colors[ImGuiCol_TabDimmed] = dark;
    colors[ImGuiCol_TabDimmedSelected] = background;
    colors[ImGuiCol_CheckMark] = {0.45F, 0.68F, 1.0F, 1.0F};
    colors[ImGuiCol_DockingPreview] = {0.22F, 0.42F, 0.70F, 0.6F};
    colors[ImGuiCol_DockingEmptyBg] = dark;
    style.ScaleAllSizes(scale);
}

} // namespace eg::editor
