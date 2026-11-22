#pragma once

#include "ActorHandle.h"
#include "Component.h"
#include "Object.h"
#include "ReflectionMacros.h"
#include "Transform.h"
#include "SharedPtr.h"
#include <concepts>
#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>
#include "Actor.generated.h"

namespace libe
{
    class Scene;

    // Spatial object, optionally owned by a Scene. Owns components; hierarchy is not implemented.
    LIBECLASS()
    class Actor : public Object
    {
        LIBEGBODY()

    public:
        Actor() noexcept;
        virtual ~Actor() noexcept override;

        // Tick is disabled by default and receives elapsed seconds.
        virtual void Tick(float deltaTime);
        LIBEFUNCTION(Property)
        bool IsTickEnabled() const noexcept;

        LIBEFUNCTION(Property)
        void SetTickEnabled(bool enabled) noexcept;

        Scene* GetScene() noexcept;
        const Scene* GetScene() const noexcept;
        ActorHandle GetHandle() const noexcept;

        Transformf& GetTransform() noexcept;
        const Transformf& GetTransform() const noexcept;
        LIBEFUNCTION()
        void SetTransform(const Transformf& transform) noexcept;

        template<class ComponentType, class... Arguments>
            requires std::derived_from<ComponentType, Component> && std::constructible_from<ComponentType, Arguments...>
        ComponentHandle AddComponent(Arguments&&... arguments)
        {
            const ComponentScope scope(*this);
            if (!scope.IsActive())
            {
                throw std::logic_error("Cannot add components to an unavailable or cleaning Actor.");
            }

            return InsertComponent(MakeShared<ComponentType>(std::forward<Arguments>(arguments)...));
        }

        Component* FindComponent(ComponentHandle handle) noexcept;
        const Component* FindComponent(ComponentHandle handle) const noexcept;

        template<std::derived_from<Component> ComponentType>
        ComponentType* FindComponent(ComponentHandle handle) noexcept
        {
            return dynamic_cast<ComponentType*>(FindComponent(handle));
        }

        template<std::derived_from<Component> ComponentType>
        const ComponentType* FindComponent(ComponentHandle handle) const noexcept
        {
            return dynamic_cast<const ComponentType*>(FindComponent(handle));
        }

        template<std::derived_from<Component> ComponentType>
        ComponentType* GetComponent() noexcept
        {
            return static_cast<ComponentType*>(FindComponentMatching([](Component& component) noexcept -> void*
            {
                return dynamic_cast<ComponentType*>(&component);
            }));
        }

        template<std::derived_from<Component> ComponentType>
        const ComponentType* GetComponent() const noexcept
        {
            return static_cast<const ComponentType*>(FindComponentMatching([](const Component& component) noexcept -> const void*
            {
                return dynamic_cast<const ComponentType*>(&component);
            }));
        }

        SharedPtr<Component> GetComponentReference(ComponentHandle handle) noexcept;
        SharedPtr<const Component> GetComponentReference(ComponentHandle handle) const noexcept;
        bool IsComponentAlive(ComponentHandle handle) const noexcept;
        std::size_t GetComponentCount() const noexcept;
        bool RemoveComponent(ComponentHandle handle) noexcept;
        LIBEFUNCTION()
        void ClearComponents() noexcept;

        template<class Visitor>
            requires std::invocable<Visitor&, Component&>
        void ForEachComponent(Visitor&& visitor)
        {
            const ComponentScope scope(*this);
            if (!scope.IsActive())
            {
                throw std::logic_error("Cannot visit components of an unavailable or cleaning Actor.");
            }

            const auto snapshot = SnapshotComponents();
            for (auto handle : snapshot)
            {
                if (auto* component = FindComponent(handle))
                {
                    std::invoke(visitor, *component);
                }
            }
        }

        template<class Visitor>
            requires std::invocable<Visitor&, const Component&>
        void ForEachComponent(Visitor&& visitor) const
        {
            const ComponentScope scope(*this);
            if (!scope.IsActive())
            {
                throw std::logic_error("Cannot visit components of an unavailable or cleaning Actor.");
            }

            const auto snapshot = SnapshotComponents();
            for (auto handle : snapshot)
            {
                if (const auto* component = FindComponent(handle))
                {
                    std::invoke(visitor, *component);
                }
            }
        }

    private:
        bool m_isTickEnabled = false;
        friend class Scene;
        friend class Component;
        bool InvalidateComponent(ComponentHandle handle) noexcept;
        class ComponentScope final
        {
        public:
            explicit ComponentScope(const Actor& owner) noexcept;
            ~ComponentScope() noexcept;
            ComponentScope(const ComponentScope&) = delete;
            ComponentScope& operator=(const ComponentScope&) = delete;

            bool IsActive() const noexcept
            {
                return m_isActive;
            }

        private:
            const Actor& m_owner;
            Scene* m_scene = nullptr;
            bool m_isActive = false;
            std::optional<ObjectBorrow<const Object>> m_sceneLifetime;
            std::optional<ObjectBorrow<const Object>> m_ownerLifetime;
        };

        bool CanAccessComponents() const noexcept;
        virtual void OnDestroy() noexcept final;
        ComponentHandle InsertComponent(SharedPtr<Component> component);
        void* FindComponentMatching(void* (*match)(Component&) noexcept) noexcept;
        const void* FindComponentMatching(const void* (*match)(const Component&) noexcept) const noexcept;
        std::vector<ComponentHandle> SnapshotComponents() const;
        void MarkAllComponents() const noexcept;
        void FlushComponents() const noexcept;
        void PrepareForDestroy() noexcept;

        struct ComponentState;
        std::unique_ptr<ComponentState> m_components;
        mutable std::size_t m_componentDepth = 0;
        mutable bool m_isFlushingComponents = false;
        bool m_isDestroying = false;
        Scene* m_scene = nullptr;
        ActorHandle m_handle;
        Transformf m_transform;
    };
}
