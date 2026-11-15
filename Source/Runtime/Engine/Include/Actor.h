#pragma once

#include <ActorHandle.h>
#include <Object.h>
#include <Transform.h>

namespace libe
{
    class Scene;

    // Spatial object, optionally owned by a Scene. Components/hierarchy are not implemented.
    class Actor : public Object
    {
    public:
        Actor() noexcept;
        ~Actor() noexcept override;

        Scene* GetScene() noexcept;
        const Scene* GetScene() const noexcept;
        ActorHandle GetHandle() const noexcept;

        TransformF& GetTransform() noexcept;
        const TransformF& GetTransform() const noexcept;
        void SetTransform(const TransformF& transform) noexcept;

    private:
        friend class Scene;
        Scene* m_scene = nullptr;
        ActorHandle m_handle;
        TransformF m_transform;
    };
}
