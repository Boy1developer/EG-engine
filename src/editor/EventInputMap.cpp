#include <eg/editor/EventInputMap.hpp>

#include <array>
#include <cstddef>

namespace eg::editor {

namespace {

struct KeyMapping {
    KeyCode key;
    ImGuiKey imgui;
};

// One entry per KeyCode (except None, which is handled separately). The order
// does not matter; the table is searched linearly because it only runs on
// setup and for the per-frame sampling loop.
constexpr std::array kMappings{
    KeyMapping{KeyCode::A, ImGuiKey_A},
    KeyMapping{KeyCode::B, ImGuiKey_B},
    KeyMapping{KeyCode::C, ImGuiKey_C},
    KeyMapping{KeyCode::D, ImGuiKey_D},
    KeyMapping{KeyCode::E, ImGuiKey_E},
    KeyMapping{KeyCode::F, ImGuiKey_F},
    KeyMapping{KeyCode::G, ImGuiKey_G},
    KeyMapping{KeyCode::H, ImGuiKey_H},
    KeyMapping{KeyCode::I, ImGuiKey_I},
    KeyMapping{KeyCode::J, ImGuiKey_J},
    KeyMapping{KeyCode::K, ImGuiKey_K},
    KeyMapping{KeyCode::L, ImGuiKey_L},
    KeyMapping{KeyCode::M, ImGuiKey_M},
    KeyMapping{KeyCode::N, ImGuiKey_N},
    KeyMapping{KeyCode::O, ImGuiKey_O},
    KeyMapping{KeyCode::P, ImGuiKey_P},
    KeyMapping{KeyCode::Q, ImGuiKey_Q},
    KeyMapping{KeyCode::R, ImGuiKey_R},
    KeyMapping{KeyCode::S, ImGuiKey_S},
    KeyMapping{KeyCode::T, ImGuiKey_T},
    KeyMapping{KeyCode::U, ImGuiKey_U},
    KeyMapping{KeyCode::V, ImGuiKey_V},
    KeyMapping{KeyCode::W, ImGuiKey_W},
    KeyMapping{KeyCode::X, ImGuiKey_X},
    KeyMapping{KeyCode::Y, ImGuiKey_Y},
    KeyMapping{KeyCode::Z, ImGuiKey_Z},
    KeyMapping{KeyCode::Num0, ImGuiKey_0},
    KeyMapping{KeyCode::Num1, ImGuiKey_1},
    KeyMapping{KeyCode::Num2, ImGuiKey_2},
    KeyMapping{KeyCode::Num3, ImGuiKey_3},
    KeyMapping{KeyCode::Num4, ImGuiKey_4},
    KeyMapping{KeyCode::Num5, ImGuiKey_5},
    KeyMapping{KeyCode::Num6, ImGuiKey_6},
    KeyMapping{KeyCode::Num7, ImGuiKey_7},
    KeyMapping{KeyCode::Num8, ImGuiKey_8},
    KeyMapping{KeyCode::Num9, ImGuiKey_9},
    KeyMapping{KeyCode::F1, ImGuiKey_F1},
    KeyMapping{KeyCode::F2, ImGuiKey_F2},
    KeyMapping{KeyCode::F3, ImGuiKey_F3},
    KeyMapping{KeyCode::F4, ImGuiKey_F4},
    KeyMapping{KeyCode::F5, ImGuiKey_F5},
    KeyMapping{KeyCode::F6, ImGuiKey_F6},
    KeyMapping{KeyCode::F7, ImGuiKey_F7},
    KeyMapping{KeyCode::F8, ImGuiKey_F8},
    KeyMapping{KeyCode::F9, ImGuiKey_F9},
    KeyMapping{KeyCode::F10, ImGuiKey_F10},
    KeyMapping{KeyCode::F11, ImGuiKey_F11},
    KeyMapping{KeyCode::F12, ImGuiKey_F12},
    KeyMapping{KeyCode::Left, ImGuiKey_LeftArrow},
    KeyMapping{KeyCode::Right, ImGuiKey_RightArrow},
    KeyMapping{KeyCode::Up, ImGuiKey_UpArrow},
    KeyMapping{KeyCode::Down, ImGuiKey_DownArrow},
    KeyMapping{KeyCode::Space, ImGuiKey_Space},
    KeyMapping{KeyCode::Enter, ImGuiKey_Enter},
    KeyMapping{KeyCode::Escape, ImGuiKey_Escape},
    KeyMapping{KeyCode::Tab, ImGuiKey_Tab},
    KeyMapping{KeyCode::Backspace, ImGuiKey_Backspace},
    KeyMapping{KeyCode::Delete, ImGuiKey_Delete},
    KeyMapping{KeyCode::Insert, ImGuiKey_Insert},
    KeyMapping{KeyCode::Home, ImGuiKey_Home},
    KeyMapping{KeyCode::End, ImGuiKey_End},
    KeyMapping{KeyCode::PageUp, ImGuiKey_PageUp},
    KeyMapping{KeyCode::PageDown, ImGuiKey_PageDown},
    KeyMapping{KeyCode::LeftShift, ImGuiKey_LeftShift},
    KeyMapping{KeyCode::RightShift, ImGuiKey_RightShift},
    KeyMapping{KeyCode::LeftCtrl, ImGuiKey_LeftCtrl},
    KeyMapping{KeyCode::RightCtrl, ImGuiKey_RightCtrl},
    KeyMapping{KeyCode::LeftAlt, ImGuiKey_LeftAlt},
    KeyMapping{KeyCode::RightAlt, ImGuiKey_RightAlt},
    KeyMapping{KeyCode::Numpad0, ImGuiKey_Keypad0},
    KeyMapping{KeyCode::Numpad1, ImGuiKey_Keypad1},
    KeyMapping{KeyCode::Numpad2, ImGuiKey_Keypad2},
    KeyMapping{KeyCode::Numpad3, ImGuiKey_Keypad3},
    KeyMapping{KeyCode::Numpad4, ImGuiKey_Keypad4},
    KeyMapping{KeyCode::Numpad5, ImGuiKey_Keypad5},
    KeyMapping{KeyCode::Numpad6, ImGuiKey_Keypad6},
    KeyMapping{KeyCode::Numpad7, ImGuiKey_Keypad7},
    KeyMapping{KeyCode::Numpad8, ImGuiKey_Keypad8},
    KeyMapping{KeyCode::Numpad9, ImGuiKey_Keypad9},
    KeyMapping{KeyCode::NumpadAdd, ImGuiKey_KeypadAdd},
    KeyMapping{KeyCode::NumpadSubtract, ImGuiKey_KeypadSubtract},
    KeyMapping{KeyCode::NumpadMultiply, ImGuiKey_KeypadMultiply},
    KeyMapping{KeyCode::NumpadDivide, ImGuiKey_KeypadDivide},
    KeyMapping{KeyCode::NumpadDecimal, ImGuiKey_KeypadDecimal},
    KeyMapping{KeyCode::NumpadEnter, ImGuiKey_KeypadEnter},
    KeyMapping{KeyCode::Semicolon, ImGuiKey_Semicolon},
    KeyMapping{KeyCode::Equals, ImGuiKey_Equal},
    KeyMapping{KeyCode::Comma, ImGuiKey_Comma},
    KeyMapping{KeyCode::Minus, ImGuiKey_Minus},
    KeyMapping{KeyCode::Period, ImGuiKey_Period},
    KeyMapping{KeyCode::Slash, ImGuiKey_Slash},
    KeyMapping{KeyCode::Backslash, ImGuiKey_Backslash},
    KeyMapping{KeyCode::LeftBracket, ImGuiKey_LeftBracket},
    KeyMapping{KeyCode::RightBracket, ImGuiKey_RightBracket},
    KeyMapping{KeyCode::Apostrophe, ImGuiKey_Apostrophe},
    KeyMapping{KeyCode::Grave, ImGuiKey_GraveAccent},
};

static_assert(kMappings.size() == kKeyCodeCount - 1,
              "every KeyCode except None needs exactly one editor mapping");

} // namespace

ImGuiKey ToImGuiKey(const KeyCode key)
{
    for (const KeyMapping& mapping : kMappings) {
        if (mapping.key == key)
            return mapping.imgui;
    }
    return ImGuiKey_None;
}

KeyCode ToKeyCode(const ImGuiKey key)
{
    for (const KeyMapping& mapping : kMappings) {
        if (mapping.imgui == key)
            return mapping.key;
    }
    return KeyCode::None;
}

InputSnapshot SampleKeyboard()
{
    InputSnapshot snapshot;
    for (const KeyMapping& mapping : kMappings) {
        const auto index = static_cast<std::size_t>(mapping.key);
        if (ImGui::IsKeyDown(mapping.imgui))
            snapshot.down.set(index);
        if (ImGui::IsKeyPressed(mapping.imgui, false))
            snapshot.pressedEdge.set(index);
        if (ImGui::IsKeyReleased(mapping.imgui))
            snapshot.releasedEdge.set(index);
    }
    snapshot.anyDown = snapshot.down.any();
    snapshot.anyPressedEdge = snapshot.pressedEdge.any();
    snapshot.anyReleasedEdge = snapshot.releasedEdge.any();
    return snapshot;
}

MouseSnapshot SampleMouse(const MouseSampleContext& context)
{
    MouseSnapshot snapshot;
    if (context.viewportWidth > 1.0F && context.viewportHeight > 1.0F) {
        snapshot.inViewport = ImGui::IsMouseHoveringRect(
            ImVec2(context.viewportX, context.viewportY),
            ImVec2(context.viewportX + context.viewportWidth,
                   context.viewportY + context.viewportHeight));
    }
    const ImGuiIO& io = ImGui::GetIO();
    for (std::uint8_t bit = 0; bit < kMouseButtonCount; ++bit) {
        const auto mask = static_cast<std::uint8_t>(1U << bit);
        // MouseButton::Left is 1 and ImGui's Left is 0; the order matches.
        const int button = static_cast<int>(bit);
        if (ImGui::IsMouseDown(button))
            snapshot.down |= mask;
        if (context.captureAllowed && ImGui::IsMouseClicked(button, false))
            snapshot.pressedEdge |= mask;
        if (ImGui::IsMouseReleased(button))
            snapshot.releasedEdge |= mask;
    }
    if (context.locked && context.viewportWidth > 1.0F && context.viewportHeight > 1.0F) {
        // The cursor is clipped at its lock point, so this stays constant.
        snapshot.inViewport = true;
        snapshot.x = io.MousePos.x - context.viewportX;
        snapshot.y = io.MousePos.y - context.viewportY;
        snapshot.nx = snapshot.x / context.viewportWidth;
        snapshot.ny = snapshot.y / context.viewportHeight;
    } else if (snapshot.inViewport) {
        snapshot.x = io.MousePos.x - context.viewportX;
        snapshot.y = io.MousePos.y - context.viewportY;
        snapshot.nx = snapshot.x / context.viewportWidth;
        snapshot.ny = snapshot.y / context.viewportHeight;
    }
    snapshot.locked = context.locked;
    snapshot.rayFromCenter = context.rayFromCenter;
    snapshot.deltaX = io.MouseDelta.x;
    snapshot.deltaY = io.MouseDelta.y;
    snapshot.wheel = io.MouseWheel;
    snapshot.hasRay = context.rayValid;
    for (std::size_t axis = 0; axis < 3; ++axis) {
        snapshot.rayOrigin[axis] = context.rayOrigin[axis];
        snapshot.rayDir[axis] = context.rayDirection[axis];
    }
    return snapshot;
}

} // namespace eg::editor
