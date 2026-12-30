#pragma once

namespace eg {

// Decides when the editor must re-serialize the scene to check dirtiness.
// Mouse movement alone never triggers a check: widget edits are applied
// after the check runs, so an input event schedules the check for the next
// call instead of forcing it in the same frame.
class DirtyCheckPolicy {
public:
    bool Update(const bool inputEvent, const bool stateChanged, const bool cacheValid)
    {
        const bool check = !cacheValid || stateChanged || m_pending;
        m_pending = inputEvent; // Widgets apply edits after this call: check next frame.
        return check;
    }

private:
    bool m_pending = false;
};

} // namespace eg
