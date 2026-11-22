#include "Actor.h"
#include "Scene.h"

#include <limits>

namespace libe
{
    namespace
    {
        constexpr uint32_t kInvalidComponent = std::numeric_limits<uint32_t>::max();
    }

    struct Actor::ComponentState
    {
        struct Slot
        {
            SharedPtr<Component> Value;
            std::optional<ObjectBorrow<Component>> Lifetime;
            uint32_t Next = kInvalidComponent;
            bool IsPendingRemove = false;
        };

        std::vector<Slot> Slots;
        std::size_t Count = 0;
        uint32_t FirstFree = kInvalidComponent;
        uint32_t FirstPending = kInvalidComponent;

        void MarkForRemove(uint32_t index) noexcept
        {
            auto& slot = Slots[index];
            slot.IsPendingRemove = true;
            slot.Next = FirstPending;
            FirstPending = index;
            --Count;
            slot.Value.Destroy();
        }
    };

    Actor::Actor() noexcept = default;

    Actor::~Actor() noexcept
    {
        PrepareForDestroy();
    }

    void Actor::Tick(float deltaTime)
    {
        (void)deltaTime;
    }

    bool Actor::IsTickEnabled() const noexcept
    {
        return m_isTickEnabled;
    }

    void Actor::SetTickEnabled(bool enabled) noexcept
    {
        m_isTickEnabled = enabled;
    }

    Scene* Actor::GetScene() noexcept
    {
        return m_scene;
    }

    const Scene* Actor::GetScene() const noexcept
    {
        return m_scene;
    }

    Transformf& Actor::GetTransform() noexcept
    {
        return m_transform;
    }

    const Transformf& Actor::GetTransform() const noexcept
    {
        return m_transform;
    }

    void Actor::SetTransform(const Transformf& transform) noexcept
    {
        m_transform = transform;
    }

    Actor::ComponentScope::ComponentScope(const Actor& owner) noexcept
        : m_owner(owner)
        , m_ownerLifetime(owner.BorrowLifetime())
    {
        if (owner.m_isDestroying || owner.m_isFlushingComponents)
        {
            return;
        }

        m_scene = owner.m_scene;
        if (m_scene != nullptr && !m_scene->TryBeginActorBorrow(owner))
        {
            return;
        }

        if (m_scene != nullptr)
        {
            m_sceneLifetime = m_scene->BorrowLifetime();
        }

        ++owner.m_componentDepth;
        m_isActive = true;
    }

    Actor::ComponentScope::~ComponentScope() noexcept
    {
        if (!m_isActive)
        {
            return;
        }

        if (--m_owner.m_componentDepth == 0 && (!m_owner.m_isDestroying || m_owner.m_scene == nullptr))
        {
            m_owner.FlushComponents();
        }

        // This may destroy the owner. Do not access m_owner afterward.
        if (m_scene != nullptr)
        {
            m_scene->EndActorBorrow();
        }
    }

    bool Actor::CanAccessComponents() const noexcept
    {
        return !m_isDestroying;
    }

    void Actor::InsertComponent(SharedPtr<Component> component)
    {
        if (!CanAccessComponents())
        {
            throw std::logic_error("Component constructor invalidated its Actor.");
        }

        if (!m_components)
        {
            m_components = std::make_unique<ComponentState>();
        }

        auto index = m_components->FirstFree;
        if (index == kInvalidComponent)
        {
            if (m_components->Slots.size() >= kInvalidComponent)
            {
                throw std::length_error("Actor component capacity is exhausted.");
            }

            index = static_cast<uint32_t>(m_components->Slots.size());
            m_components->Slots.emplace_back();
        }
        else
        {
            m_components->FirstFree = m_components->Slots[index].Next;
        }

        auto& slot = m_components->Slots[index];
        component->m_owner = this;
        component->m_ownerIndex = index;
        slot.Lifetime.emplace(component.Borrow());
        slot.Value = std::move(component);
        slot.IsPendingRemove = false;
        slot.Next = kInvalidComponent;
        ++m_components->Count;
    }

    const SharedPtr<Component>* Actor::FindComponentReference(const Component& component) const noexcept
    {
        if (!CanAccessComponents() || component.m_owner != this)
        {
            return nullptr;
        }

        const auto& reference = m_components->Slots[component.m_ownerIndex].Value;
        return reference ? &reference : nullptr;
    }

    SharedPtr<Component> Actor::GetComponentReference(const Component& component) noexcept
    {
        const auto* reference = FindComponentReference(component);
        return reference != nullptr ? *reference : SharedPtr<Component>();
    }

