#include <eg/engine/KeyCode.hpp>

namespace eg {

void InputLatch::BeginFrame(const InputSnapshot& sampled)
{
    const auto& current = sampled.down;
    const auto& previous = m_sampled.down;
    m_pending.pressedEdge |= (current & ~previous) | sampled.pressedEdge;
    m_pending.releasedEdge |= (~current & previous) | sampled.releasedEdge;
    m_sampled = sampled;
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
    m_sampled = InputSnapshot{};
}

} // namespace eg
