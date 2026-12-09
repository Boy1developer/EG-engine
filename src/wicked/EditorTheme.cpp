#include "EditorTheme.hpp"

#include <imgui.h>

namespace eg::wicked {

void ApplyEditorTheme() {
    ImGuiStyle& style = ImGui::GetStyle();
    ImVec4* colors = style.Colors;

    const ImVec4 accent(0.28F, 0.55F, 0.75F, 1.00F);
    const ImVec4 accent_soft(0.28F, 0.55F, 0.75F, 0.55F);

    style.WindowRounding = 0.0F;
    style.ChildRounding = 3.0F;
    style.FrameRounding = 3.0F;
    style.PopupRounding = 4.0F;
    style.ScrollbarRounding = 6.0F;
    style.GrabRounding = 3.0F;
    style.TabRounding = 4.0F;

    style.WindowBorderSize = 1.0F;
    style.ChildBorderSize = 1.0F;
    style.FrameBorderSize = 0.0F;
    style.PopupBorderSize = 1.0F;

    style.WindowPadding = ImVec2(8.0F, 8.0F);
    style.FramePadding = ImVec2(6.0F, 3.0F);
    style.CellPadding = ImVec2(4.0F, 2.0F);
    style.ItemSpacing = ImVec2(8.0F, 4.0F);
    style.ItemInnerSpacing = ImVec2(4.0F, 4.0F);
    style.IndentSpacing = 16.0F;
    style.ScrollbarSize = 12.0F;
    style.GrabMinSize = 10.0F;

    colors[ImGuiCol_Text] = ImVec4(0.88F, 0.88F, 0.88F, 1.00F);
    colors[ImGuiCol_TextDisabled] = ImVec4(0.55F, 0.55F, 0.55F, 1.00F);
    colors[ImGuiCol_WindowBg] = ImVec4(0.13F, 0.13F, 0.13F, 1.00F);
    colors[ImGuiCol_ChildBg] = ImVec4(0.11F, 0.11F, 0.11F, 1.00F);
    colors[ImGuiCol_PopupBg] = ImVec4(0.15F, 0.15F, 0.15F, 0.98F);
    colors[ImGuiCol_Border] = ImVec4(0.08F, 0.08F, 0.08F, 1.00F);
    colors[ImGuiCol_BorderShadow] = ImVec4(0.00F, 0.00F, 0.00F, 0.00F);

    colors[ImGuiCol_FrameBg] = ImVec4(0.18F, 0.18F, 0.18F, 1.00F);
    colors[ImGuiCol_FrameBgHovered] = ImVec4(0.22F, 0.22F, 0.22F, 1.00F);
    colors[ImGuiCol_FrameBgActive] = ImVec4(0.26F, 0.26F, 0.26F, 1.00F);

    colors[ImGuiCol_TitleBg] = ImVec4(0.10F, 0.10F, 0.10F, 1.00F);
    colors[ImGuiCol_TitleBgActive] = ImVec4(0.14F, 0.14F, 0.14F, 1.00F);
    colors[ImGuiCol_TitleBgCollapsed] = ImVec4(0.10F, 0.10F, 0.10F, 1.00F);
    colors[ImGuiCol_MenuBarBg] = ImVec4(0.10F, 0.10F, 0.10F, 1.00F);

    colors[ImGuiCol_ScrollbarBg] = ImVec4(0.10F, 0.10F, 0.10F, 1.00F);
    colors[ImGuiCol_ScrollbarGrab] = ImVec4(0.30F, 0.30F, 0.30F, 1.00F);
    colors[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.38F, 0.38F, 0.38F, 1.00F);
    colors[ImGuiCol_ScrollbarGrabActive] = ImVec4(0.45F, 0.45F, 0.45F, 1.00F);

    colors[ImGuiCol_CheckMark] = accent;
    colors[ImGuiCol_SliderGrab] = accent;
    colors[ImGuiCol_SliderGrabActive] = ImVec4(0.35F, 0.65F, 0.88F, 1.00F);

    colors[ImGuiCol_Button] = ImVec4(0.20F, 0.20F, 0.20F, 1.00F);
    colors[ImGuiCol_ButtonHovered] = ImVec4(0.26F, 0.26F, 0.26F, 1.00F);
    colors[ImGuiCol_ButtonActive] = ImVec4(0.32F, 0.32F, 0.32F, 1.00F);

    colors[ImGuiCol_Header] = ImVec4(0.24F, 0.24F, 0.24F, 1.00F);
    colors[ImGuiCol_HeaderHovered] = ImVec4(0.30F, 0.30F, 0.30F, 1.00F);
    colors[ImGuiCol_HeaderActive] = accent_soft;

    colors[ImGuiCol_Separator] = ImVec4(0.20F, 0.20F, 0.20F, 1.00F);
    colors[ImGuiCol_SeparatorHovered] = accent;
    colors[ImGuiCol_SeparatorActive] = accent;

    colors[ImGuiCol_ResizeGrip] = ImVec4(0.26F, 0.26F, 0.26F, 0.60F);
    colors[ImGuiCol_ResizeGripHovered] = accent;
    colors[ImGuiCol_ResizeGripActive] = accent;

    colors[ImGuiCol_Tab] = ImVec4(0.14F, 0.14F, 0.14F, 1.00F);
    colors[ImGuiCol_TabHovered] = ImVec4(0.22F, 0.22F, 0.22F, 1.00F);
    colors[ImGuiCol_TabSelected] = ImVec4(0.20F, 0.20F, 0.20F, 1.00F);
    colors[ImGuiCol_TabSelectedOverline] = accent;
    colors[ImGuiCol_TabDimmed] = ImVec4(0.12F, 0.12F, 0.12F, 1.00F);
    colors[ImGuiCol_TabDimmedSelected] = ImVec4(0.17F, 0.17F, 0.17F, 1.00F);

    colors[ImGuiCol_DockingPreview] = accent_soft;
    colors[ImGuiCol_DockingEmptyBg] = ImVec4(0.00F, 0.00F, 0.00F, 0.00F);

    colors[ImGuiCol_PlotLines] = accent;
    colors[ImGuiCol_PlotLinesHovered] = ImVec4(0.35F, 0.65F, 0.88F, 1.00F);
    colors[ImGuiCol_PlotHistogram] = accent;
    colors[ImGuiCol_PlotHistogramHovered] = ImVec4(0.35F, 0.65F, 0.88F, 1.00F);

    colors[ImGuiCol_TableHeaderBg] = ImVec4(0.16F, 0.16F, 0.16F, 1.00F);
    colors[ImGuiCol_TableBorderStrong] = ImVec4(0.08F, 0.08F, 0.08F, 1.00F);
    colors[ImGuiCol_TableBorderLight] = ImVec4(0.18F, 0.18F, 0.18F, 1.00F);
    colors[ImGuiCol_TableRowBg] = ImVec4(0.00F, 0.00F, 0.00F, 0.00F);
    colors[ImGuiCol_TableRowBgAlt] = ImVec4(1.00F, 1.00F, 1.00F, 0.03F);

    colors[ImGuiCol_TextSelectedBg] = accent_soft;
    colors[ImGuiCol_DragDropTarget] = accent;
    colors[ImGuiCol_NavCursor] = accent;
    colors[ImGuiCol_ModalWindowDimBg] = ImVec4(0.00F, 0.00F, 0.00F, 0.60F);
}

}  // namespace eg::wicked
