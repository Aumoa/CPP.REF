#pragma once

#include <cstdint>
#include <limits>

namespace libe
{
    class Scene;

    // Identity only: resolve through the owning Scene. Non-null does not imply alive.
    class ActorHandle final
    {
    public:
        constexpr ActorHandle() noexcept = default;
        constexpr bool operator==(const ActorHandle&) const noexcept = default;

        constexpr bool IsNull() const noexcept
        {
            return m_sceneId == 0;
        }

    private:
        friend class Scene;
        constexpr ActorHandle(uint64_t sceneId, uint32_t index, uint32_t generation) noexcept
            : m_sceneId(sceneId)
            , m_index(index)
            , m_generation(generation)
        {
        }

        uint64_t m_sceneId = 0;
        uint32_t m_index = std::numeric_limits<uint32_t>::max();
        uint32_t m_generation = 0;
    };
}
