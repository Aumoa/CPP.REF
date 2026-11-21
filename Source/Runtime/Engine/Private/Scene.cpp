#include "Scene.h"

#include <atomic>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace libe
{
    namespace
    {
        constexpr uint32_t kInvalidIndex = std::numeric_limits<uint32_t>::max();

        uint64_t AllocateSceneId()
        {
            static std::atomic<uint64_t> nextId(1);
            auto value = nextId.load(std::memory_order_relaxed);
            for (;;)
            {
                if (value == std::numeric_limits<uint64_t>::max())
                {
                    throw std::overflow_error("Scene identity space is exhausted.");
                }

                if (nextId.compare_exchange_weak(value, value + 1, std::memory_order_relaxed))
                {
                    return value;
                }
            }
        }
    }

    struct Scene::State
    {
        struct Slot
        {
            SharedPtr<Actor> Value;
            std::optional<ObjectBorrow<Actor>> Lifetime;
            uint32_t Generation = 1;
            uint32_t Next = kInvalidIndex;
            bool IsPendingDestroy = false;
        };

        explicit State(uint64_t id) noexcept
            : Id(id)
        {
        }

        const uint64_t Id;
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
        : m_state(std::make_unique<State>(AllocateSceneId()))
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

    ActorHandle Scene::AddActor(SharedPtr<Actor> actor)
    {
        EnsureCanCreate();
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
        const ActorHandle handle(m_state->Id, index, slot.Generation);
        actor->m_scene = this;
        actor->m_handle = handle;
        slot.Lifetime.emplace(actor.Borrow());
        slot.Value = std::move(actor);
        slot.Next = kInvalidIndex;
        slot.IsPendingDestroy = false;
        ++m_state->ActorCount;
        return handle;
    }

    Actor* Scene::FindActorInState(const State* state, ActorHandle handle) noexcept
    {
        if (handle.m_sceneId != state->Id || handle.m_index >= state->Slots.size())
        {
            return nullptr;
        }

        const auto& slot = state->Slots[handle.m_index];
        return slot.Generation == handle.m_generation && !slot.IsPendingDestroy ? slot.Value.Get() : nullptr;
    }

    SharedPtr<Actor> Scene::GetActorReference(ActorHandle handle) noexcept
    {
        return IsAlive(handle) ? m_state->Slots[handle.m_index].Value : SharedPtr<Actor>();
    }

    SharedPtr<const Actor> Scene::GetActorReference(ActorHandle handle) const noexcept
    {
        return IsAlive(handle) ? SharedPtr<const Actor>(m_state->Slots[handle.m_index].Value) : SharedPtr<const Actor>();
    }

    bool Scene::IsAlive(ActorHandle handle) const noexcept
    {
        return FindActor(handle) != nullptr;
    }

    std::size_t Scene::GetActorCount() const noexcept
    {
        return m_state->ActorCount;
    }

    bool Scene::DestroyActor(ActorHandle handle) noexcept
    {
        return !m_state->IsFlushing && InvalidateActor(handle);
    }

    bool Scene::InvalidateActor(ActorHandle handle) noexcept
    {
        const auto lifetime = BorrowLifetime();
        if (handle.m_sceneId != m_state->Id ||
            handle.m_index >= m_state->Slots.size())
        {
            return false;
        }

        const auto& slot = m_state->Slots[handle.m_index];
        if (slot.Generation != handle.m_generation || !slot.Lifetime || slot.IsPendingDestroy)
        {
            return false;
        }

        m_state->MarkForDestroy(handle.m_index);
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
            ActorHandle Handle;
            std::vector<ComponentHandle> Components;
        };
        std::vector<TickEntry> entries;
        for (const auto handle : SnapshotActors())
        {
            auto* actor = FindActor(handle);
            entries.push_back(TickEntry
            {
                handle, actor->SnapshotComponents(),
            });
        }

        for (const auto& entry : entries)
        {
            auto* actor = FindActor(entry.Handle);
            if (actor == nullptr)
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

            for (const auto handle : entry.Components)
            {
                if (auto* component = actor->FindComponent(handle); component != nullptr && component->IsTickEnabled())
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
            slot.Next = kInvalidIndex;
            // Retire exhausted slots rather than letting an old handle become valid again.
            if (slot.Generation != std::numeric_limits<uint32_t>::max())
            {
                ++slot.Generation;
                slot.Next = m_state->FirstFree;
                m_state->FirstFree = index;
            }

            actor->PrepareForDestroy();
            actor->m_scene = nullptr;
            actor->m_handle = ActorHandle();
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

    bool Scene::TryBeginActorBorrow(ActorHandle handle) const noexcept
    {
        if (m_state->IsFlushing || m_state->IsClosing || !IsAlive(handle))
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

    std::vector<ActorHandle> Scene::SnapshotActors() const
    {
        std::vector<ActorHandle> snapshot;
        snapshot.reserve(m_state->ActorCount);
        for (std::size_t index = 0; index < m_state->Slots.size(); ++index)
        {
            const auto& slot = m_state->Slots[index];
            if (slot.Value && !slot.IsPendingDestroy)
            {
                snapshot.push_back(ActorHandle(m_state->Id, static_cast<uint32_t>(index), slot.Generation));
            }
        }

        return snapshot;
    }
}
