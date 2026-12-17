#include <eg/engine/KeyCode.hpp>

namespace eg {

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
    m_sampled = current;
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
    return tick;
}

void InputLatch::ReleaseAll()
{
    m_pending.releasedEdge |= m_sampled.down;
    m_pending.pressedEdge.reset();
    m_suppressed |= m_sampled.down;
    m_sampled = InputSnapshot{};
}

} // namespace eg
