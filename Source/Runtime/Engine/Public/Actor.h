#pragma once

#include "GameViewport.h"

#include "Component.h"
#include "NativeGameApi.h"
#include "ScriptText.h"
#include "ScenePropertyBytes.h"
#include "Object.h"
#include "ReflectionMacros.h"
#include "Transform.h"
#include "SharedRef.h"
#include "String_.h"
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>
#include "NumericsArchive.h"
#include "Actor.generated.h"

namespace libe
{
    class Scene;

    // Spatial object, optionally owned by a Scene. Its transform is relative to its parent.
    // The module and editor use the same MSVC toolset, configuration ABI and dynamic CRT.
    // Actor exports its generated virtual methods along with its authored C++ methods.
    LIBE_BEGIN_HOST_API
    LIBECLASS()
    class ENGINE_API Actor : public Object
    {
        GENERATED_BODY()

    public:
        LIBEFUNCTION(Property)
        SharedPtr<GameViewport> GetGameViewport() noexcept;

        Actor() noexcept;
        virtual ~Actor() noexcept override;
        // Base actor payload only; scene/component ownership is serialized by its graph owner.

        const String& GetName() const noexcept;
        void SetName(String name) noexcept;

        LIBEFUNCTION(Property)
        bool IsActive() const noexcept;
        LIBEFUNCTION(Property)
        void SetActive(bool active) noexcept;
        LIBEFUNCTION(Property)
        bool IsActiveInHierarchy() const noexcept;

        // Invoked on the simulation instance after the full scene has been constructed.
        LIBEFUNCTION()
        virtual void BeginPlay();
        LIBEFUNCTION()
        virtual void EndPlay();

        // Synchronous bridge for generated scene event contracts.
        LIBEFUNCTION()
        virtual void DeliverSceneEvent(int id, const ScenePropertyBytes& payload);
        LIBEFUNCTION()
        virtual void OnPointerPressed(const Vector3f& nearPoint, const Vector3f& farPoint);

        LIBEFUNCTION(Property)
        SharedPtr<Scene> GetOwningScene() noexcept;
        LIBEFUNCTION(Property, Name=Name)
        String GetScriptName() const;
        LIBEFUNCTION(Property, Name=Name)
        void SetScriptName(const ScriptText& name);

        // Tick is disabled by default and receives elapsed seconds.
        LIBEFUNCTION()
        virtual void Tick(float deltaTime);
        LIBEFUNCTION(Property)
        bool IsTickEnabled() const noexcept;

        LIBEFUNCTION(Property)
        void SetTickEnabled(bool enabled) noexcept;

        // Borrowed attachment metadata; retain application relationships with WeakPtr.
        Scene* GetScene() noexcept;
        const Scene* GetScene() const noexcept;

        Transformf& GetTransform() noexcept;
        const Transformf& GetTransform() const noexcept;
        LIBEFUNCTION(Property, Name=Transform)
        Transformf GetScriptTransform() const noexcept
        {
            return GetTransform();
        }
        LIBEFUNCTION(Property)
        void SetTransform(const Transformf& transform) noexcept;

        LIBEFUNCTION(Property)
        SharedPtr<Actor> GetParent() noexcept;
        SharedPtr<const Actor> GetParent() const noexcept;
        // Actors must belong to the same scene. Reparenting preserves the local transform.
        LIBEFUNCTION()
        void SetParent(const SharedPtr<Actor>& parent);
        // Position is the final child index; positions beyond the end append. A null parent detaches.
        void SetParentAt(const SharedPtr<Actor>& parent, std::size_t position);
        LIBEFUNCTION(Property)
        int GetChildCount() const noexcept;
        LIBEFUNCTION()
        SharedPtr<Actor> GetChild(int index) noexcept;
        std::span<const WeakPtr<Actor>> GetChildren() const noexcept;

        LIBEFUNCTION(Property)
        Matrix4x4f GetWorldMatrix() const;
        LIBEFUNCTION(Property)
        Vector3f GetWorldPosition() const;
        LIBEFUNCTION(Property)
        Quaternionf GetWorldRotation() const;

        // Converts world coordinates to the space in which this Actor's local position is stored.
        // Returns identity at the scene root and throws std::domain_error for a non-invertible parent chain.
        Matrix4x4f GetWorldToParentMatrix() const;
        void TranslateWorld(const Vector3f& displacement);

        SharedRef<Component> AddComponent(const Type& type);
        SharedPtr<Component> GetComponent(const Type& type);
        SharedPtr<const Component> GetComponent(const Type& type) const;

        LIBEFUNCTION()
        SharedRef<Component> AddNativeComponent(const Type& type);
        LIBEFUNCTION()
        SharedPtr<Component> GetNativeComponent(const Type& type);

