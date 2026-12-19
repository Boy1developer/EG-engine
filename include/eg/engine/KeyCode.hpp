#pragma once

#include <eg/engine/MouseCode.hpp>

#include <bitset>
#include <cstddef>
#include <cstdint>

namespace eg {

// Engine-owned key identity, independent of any windowing library. The
// editor maps its keys to these values and the runtime reads them from an
// input snapshot. Names, parsing and the input model are added with the
// input step; this is the key set itself.
enum class KeyCode : std::uint8_t {
    None = 0,
    A,
    B,
    C,
    D,
    E,
    F,
    G,
    H,
    I,
    J,
    K,
    L,
    M,
    N,
    O,
    P,
    Q,
    R,
    S,
    T,
    U,
    V,
    W,
    X,
    Y,
    Z,
    Num0,
    Num1,
    Num2,
    Num3,
    Num4,
    Num5,
    Num6,
    Num7,
    Num8,
    Num9,
    F1,
    F2,
    F3,
    F4,
    F5,
    F6,
    F7,
    F8,
    F9,
    F10,
    F11,
    F12,
    Left,
    Right,
    Up,
    Down,
    Space,
    Enter,
    Escape,
    Tab,
    Backspace,
    Delete,
    Insert,
    Home,
    End,
    PageUp,
    PageDown,
    LeftShift,
    RightShift,
    LeftCtrl,
    RightCtrl,
    LeftAlt,
    RightAlt,
    Numpad0,
    Numpad1,
    Numpad2,
    Numpad3,
    Numpad4,
    Numpad5,
    Numpad6,
    Numpad7,
    Numpad8,
    Numpad9,
    NumpadAdd,
    NumpadSubtract,
    NumpadMultiply,
    NumpadDivide,
    NumpadDecimal,
    NumpadEnter,
    Semicolon,
    Equals,
    Comma,
    Minus,
    Period,
    Slash,
    Backslash,
    LeftBracket,
    RightBracket,
    Apostrophe,
    Grave,
    Count,
};

inline constexpr std::size_t kKeyCodeCount = static_cast<std::size_t>(KeyCode::Count);

// One tick's view of the keyboard and mouse. Plain data, trivially copyable.
struct InputSnapshot {
    using KeyStates = std::bitset<kKeyCodeCount>;
    KeyStates down;
    KeyStates pressedEdge;
    KeyStates releasedEdge;
    bool anyDown = false;
    bool anyPressedEdge = false;
    bool anyReleasedEdge = false;
    MouseSnapshot mouse;
};

// Turns per-frame key and mouse samples into per-tick snapshots for the
// fixed-step runtime. A frame runs 0 to 8 ticks: the first tick of a frame
// consumes the pending edges (including a tap that went down and up inside one
// frame) and the mouse motion/wheel, later ticks see the level state with no
// edges, and frames with no ticks keep them for the next one.
class InputLatch {
public:
    // sampled.down is the level state at the end of the frame;
    // sampled.pressedEdge/releasedEdge carry edges observed during the frame
    // (for example from the windowing library). Edges are derived from the
    // previous frame's down state as well and ORed into the pending sets.
    // Mouse motion and wheel accumulate until a tick consumes them; values
    // are clamped and non-finite ones become zero.
    //
    // Keys released by ReleaseAll stay ignored while the backend still
    // reports them held: after focus returns a physically held key does not
    // produce a fabricated press edge, it must be released and pressed again.
    void BeginFrame(const InputSnapshot& sampled);
    InputSnapshot ConsumeForTick();
    // Drops held keys and buttons (focus loss, Stop, modal dialogs, text
    // input), drops uncollected motion, and reports their release edges so
    // nothing stays stuck.
    void ReleaseAll();
    // The mouse half of ReleaseAll (Alt hands the mouse back to the editor
    // while Play captures it); the keyboard keeps its state.
    void ReleaseMouse();

private:
    InputSnapshot m_sampled;
    InputSnapshot m_pending;
    InputSnapshot::KeyStates m_suppressed;
    std::uint8_t m_suppressedMouse = 0;
    std::uint32_t m_mouseFrame = 0;
};

} // namespace eg
