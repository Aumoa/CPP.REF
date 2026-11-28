#include "Scene.h"

#include <cmath>
#include <limits>
#include <stdexcept>

namespace libe
{
    namespace
    {
        constexpr uint32_t kInvalidIndex = std::numeric_limits<uint32_t>::max();
    }

    struct Scene::State
    {
        struct Slot
        {
            SharedPtr<Actor> Value;
            std::optional<ObjectBorrow<Actor>> Lifetime;
            uint32_t Next = kInvalidIndex;
            bool IsPendingDestroy = false;
        };

        std::vector<Slot> Slots;
        std::size_t ActorCount = 0;
        std::size_t IterationDepth = 0;
        uint32_t FirstFree = kInvalidIndex;
        uint32_t FirstPending = kInvalidIndex;
        bool IsFlushing = false;
        bool IsClosing = false;
        bool IsTicking = false;

        void MarkForDestroy(uint32_t index) noexcept
        {
            auto& slot = Slots[index];
            slot.IsPendingDestroy = true;
            slot.Next = FirstPending;
            FirstPending = index;
            --ActorCount;
            slot.Value.Destroy();
        }
    };

    Scene::Scene()
        : m_state(std::make_unique<State>())
    {
    }

    Scene::~Scene() noexcept
    {
        m_state->IsClosing = true;
        Clear();
    }

    void Scene::OnDestroy() noexcept
    {
        m_state->IsClosing = true;
        for (std::size_t index = 0; index < m_state->Slots.size(); ++index)
        {
            const auto& slot = m_state->Slots[index];
            if (slot.Value && !slot.IsPendingDestroy)
            {
                m_state->MarkForDestroy(static_cast<uint32_t>(index));
            }
        }

        if (m_state->IterationDepth == 0 && !m_state->IsFlushing)
        {
            FlushPending();
        }
    }

    void Scene::EnsureCanCreate() const
    {
        if (m_state->IsFlushing || m_state->IsClosing)
        {
            throw std::logic_error("Cannot create actors during Scene destruction/cleanup.");
        }
    }

    SharedRef<Actor> Scene::CreateActor(const Type& type)
    {
        return CreateNativeActor(type);
    }

    SharedRef<Actor> Scene::CreateNativeActor(const Type& type)
    {
        const auto lifetime = BorrowLifetime();
        EnsureCanCreate();
        if (!Actor::StaticType()->IsAssignableFrom(type))
        {
            throw std::invalid_argument("The requested type must derive from Actor.");
        }

        auto actor = static_pointer_cast<Actor>(type.CreateInstance());
        AddActor(actor);
        return actor;
    }

    void Scene::AddActor(const SharedRef<Actor>& actor)
    {
        const auto lifetime = BorrowLifetime();
        EnsureCanCreate();
        if (actor->m_scene != nullptr)
        {
            throw std::invalid_argument("The Actor already belongs to a Scene.");
        }

        uint32_t index = m_state->FirstFree;
        if (index == kInvalidIndex)
        {
            if (m_state->Slots.size() >= kInvalidIndex)
            {
                throw std::length_error("Scene actor capacity is exhausted.");
            }

            index = static_cast<uint32_t>(m_state->Slots.size());
            m_state->Slots.emplace_back();
        }
        else
        {
            m_state->FirstFree = m_state->Slots[index].Next;
        }

        auto& slot = m_state->Slots[index];
        actor->m_scene = this;
        actor->m_sceneIndex = index;
        slot.Lifetime.emplace(actor.Borrow());
        slot.Value = actor;
        slot.Next = kInvalidIndex;
        slot.IsPendingDestroy = false;
        ++m_state->ActorCount;
    }

    bool Scene::ContainsActor(const SharedPtr<const Actor>& actor) const noexcept
    {
        const auto* pointer = actor.Get();
        return pointer != nullptr && pointer->m_scene == this && !m_state->IsClosing;
    }

    std::size_t Scene::GetActorCount() const noexcept
    {
        return m_state->ActorCount;
    }

    bool Scene::DestroyActor(const SharedPtr<Actor>& actor) noexcept
    {
        auto* const pointer = actor.Get();
        return !m_state->IsFlushing && pointer != nullptr && pointer->m_scene == this && InvalidateActor(*pointer);
    }

    bool Scene::InvalidateActor(Actor& actor) noexcept
    {
        const auto lifetime = BorrowLifetime();
        const auto index = actor.m_sceneIndex;
        if (actor.m_scene != this || index >= m_state->Slots.size())
        {
            return false;
        }

        const auto& slot = m_state->Slots[index];
        if (!slot.Lifetime || slot.IsPendingDestroy)
        {
            return false;
        }

        m_state->MarkForDestroy(index);
        if (m_state->IterationDepth == 0 && !m_state->IsFlushing)
        {
            FlushPending();
        }

        return true;
    }

