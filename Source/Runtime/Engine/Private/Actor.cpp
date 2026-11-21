#include "Actor.h"
#include "Scene.h"

#include <atomic>
#include <limits>

namespace libe
{
    namespace
    {
        constexpr uint32_t kInvalidComponent = std::numeric_limits<uint32_t>::max();

        uint64_t AllocateComponentOwnerId()
        {
            static std::atomic<uint64_t> nextId(1);
            auto value = nextId.load(std::memory_order_relaxed);
            for (;;)
            {
                if (value == std::numeric_limits<uint64_t>::max())
                {
                    throw std::overflow_error("Component owner identity space is exhausted.");
                }

                if (nextId.compare_exchange_weak(value, value + 1, std::memory_order_relaxed))
                {
                    return value;
                }
            }
        }
    }

    struct Actor::ComponentState
    {
        struct Slot
        {
            SharedPtr<Component> Value;
            std::optional<ObjectBorrow<Component>> Lifetime;
            uint32_t Generation = 1;
            uint32_t Next = kInvalidComponent;
            bool IsPendingRemove = false;
        };

        explicit ComponentState(uint64_t id) noexcept
            : Id(id)
        {
        }

        const uint64_t Id;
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

    ActorHandle Actor::GetHandle() const noexcept
    {
        return m_handle;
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
        if (m_scene != nullptr && !m_scene->TryBeginActorBorrow(owner.m_handle))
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
        return !m_isDestroying && (m_scene == nullptr || m_scene->IsAlive(m_handle));
    }

    ComponentHandle Actor::InsertComponent(SharedPtr<Component> component)
    {
        if (!CanAccessComponents())
        {
            throw std::logic_error("Component constructor invalidated its Actor.");
        }

        if (!m_components)
        {
            m_components = std::make_unique<ComponentState>(AllocateComponentOwnerId());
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
        const ComponentHandle handle(m_components->Id, index, slot.Generation);
        component->m_owner = this;
        component->m_handle = handle;
        slot.Lifetime.emplace(component.Borrow());
        slot.Value = std::move(component);
        slot.IsPendingRemove = false;
        slot.Next = kInvalidComponent;
        ++m_components->Count;
        return handle;
    }

    Component* Actor::FindComponent(ComponentHandle handle) noexcept
    {
        return const_cast<Component*>(std::as_const(*this).FindComponent(handle));
    }

    const Component* Actor::FindComponent(ComponentHandle handle) const noexcept
    {
        if (!CanAccessComponents() || !m_components || handle.m_ownerId != m_components->Id ||
            handle.m_index >= m_components->Slots.size())
        {
            return nullptr;
        }

        const auto& slot = m_components->Slots[handle.m_index];
        return slot.Generation == handle.m_generation && !slot.IsPendingRemove ? slot.Value.Get() : nullptr;
    }

    SharedPtr<Component> Actor::GetComponentReference(ComponentHandle handle) noexcept
    {
        return IsComponentAlive(handle) ? m_components->Slots[handle.m_index].Value : SharedPtr<Component>();
    }

    SharedPtr<const Component> Actor::GetComponentReference(ComponentHandle handle) const noexcept
    {
        return IsComponentAlive(handle)
            ? SharedPtr<const Component>(m_components->Slots[handle.m_index].Value) : SharedPtr<const Component>();
    }

    bool Actor::IsComponentAlive(ComponentHandle handle) const noexcept
    {
        return FindComponent(handle) != nullptr;
    }

    std::size_t Actor::GetComponentCount() const noexcept
    {
        return CanAccessComponents() && m_components ? m_components->Count : 0;
    }

    void* Actor::FindComponentMatching(void* (*match)(Component&) noexcept) noexcept
    {
        if (CanAccessComponents() && m_components)
        {
            for (auto& slot : m_components->Slots)
            {
                if (slot.Value && !slot.IsPendingRemove)
                {
                    if (auto* result = match(*slot.Value))
                    {
                        return result;
                    }
                }
            }
        }

        return nullptr;
    }

    const void* Actor::FindComponentMatching(const void* (*match)(const Component&) noexcept) const noexcept
    {
        if (CanAccessComponents() && m_components)
        {
            for (const auto& slot : m_components->Slots)
            {
                if (slot.Value && !slot.IsPendingRemove)
                {
                    if (const auto* result = match(*slot.Value))
                    {
                        return result;
                    }
                }
            }
        }

        return nullptr;
    }

    bool Actor::RemoveComponent(ComponentHandle handle) noexcept
    {
        if (m_isFlushingComponents || !CanAccessComponents())
        {
            return false;
        }

        return InvalidateComponent(handle);
    }

    bool Actor::InvalidateComponent(ComponentHandle handle) noexcept
    {
        const ComponentScope scope(*this);
        if (!m_components || handle.m_ownerId != m_components->Id ||
            handle.m_index >= m_components->Slots.size())
        {
            return false;
        }

        const auto& slot = m_components->Slots[handle.m_index];
        if (slot.Generation != handle.m_generation || !slot.Lifetime || slot.IsPendingRemove)
        {
            return false;
        }

        m_components->MarkForRemove(handle.m_index);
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
            slot.Next = kInvalidComponent;
            if (slot.Generation != std::numeric_limits<uint32_t>::max())
            {
                ++slot.Generation;
                slot.Next = m_components->FirstFree;
                m_components->FirstFree = index;
            }

            component->m_owner = nullptr;
            component->m_handle = ComponentHandle();
            lifetime.reset();
            reference.Reset();
        }

        m_isFlushingComponents = false;
    }

    std::vector<ComponentHandle> Actor::SnapshotComponents() const
    {
        std::vector<ComponentHandle> snapshot;
        snapshot.reserve(GetComponentCount());
        if (m_components)
        {
            for (std::size_t index = 0; index < m_components->Slots.size(); ++index)
            {
                const auto& slot = m_components->Slots[index];
                if (slot.Value && !slot.IsPendingRemove)
                {
                    snapshot.push_back(ComponentHandle(m_components->Id, static_cast<uint32_t>(index), slot.Generation));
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
            m_scene->InvalidateActor(m_handle);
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
