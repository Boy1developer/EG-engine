#include <eg/engine/KeyCode.hpp>

#include <algorithm>
#include <cmath>

namespace eg {

namespace {

// Mouse values come from the windowing layer: a non-finite value becomes 0
// and motion/wheel are clamped so one spike cannot teleport anything.
float SanitizeMouseValue(const float value, const float limit)
{
    if (!std::isfinite(value))
        return 0.0F;
    return std::clamp(value, -limit, limit);
}

float FiniteMouseValue(const float value)
{
    return std::isfinite(value) ? value : 0.0F;
}

} // namespace

void InputLatch::BeginFrame(const InputSnapshot& sampled)
{
    // A key released by ReleaseAll is ignored until the backend reports it
    // up, so regaining focus with the key still held cannot fabricate a
    // press edge.
    InputSnapshot current = sampled;
    for (std::size_t index = 0; index < kKeyCodeCount; ++index) {
        if (!m_suppressed.test(index))
            continue;
        if (current.down.test(index)) {
            current.down.reset(index);
            current.pressedEdge.reset(index);
        } else {
            m_suppressed.reset(index);
        }
    }
    const auto& previous = m_sampled.down;
    m_pending.pressedEdge |= (current.down & ~previous) | current.pressedEdge;
    m_pending.releasedEdge |= (~current.down & previous) | current.releasedEdge;

    // Mouse: the same suppression rule for the buttons, edges derived from
    // the previous frame's down state, and motion/wheel accumulated until a
    // tick consumes them (a frame can run zero ticks).
    MouseSnapshot mouse = sampled.mouse;
    for (std::uint8_t bit = 0; bit < kMouseButtonCount; ++bit) {
        const auto mask = static_cast<std::uint8_t>(1U << bit);
        if ((m_suppressedMouse & mask) == 0)
            continue;
        if ((mouse.down & mask) != 0) {
            mouse.down = static_cast<std::uint8_t>(mouse.down & ~mask);
            mouse.pressedEdge = static_cast<std::uint8_t>(mouse.pressedEdge & ~mask);
        } else {
            m_suppressedMouse = static_cast<std::uint8_t>(m_suppressedMouse & ~mask);
        }
    }
    const std::uint8_t previousMouseDown = m_sampled.mouse.down;
    m_pending.mouse.pressedEdge |= static_cast<std::uint8_t>(
        (mouse.down & ~previousMouseDown) | mouse.pressedEdge);
    m_pending.mouse.releasedEdge |= static_cast<std::uint8_t>(
        (~mouse.down & previousMouseDown) | mouse.releasedEdge);
    m_pending.mouse.deltaX += SanitizeMouseValue(mouse.deltaX, kMaxMouseDeltaPerFrame);
    m_pending.mouse.deltaY += SanitizeMouseValue(mouse.deltaY, kMaxMouseDeltaPerFrame);
    m_pending.mouse.wheel += SanitizeMouseValue(mouse.wheel, kMaxMouseWheelPerFrame);
    mouse.deltaX = 0.0F;
    mouse.deltaY = 0.0F;
    mouse.wheel = 0.0F;
    mouse.x = FiniteMouseValue(mouse.x);
    mouse.y = FiniteMouseValue(mouse.y);
    mouse.nx = FiniteMouseValue(mouse.nx);
    mouse.ny = FiniteMouseValue(mouse.ny);
    for (float& value : mouse.rayOrigin)
        value = FiniteMouseValue(value);
    for (float& value : mouse.rayDir)
        value = FiniteMouseValue(value);
    m_sampled.mouse = mouse;
    m_sampled.mouse.frame = ++m_mouseFrame;

    m_sampled.down = current.down;
}

InputSnapshot InputLatch::ConsumeForTick()
{
    InputSnapshot tick;
    tick.down = m_sampled.down;
    tick.pressedEdge = m_pending.pressedEdge;
    tick.releasedEdge = m_pending.releasedEdge;
    tick.anyDown = tick.down.any();
    tick.anyPressedEdge = tick.pressedEdge.any();
    tick.anyReleasedEdge = tick.releasedEdge.any();
    m_pending.pressedEdge.reset();
    m_pending.releasedEdge.reset();

    tick.mouse = m_sampled.mouse;
    tick.mouse.pressedEdge = m_pending.mouse.pressedEdge;
    tick.mouse.releasedEdge = m_pending.mouse.releasedEdge;
    tick.mouse.deltaX = m_pending.mouse.deltaX;
    tick.mouse.deltaY = m_pending.mouse.deltaY;
    tick.mouse.wheel = m_pending.mouse.wheel;
    m_pending.mouse.pressedEdge = 0;
    m_pending.mouse.releasedEdge = 0;
    m_pending.mouse.deltaX = 0.0F;
    m_pending.mouse.deltaY = 0.0F;
    m_pending.mouse.wheel = 0.0F;
    return tick;
}

void InputLatch::ReleaseAll()
{
    m_pending.releasedEdge |= m_sampled.down;
    m_pending.pressedEdge.reset();
    m_suppressed |= m_sampled.down;

    ReleaseMouse();

    m_sampled = InputSnapshot{};
}

void InputLatch::ReleaseMouse()
{
    const std::uint32_t frame = m_sampled.mouse.frame;
    m_pending.mouse.releasedEdge |= m_sampled.mouse.down;
    m_pending.mouse.pressedEdge = 0;
    m_pending.mouse.deltaX = 0.0F;
    m_pending.mouse.deltaY = 0.0F;
    m_pending.mouse.wheel = 0.0F;
    m_suppressedMouse |= m_sampled.mouse.down;
    m_sampled.mouse = MouseSnapshot{};
    m_sampled.mouse.frame = frame;
}

} // namespace eg