    void Scene::Clear() noexcept
    {
        const auto lifetime = BorrowLifetime();
        if (m_state->IsFlushing)
        {
            return;
        }

        for (std::size_t index = 0; index < m_state->Slots.size(); ++index)
        {
            const auto& slot = m_state->Slots[index];
            if (slot.Value && !slot.IsPendingDestroy)
            {
                m_state->MarkForDestroy(static_cast<uint32_t>(index));
            }
        }

        if (m_state->IterationDepth == 0)
        {
            FlushPending();
        }
    }

    bool Scene::HasTickableObjects() const
    {
        bool enabled = false;
        ForEachActor([&](const Actor& actor)
        {
            if (enabled || !actor.IsActive())
            {
                return;
            }

            enabled |= actor.IsTickEnabled();
            actor.ForEachComponent([&](const Component& component)
            {
                enabled |= component.IsTickEnabled();
            });
        });
        return enabled;
    }

    void Scene::Tick(float deltaTime)
    {
        if (!std::isfinite(deltaTime) || deltaTime < 0.0f)
        {
            throw std::invalid_argument("Tick delta time must be finite and nonnegative.");
        }

        if (m_state->IsTicking)
        {
            throw std::logic_error("A Scene cannot tick recursively.");
        }

        const IterationScope iteration(*this);
        struct TickScope final
        {
            explicit TickScope(bool& ticking) noexcept : Ticking(ticking)
            {
                Ticking = true;
            }

            ~TickScope() noexcept
            {
                Ticking = false;
            }

            bool& Ticking;
        };
        const TickScope tickScope(m_state->IsTicking);

        struct TickEntry final
        {
            SharedPtr<Actor> Reference;
            std::vector<SharedPtr<Component>> Components;
        };
        std::vector<TickEntry> entries;
        for (const auto& reference : SnapshotActors())
        {
            auto* actor = reference.Get();
            entries.push_back(TickEntry
            {
                reference, actor->SnapshotComponents(),
            });
        }

        for (const auto& entry : entries)
        {
            auto* actor = entry.Reference.Get();
            if (actor == nullptr || !actor->IsActive())
            {
                continue;
            }

            const Actor::ComponentScope scope(*actor);
            if (!scope.IsActive())
            {
                continue;
            }

            if (actor->IsTickEnabled())
            {
                actor->Tick(deltaTime);
            }

            for (const auto& reference : entry.Components)
            {
                if (!actor->IsActive())
                {
                    break;
                }
                if (auto* component = reference.Get(); component != nullptr && component->IsTickEnabled())
                {
                    component->Tick(deltaTime);
                }
            }
        }
    }

    void Scene::FlushPending() const noexcept
    {
        m_state->IsFlushing = true;
        while (m_state->FirstPending != kInvalidIndex)
        {
            const auto index = m_state->FirstPending;
            auto& slot = m_state->Slots[index];
            m_state->FirstPending = slot.Next;
            auto reference = std::move(slot.Value);
            auto lifetime = std::move(slot.Lifetime);
            slot.Lifetime.reset();
            auto* actor = lifetime->operator->();
            slot.IsPendingDestroy = false;
            slot.Next = m_state->FirstFree;
            m_state->FirstFree = index;

            actor->PrepareForDestroy();
            actor->m_scene = nullptr;
            actor->m_sceneIndex = 0;
            lifetime.reset();
            reference.Reset();
        }

        m_state->IsFlushing = false;
    }

    Scene::IterationScope::IterationScope(const Scene& scene)
        : m_scene(scene)
        , m_lifetime(scene.BorrowLifetime())
    {
        if (scene.m_state->IsFlushing || scene.m_state->IsClosing)
        {
            throw std::logic_error("Cannot iterate during Scene destruction/cleanup.");
        }

        ++scene.m_state->IterationDepth;
    }

    Scene::IterationScope::~IterationScope() noexcept
    {
        m_scene.EndActorBorrow();
    }

    bool Scene::TryBeginActorBorrow(const Actor& actor) const noexcept
    {
        if (m_state->IsFlushing || m_state->IsClosing || actor.m_scene != this || !m_state->Slots[actor.m_sceneIndex].Value)
        {
            return false;
        }

        ++m_state->IterationDepth;
        return true;
    }

    void Scene::EndActorBorrow() const noexcept
    {
        if (--m_state->IterationDepth == 0)
        {
            FlushPending();
        }
    }

    std::vector<SharedPtr<Actor>> Scene::SnapshotActors() const
    {
        std::vector<SharedPtr<Actor>> snapshot;
        snapshot.reserve(m_state->ActorCount);
        for (std::size_t index = 0; index < m_state->Slots.size(); ++index)
        {
            const auto& slot = m_state->Slots[index];
            if (slot.Value && !slot.IsPendingDestroy)
            {
                snapshot.push_back(slot.Value);
            }
        }

        return snapshot;
    }
}
