#pragma once

#include <Object.h>
#include <Transform.h>

namespace libe
{
    // Spatial engine object. Ownership, components and hierarchy are not established yet.
    class Actor : public Object
    {
    public:
        Actor() noexcept;
        ~Actor() noexcept override;

        TransformF& GetTransform() noexcept;
        const TransformF& GetTransform() const noexcept;
        void SetTransform(const TransformF& transform) noexcept;

    private:
        TransformF m_transform;
    };
}