    SharedPtr<const Component> Actor::GetComponentReference(const Component& component) const noexcept
    {
        const auto* reference = FindComponentReference(component);
        return reference != nullptr ? SharedPtr<const Component>(*reference) : SharedPtr<const Component>();
    }

    bool Actor::ContainsComponent(const SharedPtr<const Component>& component) const noexcept
    {
        const auto* pointer = component.Get();
        return CanAccessComponents() && pointer != nullptr && pointer->m_owner == this;
    }

    std::size_t Actor::GetComponentCount() const noexcept
    {
        return CanAccessComponents() && m_components ? m_components->Count : 0;
    }

    SharedPtr<Component> Actor::FindComponentMatching(bool (*match)(Component&) noexcept) noexcept
    {
        if (CanAccessComponents() && m_components)
        {
            for (auto& slot : m_components->Slots)
            {
                if (slot.Value && !slot.IsPendingRemove)
                {
                    if (match(*slot.Value))
                    {
                        return slot.Value;
                    }
                }
            }
        }

        return nullptr;
    }

    SharedPtr<const Component> Actor::FindComponentMatching(bool (*match)(const Component&) noexcept) const noexcept
    {
        if (CanAccessComponents() && m_components)
        {
            for (const auto& slot : m_components->Slots)
            {
                if (slot.Value && !slot.IsPendingRemove)
                {
                    if (match(*slot.Value))
                    {
                        return slot.Value;
                    }
                }
            }
        }

        return nullptr;
    }

    bool Actor::RemoveComponent(const SharedPtr<Component>& component) noexcept
    {
        if (m_isFlushingComponents || !CanAccessComponents())
        {
            return false;
        }

        auto* const pointer = component.Get();
        return pointer != nullptr && pointer->m_owner == this && InvalidateComponent(*pointer);
    }

    bool Actor::InvalidateComponent(Component& component) noexcept
    {
        const ComponentScope scope(*this);
        const auto index = component.m_ownerIndex;
        if (!m_components || component.m_owner != this || index >= m_components->Slots.size())
        {
            return false;
        }

        const auto& slot = m_components->Slots[index];
        if (!slot.Lifetime || slot.IsPendingRemove)
        {
            return false;
        }

        m_components->MarkForRemove(index);
        return true;
    }

    void Actor::MarkAllComponents() const noexcept
    {
        if (m_components)
        {
            for (std::size_t index = 0; index < m_components->Slots.size(); ++index)
            {
                const auto& slot = m_components->Slots[index];
                if (slot.Value && !slot.IsPendingRemove)
                {
                    m_components->MarkForRemove(static_cast<uint32_t>(index));
                }
            }
        }
    }

    void Actor::ClearComponents() noexcept
    {
        const ComponentScope scope(*this);
        if (scope.IsActive())
        {
            MarkAllComponents();
        }
    }

    void Actor::FlushComponents() const noexcept
    {
        if (!m_components)
        {
            return;
        }

        m_isFlushingComponents = true;
        while (m_components->FirstPending != kInvalidComponent)
        {
            const auto index = m_components->FirstPending;
            auto& slot = m_components->Slots[index];
            m_components->FirstPending = slot.Next;
            auto reference = std::move(slot.Value);
            auto lifetime = std::move(slot.Lifetime);
            slot.Lifetime.reset();
            auto* component = lifetime->operator->();
            slot.IsPendingRemove = false;
            slot.Next = m_components->FirstFree;
            m_components->FirstFree = index;

            component->m_owner = nullptr;
            component->m_ownerIndex = 0;
            lifetime.reset();
            reference.Reset();
        }

        m_isFlushingComponents = false;
    }

    std::vector<SharedPtr<Component>> Actor::SnapshotComponents() const
    {
        std::vector<SharedPtr<Component>> snapshot;
        snapshot.reserve(GetComponentCount());
        if (m_components)
        {
            for (std::size_t index = 0; index < m_components->Slots.size(); ++index)
            {
                const auto& slot = m_components->Slots[index];
                if (slot.Value && !slot.IsPendingRemove)
                {
                    snapshot.push_back(slot.Value);
                }
            }
        }

        return snapshot;
    }

    void Actor::OnDestroy() noexcept
    {
        m_isDestroying = true;
        if (m_scene != nullptr)
        {
            m_scene->InvalidateActor(*this);
        }

        MarkAllComponents();
        if (m_componentDepth == 0 && m_scene == nullptr && !m_isFlushingComponents)
        {
            FlushComponents();
        }
    }

    void Actor::PrepareForDestroy() noexcept
    {
        m_isDestroying = true;
        MarkAllComponents();
        FlushComponents();
    }

}
