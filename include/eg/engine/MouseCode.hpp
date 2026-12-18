#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace eg {

// Engine-owned mouse button identity, independent of any windowing library.
// The editor maps its buttons to these values and the runtime reads them from
// an input snapshot.
enum class MouseButton : std::uint8_t {
    None = 0,
    Left,
    Right,
    Middle,
    X1,
    X2,
    Count,
};

inline constexpr std::size_t kMouseButtonCount = 5; // without None

// Bit of a button inside MouseSnapshot's down/edge sets: bit (button - 1).
constexpr std::uint8_t MouseButtonMask(const MouseButton button)
{
    return button == MouseButton::None
        ? 0
        : static_cast<std::uint8_t>(1U << (static_cast<std::uint8_t>(button) - 1U));
}

// One tick's view of the mouse. Plain data, trivially copyable.
// down/pressedEdge/releasedEdge use bit (button - 1) for Left..X2.
struct MouseSnapshot {
    std::uint8_t down = 0;
    std::uint8_t pressedEdge = 0;
    std::uint8_t releasedEdge = 0;
    bool inViewport = false; // the cursor is over the viewport (hover is valid)
    bool hasRay = false;     // rayOrigin/rayDir are valid
    float x = 0.0F;          // logical pixels inside the viewport
    float y = 0.0F;
    float nx = 0.0F;         // 0..1 across the viewport
    float ny = 0.0F;
    float deltaX = 0.0F;     // this frame's motion (consumed once)
    float deltaY = 0.0F;
    float wheel = 0.0F;      // +up / -down (consumed once)
    float rayOrigin[3]{};
    float rayDir[3]{};       // world space, normalized
};

static_assert(std::is_trivially_copyable_v<MouseSnapshot>,
              "the mouse snapshot is copied per tick and must stay plain data");

// Limits InputLatch applies to one frame of mouse motion and wheel input.
inline constexpr float kMaxMouseDeltaPerFrame = 2000.0F;
inline constexpr float kMaxMouseWheelPerFrame = 100.0F;

} // namespace eg