        // Attach an already constructed, detached component without replacing its identity.
        LIBEFUNCTION()
        void AttachComponent(const SharedRef<Component>& component);
        void AttachComponentAt(const SharedRef<Component>& component, std::size_t attachmentIndex);

        // Continue a native-type query in slot order; empty previous starts the query.
        LIBEFUNCTION()
        SharedPtr<Component> FindNextComponent(const Type& type, const SharedPtr<Component>& previous);

        template<class ComponentType, class... Arguments>
            requires std::derived_from<ComponentType, Component> && std::constructible_from<ComponentType, Arguments...>
        SharedRef<ComponentType> AddComponent(Arguments&&... arguments)
        {
            const ComponentScope scope(*this);
            if (!scope.IsActive())
            {
                throw std::logic_error("Cannot add components to an unavailable or cleaning Actor.");
            }

            auto component = MakeShared<ComponentType>(std::forward<Arguments>(arguments)...);
            InsertComponent(component);
            return component;
        }

        template<std::derived_from<Component> ComponentType>
        SharedPtr<ComponentType> GetComponent() noexcept
        {
            return dynamic_pointer_cast<ComponentType>(FindComponentMatching([](Component& component) noexcept
            {
                return dynamic_cast<ComponentType*>(&component) != nullptr;
            }));
        }

        template<std::derived_from<Component> ComponentType>
        SharedPtr<const ComponentType> GetComponent() const noexcept
        {
            return dynamic_pointer_cast<const ComponentType>(FindComponentMatching([](const Component& component) noexcept
            {
                return dynamic_cast<const ComponentType*>(&component) != nullptr;
            }));
        }

        bool ContainsComponent(const SharedPtr<const Component>& component) const noexcept;
        std::size_t GetComponentCount() const noexcept;
        // Changes when the live component list changes on the owning thread.
        uint64_t GetComponentRevision() const noexcept;
        LIBEFUNCTION()
        bool RemoveComponent(const SharedPtr<Component>& component) noexcept;
        LIBEFUNCTION()
        void ClearComponents() noexcept;

        enum class ComponentOrder
        {
            Registry,
            Attachment,
        };

        template<class Visitor>
            requires std::invocable<Visitor&, Component&>
        void ForEachComponent(Visitor&& visitor, ComponentOrder order = ComponentOrder::Registry)
        {
            const ComponentScope scope(*this);
            if (!scope.IsActive())
            {
                throw std::logic_error("Cannot visit components of an unavailable or cleaning Actor.");
            }

            const auto snapshot = SnapshotComponents(order);
            for (const auto& reference : snapshot)
            {
                if (auto* component = reference.Get())
                {
                    std::invoke(visitor, *component);
                }
            }
        }

        template<class Visitor>
            requires std::invocable<Visitor&, const Component&>
        void ForEachComponent(Visitor&& visitor, ComponentOrder order = ComponentOrder::Registry) const
        {
            const ComponentScope scope(*this);
            if (!scope.IsActive())
            {
                throw std::logic_error("Cannot visit components of an unavailable or cleaning Actor.");
            }

            const auto snapshot = SnapshotComponents(order);
            for (const auto& reference : snapshot)
            {
                if (const auto* component = reference.Get())
                {
                    std::invoke(visitor, *component);
                }
            }
        }

        LIBEFUNCTION()
        void RegisterSceneEvent(int id, int schema);

    private:
        LIBEPROPERTY()
        String m_name;
        LIBEPROPERTY()
        bool m_isActive = true;
        LIBEPROPERTY()
        bool m_isTickEnabled = false;
        friend class Scene;
        friend class Component;
        bool InvalidateComponent(Component& component) noexcept;
        class ENGINE_API ComponentScope final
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
        void InsertComponent(const SharedRef<Component>& component);
        SharedPtr<Component> FindComponentMatching(bool (*match)(Component&) noexcept) noexcept;
        SharedPtr<const Component> FindComponentMatching(bool (*match)(const Component&) noexcept) const noexcept;
        std::vector<SharedPtr<Component>> SnapshotComponents(ComponentOrder order = ComponentOrder::Registry) const;
        void MarkAllComponents() const noexcept;
        void FlushComponents() const noexcept;
        void PrepareForDestroy() noexcept;
        void DetachFromParent() noexcept;

        struct ComponentState;
        std::unique_ptr<ComponentState> m_components;
        mutable std::size_t m_componentDepth = 0;
        mutable bool m_isFlushingComponents = false;
        bool m_isDestroying = false;
        Scene* m_scene = nullptr;
        uint32_t m_sceneIndex = 0;
        WeakPtr<Actor> m_parent;
        std::vector<WeakPtr<Actor>> m_children;
        LIBEPROPERTY()
        Transformf m_transform;
    };
    LIBE_END_HOST_API
}
