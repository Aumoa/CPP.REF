#include "Actor.h"
#include "Archive.h"
#include "Scene.h"

#include <algorithm>
#include <limits>
#include <type_traits>

namespace libe
{

    SharedPtr<GameViewport> Actor::GetGameViewport() noexcept
    {
        return GetScene() ? GetScene()->GetGameViewport() : nullptr;
    }

    void Actor::BeginPlay()
    {
    }

    void Actor::EndPlay()
    {
    }

    void Actor::RegisterSceneEvent(int id, int schema)
    {
        if (!m_scene)
        {
            throw std::logic_error("Scene event receivers must belong to a playing scene.");
        }
        m_scene->RegisterSceneEvent(*this, id, schema);
    }

    void Actor::DeliverSceneEvent(int, const ScenePropertyBytes&)
    {
    }

    void Actor::OnPointerPressed(const Vector3f&, const Vector3f&)
    {
    }

    SharedPtr<Scene> Actor::GetOwningScene() noexcept
    {
        auto* scene = GetScene();
        return scene ? scene->AsRef().AsPtr() : nullptr;
    }

    String Actor::GetScriptName() const
    {
        return GetName();
    }

    void Actor::SetScriptName(const ScriptText& name)
    {
        SetName(name.Value);
    }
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
            uint64_t AttachmentRevision = 0;
            uint32_t Next = kInvalidComponent;
            bool IsPendingRemove = false;
        };

        std::vector<Slot> Slots;
        std::size_t Count = 0;
        uint64_t Revision = 0;
        uint32_t FirstFree = kInvalidComponent;
        uint32_t FirstPending = kInvalidComponent;

        template<class Self, class Predicate>
        auto Find(this Self& self, Predicate match) noexcept
        {
            using View = std::conditional_t<std::is_const_v<Self>, const Component, Component>;
            for (auto& slot : self.Slots)
            {
                auto* component = static_cast<View*>(slot.Value.Get());
                if (component != nullptr && !slot.IsPendingRemove && match(*component))
                {
                    return SharedPtr<View>(slot.Value);
                }
            }
            return SharedPtr<View>(nullptr);
        }

        void MarkForRemove(uint32_t index) noexcept
        {
            auto& slot = Slots[index];
            slot.IsPendingRemove = true;
            slot.Next = FirstPending;
            FirstPending = index;
            --Count;
            ++Revision;
            slot.Value.Destroy();
        }
    };

    Actor::Actor() noexcept = default;

    Actor::~Actor() noexcept
    {
        PrepareForDestroy();
    }

    const String& Actor::GetName() const noexcept
    {
        return m_name;
    }

    void Actor::SetName(String name) noexcept
    {
        m_name = std::move(name);
    }

    bool Actor::IsActive() const noexcept
    {
        return m_isActive;
    }

    void Actor::SetActive(bool active) noexcept
    {
        m_isActive = active;
    }

    bool Actor::IsActiveInHierarchy() const noexcept
    {
        if (!IsActive())
        {
            return false;
        }

        for (auto parent = GetParent(); parent; parent = std::as_const(*parent).GetParent())
        {
            if (!parent->IsActive())
            {
                return false;
            }
        }
        return true;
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

    SharedPtr<Actor> Actor::GetParent() noexcept
    {
        return m_parent.Lock();
    }

    SharedPtr<const Actor> Actor::GetParent() const noexcept
    {
        return m_parent.Lock();
    }

    void Actor::SetParent(const SharedPtr<Actor>& parent)
    {
        if (parent != GetParent())
        {
            SetParentAt(parent, std::numeric_limits<std::size_t>::max());
        }
    }

    void Actor::SetParentAt(const SharedPtr<Actor>& parent, std::size_t position)
    {
        if (parent && parent == GetParent())
        {
            auto& children = parent->m_children;
            const auto current = std::ranges::find_if(children, [this](const WeakPtr<Actor>& child)
            {
                return child.Lock().Get() == this;
            });
            check(current != children.end());
            const auto target = children.begin() + std::min(position, children.size() - 1);
            if (current < target)
            {
                std::rotate(current, current + 1, target + 1);
            }
            else if (current > target)
            {
                std::rotate(target, current, current + 1);
            }
            return;
        }
        if (parent)
        {
            if (!m_scene || !m_scene->ContainsActor(parent) || m_isDestroying)
            {
                throw std::invalid_argument("A parent and child must be live actors in the same scene.");
            }
            for (auto ancestor = parent; ancestor; ancestor = ancestor->GetParent())
            {
                if (ancestor.Get() == this)
                {
                    throw std::invalid_argument("An Actor cannot be parented to itself or a descendant.");
                }
            }
            auto& children = parent->m_children;
            children.emplace(children.begin() + std::min(position, children.size()), AsRef());
        }

        DetachFromParent();
        m_parent = parent;
    }

    void Actor::DetachFromParent() noexcept
    {
        if (const auto parent = m_parent.Lock())
        {
            std::erase_if(parent->m_children, [this](const WeakPtr<Actor>& child)
            {
                const auto actor = child.Lock();
                return !actor || actor.Get() == this;
            });
        }
        m_parent.Reset();
    }

    int Actor::GetChildCount() const noexcept
    {
        return static_cast<int>(m_children.size());
    }

    SharedPtr<Actor> Actor::GetChild(int index) noexcept
    {
        return index < 0 || std::cmp_greater_equal(index, m_children.size())
            ? nullptr : m_children[index].Lock();
    }

    std::span<const WeakPtr<Actor>> Actor::GetChildren() const noexcept
    {
        return m_children;
    }

    Matrix4x4f Actor::GetWorldMatrix() const
    {
        auto world = m_transform.GetMatrix();
        for (auto parent = GetParent(); parent; parent = std::as_const(*parent).GetParent())
        {
            world = world * parent->m_transform.GetMatrix();
        }
        return world;
    }

    Vector3f Actor::GetWorldPosition() const
    {
        const auto parent = GetParent();
        return parent ? parent->GetWorldMatrix().TransformPoint(m_transform.Position) : m_transform.Position;
    }

    Quaternionf Actor::GetWorldRotation() const
    {
        auto world = m_transform.Rotation.Normalized();
        for (auto parent = GetParent(); parent; parent = std::as_const(*parent).GetParent())
        {
            world = parent->m_transform.Rotation.Normalized() * world;
        }
        return world;
    }

    Matrix4x4f Actor::GetWorldToParentMatrix() const
    {
        auto parent = GetParent();
        if (!parent)
        {
            return Matrix4x4f::Identity();
        }

        auto parentToWorld = Matrix4x4f::Identity();
        for (; parent; parent = std::as_const(*parent).GetParent())
        {
            const auto& transform = parent->GetTransform();
            // Rounding during composition can hide an exactly singular ancestor.
            if (std::ranges::find(transform.Scale.Values, 0.0f) != transform.Scale.Values.end())
            {
                throw std::domain_error("Cannot convert world coordinates through an ancestor with zero scale.");
            }

            parentToWorld = parentToWorld * transform.GetMatrix();
        }

        return parentToWorld.Inverse();
    }

    void Actor::TranslateWorld(const Vector3f& displacement)
    {
        const auto localDisplacement = GetWorldToParentMatrix().TransformDirection(displacement);
        m_transform.Position += localDisplacement;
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

    void Actor::InsertComponent(const SharedRef<Component>& component)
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
        slot.Value = component;
        slot.IsPendingRemove = false;
        slot.Next = kInvalidComponent;
        ++m_components->Count;
        slot.AttachmentRevision = ++m_components->Revision;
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

    uint64_t Actor::GetComponentRevision() const noexcept
    {
        return m_components ? m_components->Revision : 0;
    }

    SharedRef<Component> Actor::AddComponent(const Type& type)
    {
        return AddNativeComponent(type);
    }

    SharedRef<Component> Actor::AddNativeComponent(const Type& type)
    {
        const ComponentScope scope(*this);
        if (!scope.IsActive())
        {
            throw std::logic_error("Cannot add components to an unavailable or cleaning Actor.");
        }
        if (!Component::StaticType()->IsAssignableFrom(type))
        {
            throw std::invalid_argument("The requested type must derive from Component.");
        }

        auto component = static_pointer_cast<Component>(type.CreateInstance());
        InsertComponent(component);
        return component;
    }

    SharedPtr<Component> Actor::GetComponent(const Type& type)
    {
        return GetNativeComponent(type);
    }

    SharedPtr<Component> Actor::GetNativeComponent(const Type& type)
    {
        if (!Component::StaticType()->IsAssignableFrom(type))
        {
            throw std::invalid_argument("The requested type must derive from Component.");
        }
        if (!CanAccessComponents() || !m_components)
        {
            return nullptr;
        }
        return m_components->Find([&type](const Component& component) noexcept
        {
            return type.IsAssignableFrom(*component.GetType());
        });
    }

    void Actor::AttachComponent(const SharedRef<Component>& component)
    {
        const ComponentScope scope(*this);
        if (!scope.IsActive())
        {
            throw std::logic_error("Cannot attach components to an unavailable or cleaning Actor.");
        }
        if (component->m_owner != nullptr)
        {
            throw std::invalid_argument("The Component already belongs to an Actor.");
        }

        InsertComponent(component);
    }

    void Actor::AttachComponentAt(const SharedRef<Component>& component, std::size_t attachmentIndex)
    {
        const auto previous = SnapshotComponents(ComponentOrder::Attachment);
        AttachComponent(component);

        // Shift the ordered stamps while keeping the registry slots and component identities.
        auto stamp = m_components->Slots[component->m_ownerIndex].AttachmentRevision;
        for (auto index = previous.size(); index > attachmentIndex; --index)
        {
            auto& other = m_components->Slots[previous[index - 1]->m_ownerIndex].AttachmentRevision;
            std::swap(stamp, other);
        }
        m_components->Slots[component->m_ownerIndex].AttachmentRevision = stamp;
    }

    SharedPtr<Component> Actor::FindNextComponent(const Type& type, const SharedPtr<Component>& previous)
    {
        if (!Component::StaticType()->IsAssignableFrom(type))
        {
            throw std::invalid_argument("The requested type must derive from Component.");
        }
        if (!CanAccessComponents() || !m_components)
        {
            return nullptr;
        }

        std::size_t start = 0;
        if (previous)
        {
            if (previous->m_owner != this)
            {
                throw std::invalid_argument("The previous Component must belong to this Actor.");
            }
            start = static_cast<std::size_t>(previous->m_ownerIndex) + 1;
        }

        for (auto index = start; index < m_components->Slots.size(); ++index)
        {
            const auto& slot = m_components->Slots[index];
            if (const auto* value = slot.Value.Get(); value != nullptr && !slot.IsPendingRemove &&
                type.IsAssignableFrom(*value->GetType()))
            {
                return slot.Value;
            }
        }

        return nullptr;
    }

    SharedPtr<const Component> Actor::GetComponent(const Type& type) const
    {
        if (!Component::StaticType()->IsAssignableFrom(type))
        {
            throw std::invalid_argument("The requested type must derive from Component.");
        }
        if (!CanAccessComponents() || !m_components)
        {
            return nullptr;
        }
        return std::as_const(*m_components).Find([&type](const Component& component) noexcept
        {
            return type.IsAssignableFrom(*component.GetType());
        });
    }

    SharedPtr<Component> Actor::FindComponentMatching(bool (*match)(Component&) noexcept) noexcept
    {
        return CanAccessComponents() && m_components ? m_components->Find(match) : nullptr;
    }

    SharedPtr<const Component> Actor::FindComponentMatching(bool (*match)(const Component&) noexcept) const noexcept
    {
        return CanAccessComponents() && m_components ? std::as_const(*m_components).Find(match) : nullptr;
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

    std::vector<SharedPtr<Component>> Actor::SnapshotComponents(ComponentOrder order) const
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

            if (order == ComponentOrder::Attachment)
            {
                std::ranges::sort(snapshot, {}, [this](const SharedPtr<Component>& entry)
                {
                    return m_components->Slots[entry.Get()->m_ownerIndex].AttachmentRevision;
                });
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
