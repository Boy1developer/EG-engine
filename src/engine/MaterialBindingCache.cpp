#include <eg/engine/MaterialBindingCache.hpp>

namespace eg {

MaterialBindingLru::MaterialBindingLru(const std::size_t capacity)
    : m_capacity(capacity == 0 ? 1 : capacity)
{
}

std::optional<MaterialBindingKey> MaterialBindingLru::Touch(const MaterialBindingKey& key)
{
    if (const auto found = m_index.find(key); found != m_index.end()) {
        m_order.splice(m_order.begin(), m_order, found->second);
        return std::nullopt;
    }
    m_order.push_front(key);
    m_index.emplace(key, m_order.begin());
    if (m_index.size() <= m_capacity)
        return std::nullopt;
    const MaterialBindingKey victim = m_order.back();
    m_index.erase(victim);
    m_order.pop_back();
    return victim;
}

void MaterialBindingLru::Remove(const MaterialBindingKey& key)
{
    const auto found = m_index.find(key);
    if (found == m_index.end())
        return;
    m_order.erase(found->second);
    m_index.erase(found);
}

void MaterialBindingLru::Clear()
{
    m_order.clear();
    m_index.clear();
}

} // namespace eg
