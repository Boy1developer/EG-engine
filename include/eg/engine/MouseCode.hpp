#pragma once

#include <cstddef>
#include <cstdint>
#include <cmath>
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

// What the editor does with the system cursor while Play runs. Normal shows
// it, Hidden hides it inside the window, Locked clips it to one point and
// reads raw (unaccelerated) movement.
enum class CursorMode : std::uint8_t { Normal = 0, Hidden, Locked, Count };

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
    bool locked = false;     // the game actually has the cursor locked
    bool rayFromCenter = false; // the ray came from the viewport center
    float x = 0.0F;          // logical pixels inside the viewport
    float y = 0.0F;
    float nx = 0.0F;         // 0..1 across the viewport
    float ny = 0.0F;
    float deltaX = 0.0F;     // this frame's motion (consumed once)
    float deltaY = 0.0F;
    float wheel = 0.0F;      // +up / -down (consumed once)
    float rayOrigin[3]{};
    float rayDir[3]{};       // world space, normalized
    // Frame counter from InputLatch::BeginFrame: ticks of one frame share it,
    // so the runtime can cache per-frame work (mouse picking).
    std::uint32_t frame = 0;
};

static_assert(std::is_trivially_copyable_v<MouseSnapshot>,
              "the mouse snapshot is copied per tick and must stay plain data");

// Limits InputLatch applies to one frame of mouse motion and wheel input.
inline constexpr float kMaxMouseDeltaPerFrame = 2000.0F;
inline constexpr float kMaxMouseWheelPerFrame = 100.0F;

// Intersection of the snapshot's ray with the ground plane (y = 0). False
// when there is no valid ray, it is parallel to the plane, or the hit is
// behind the origin; x/z are always finite on true.
inline bool MouseGroundPosition(const MouseSnapshot& mouse, float& x, float& z)
{
    x = 0.0F;
    z = 0.0F;
    if (!mouse.hasRay || std::abs(mouse.rayDir[1]) < 1.0e-6F)
        return false;
    const float distance = -mouse.rayOrigin[1] / mouse.rayDir[1];
    if (!std::isfinite(distance) || distance < 0.0F)
        return false;
    x = mouse.rayOrigin[0] + mouse.rayDir[0] * distance;
    z = mouse.rayOrigin[2] + mouse.rayDir[2] * distance;
    return std::isfinite(x) && std::isfinite(z);
}

} // namespace eg
