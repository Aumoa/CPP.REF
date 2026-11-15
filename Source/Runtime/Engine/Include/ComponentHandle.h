#pragma once

#include <cstdint>
#include <limits>

namespace libe
{
    class Actor;

    // Identity only: resolve through the owning Actor. Non-null does not imply alive.
    class ComponentHandle final
    {
    public:
        constexpr ComponentHandle() noexcept = default;
        constexpr bool operator==(const ComponentHandle&) const noexcept = default;

        constexpr bool IsNull() const noexcept
        {
            return m_ownerId == 0;
        }

    private:
        friend class Actor;
        constexpr ComponentHandle(uint64_t ownerId, uint32_t index, uint32_t generation) noexcept
            : m_ownerId(ownerId)
            , m_index(index)
            , m_generation(generation)
        {
        }

        uint64_t m_ownerId = 0;
        uint32_t m_index = std::numeric_limits<uint32_t>::max();
        uint32_t m_generation = 0;
    };
}
