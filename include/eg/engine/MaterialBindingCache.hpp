#pragma once

#include <eg/engine/MaterialKey.hpp>

#include <cstddef>
#include <list>
#include <optional>
#include <unordered_map>

namespace eg {

// Default cap on cached material bindings (MATERIAL_CONTROL_PLAN 6.4).
inline constexpr std::size_t kDefaultMaterialBindingCapacity = 1024;

// Bounded least-recently-used policy for the renderer's material binding
// cache. The cache owns the bindings; this class only tracks which key was
// used when and names the victim when the cap is exceeded, so the policy is
// pure and testable without a GPU.
class MaterialBindingLru {
public:
    explicit MaterialBindingLru(std::size_t capacity = kDefaultMaterialBindingCapacity);

    // Records a use (inserting the key when new). Returns the evicted key
    // when the set grew past the capacity.
    std::optional<MaterialBindingKey> Touch(const MaterialBindingKey& key);
    void Remove(const MaterialBindingKey& key);
    void Clear();
    std::size_t Size() const { return m_index.size(); }
    std::size_t Capacity() const { return m_capacity; }

private:
    std::size_t m_capacity;
    std::list<MaterialBindingKey> m_order; // most recently used first
    std::unordered_map<MaterialBindingKey, std::list<MaterialBindingKey>::iterator,
                       MaterialBindingKeyHash>
        m_index;
};

} // namespace eg
