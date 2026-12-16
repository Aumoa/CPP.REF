#include "Scene.h"
#include "Log.h"
#include "Internal/LogHistory.h"

#include "AssetRegistry.h"
#include "SceneSimulation.h"
#include "SkeletalMeshComponent.h"
#include "StaticMeshComponent.h"
#include <algorithm>
#include <cstdio>
#include <map>

#include <cmath>
#include <limits>
#include <stdexcept>

namespace libe
{
    SharedPtr<GameViewport> Scene::GetGameViewport() noexcept
    {
        return m_gameViewport.Lock();
    }

    namespace
    {
        constexpr uint32_t kInvalidIndex = std::numeric_limits<uint32_t>::max();
        constinit SceneSimulationFactory s_simulationFactory = nullptr;
        constinit bool s_hasConflictingSimulationFactories = false;

        // Test both windings, matching the static mesh pipeline. The ray spans the view's depth range.
        void IntersectTriangle(const Vector3f& origin, const Vector3f& ray,
            const Vector3f& a, const Vector3f& b, const Vector3f& c, float& nearest) noexcept
        {
            const auto edge1 = b - a;
            const auto edge2 = c - a;
            const auto across = Vector3f::Cross(ray, edge2);
            const float determinant = Vector3f::Dot(edge1, across);
            if (determinant == 0.0f)
            {
                return;
            }

            const auto fromVertex = origin - a;
            const float u = Vector3f::Dot(fromVertex, across) / determinant;
            const auto offset = Vector3f::Cross(fromVertex, edge1);
            const float v = Vector3f::Dot(ray, offset) / determinant;
            const float distance = Vector3f::Dot(edge2, offset) / determinant;
            if (u >= 0.0f && v >= 0.0f && u + v <= 1.0f && distance >= 0.0f && distance < nearest)
            {
                nearest = distance;
            }
        }
    }

    void RegisterSceneSimulation(SceneSimulationFactory factory) noexcept
    {
        if (s_simulationFactory && s_simulationFactory != factory)
        {
            s_hasConflictingSimulationFactories = true;
        }
        s_simulationFactory = factory;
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
        std::vector<SharedPtr<Actor>> PlayingActors;
        struct Channel
        {
            int Schema;
            std::vector<WeakPtr<Actor>> Listeners;
        };
        std::map<int, Channel> Channels;
        std::shared_ptr<AssetRegistry> Assets;
        std::unique_ptr<SceneSimulation> Simulation;
        std::optional<double> PlayTimeSeconds;
        std::size_t ActorCount = 0;
        std::size_t IterationDepth = 0;
        uint32_t FirstFree = kInvalidIndex;
        uint32_t FirstPending = kInvalidIndex;
        bool IsFlushing = false;
        bool IsClosing = false;
        bool IsTicking = false;

        void QueueForDestroy(uint32_t index, uint32_t& head) noexcept
        {
            auto& slot = Slots[index];
            slot.IsPendingDestroy = true;
            slot.Next = head;
            head = index;
            --ActorCount;
        }
    };

    Scene::Scene()
        : m_state(std::make_unique<State>())
    {
    }

    Scene::~Scene() noexcept
    {
        m_state->IsClosing = true;
        m_state->Simulation.reset();
        Clear();
    }

    void Scene::OnDestroy() noexcept
    {
        m_state->IsClosing = true;
        m_state->Simulation.reset();
        MarkAllRootsForDestroy();

        if (m_state->IterationDepth == 0 && !m_state->IsFlushing)
        {
            FlushPending();
        }
    }

    void Scene::MarkAllRootsForDestroy() noexcept
    {
        for (std::size_t index = 0; index < m_state->Slots.size(); ++index)
        {
            const auto& slot = m_state->Slots[index];
            if (const auto* actor = slot.Value.Get(); actor && !slot.IsPendingDestroy && actor->m_parent.IsExpired())
            {
                MarkSubtreeForDestroy(static_cast<uint32_t>(index));
            }
        }
    }

    void Scene::SetGameViewport(const SharedPtr<GameViewport>& viewport) noexcept
    {
        m_gameViewport = viewport;
    }

    void Scene::BeginPlay()
    {
        const auto lifetime = BorrowLifetime();
        if (s_hasConflictingSimulationFactories)
        {
            throw std::logic_error("The target registers multiple scene simulation backends.");
        }

        if (!m_state->IsClosing && s_simulationFactory)
        {
            m_state->Simulation = s_simulationFactory();
        }

        m_state->PlayTimeSeconds = 0.0;
        ForEachActor([&](Actor& actor)
        {
            if (actor.IsActiveInHierarchy())
            {
                auto& begun = m_state->PlayingActors.emplace_back(actor.AsRef());
                begun->BeginPlay();
            }
        });
    }

    SceneSimulation* Scene::GetSimulation() noexcept
    {
        return m_state->Simulation.get();
    }

    void Scene::EndPlay() noexcept
    {
        if (auto viewport = GetGameViewport())
        {
            viewport->ClearGameplayMouseButtons();
        }
        m_state->Simulation.reset();
        m_state->PlayTimeSeconds.reset();
        m_state->Channels.clear();
        auto actors = std::move(m_state->PlayingActors);
        for (auto it = actors.rbegin(); it != actors.rend(); ++it)
        {
            if (*it)
            {
                try
                {
                    (*it)->EndPlay();
                }
                catch (const std::exception& error)
                {
                    detail::LogException(u"EndPlay failed", error.what(), u"Scene");
                    std::fprintf(stderr, "EndPlay failed: %s\n", error.what());
                }
                catch (...)
                {
                    Log::Error(u"EndPlay failed.", u"Scene");
                    std::fputs("EndPlay failed.\n", stderr);
                }
            }
        }
    }

    void Scene::RegisterSceneEvent(Actor& actor, int id, int schema)
    {
        if (!m_state->PlayTimeSeconds || !std::ranges::any_of(m_state->PlayingActors,
            [&](const auto& playing)
            {
                return playing.Get() == &actor;
            }))
        {
            throw std::logic_error("Register scene events from BeginPlay.");
        }

        auto& channel = m_state->Channels.try_emplace(id, State::Channel{schema, {}}).first->second;
        if (channel.Schema != schema)
        {
            throw std::invalid_argument("Conflicting scene event schemas.");
        }
        channel.Listeners.emplace_back(actor.AsRef());
    }

    std::size_t Scene::PublishSceneEvent(int id, int schema, std::span<const std::byte> payload)
    {
        const auto found = m_state->Channels.find(id);
        if (found == m_state->Channels.end())
        {
            return 0;
        }
        if (found->second.Schema != schema)
        {
            throw std::invalid_argument("Scene event schema mismatch. Rebuild both game modules.");
        }

        const auto lifetime = BorrowLifetime();
        // A callback may remove another actor or end this session.
        const auto listeners = found->second.Listeners;
        std::size_t delivered = 0;
        for (const auto& listener : listeners)
        {
            if (!m_state->PlayTimeSeconds || m_state->IsClosing)
            {
                break;
            }
            auto actor = listener.Lock();
            if (actor && actor->GetScene() == this && actor->IsActiveInHierarchy())
            {
                actor->DeliverSceneEvent(id, ScenePropertyBytes{payload});
                ++delivered;
            }
        }
        return delivered;
    }

    double Scene::GetPlayTimeSeconds() const noexcept
    {
        return m_state->PlayTimeSeconds.value_or(0.0);
    }

    void Scene::DispatchPointerPressed(const Vector3f& nearPoint, const Vector3f& farPoint)
    {
        for (const auto& actor : m_state->PlayingActors)
        {
            if (actor && actor->IsActiveInHierarchy())
            {
                actor->OnPointerPressed(nearPoint, farPoint);
            }
        }
    }

    SharedPtr<Actor> Scene::PickMesh(const Vector3f& nearPoint, const Vector3f& farPoint)
    {
        float nearest = 1.0f;
        return TraceMeshes(nearPoint, farPoint - nearPoint, nearest);
    }

    SharedPtr<Actor> Scene::TraceMeshes(const Vector3f& origin, const Vector3f& ray, float& nearest)
    {
        SharedPtr<Actor> selected;
        ForEachActor([&](Actor& actor)
        {
            if (!actor.IsActiveInHierarchy())
            {
                return;
            }

            const float previousNearest = nearest;
            const auto model = actor.GetWorldMatrix();
            actor.ForEachComponent([&](const Component& component)
            {
                std::shared_ptr<const MeshGeometry> mesh;
                std::span<const Vector3f> positions;
                std::shared_ptr<const DynamicMeshSnapshot> dynamic;
                if (const auto* staticMesh = dynamic_cast<const StaticMeshComponent*>(&component))
                {
                    if (const auto asset = staticMesh->GetMesh())
                    {
                        mesh = asset->GetData();
                        positions = mesh->Positions;
                    }
                    else if ((dynamic = staticMesh->GetDynamicMesh()))
                    {
                        mesh = std::shared_ptr<const MeshGeometry>(dynamic->Source, &dynamic->Source->Geometry);
                    }
                }
                else if (const auto* skeletalMesh = dynamic_cast<const SkeletalMeshComponent*>(&component))
                {
                    if (const auto source = skeletalMesh->GetDeformationSource())
                    {
                        mesh = source->BindGeometry;
                        positions = skeletalMesh->GetPickingPositions();
                    }
                }
                if (!mesh)
                {
                    return;
                }

                const auto& indices = mesh->Indices;
                const auto position = [&](std::size_t corner)
                {
                    return dynamic ? dynamic->Pages[corner / DynamicMeshPage::kSize]->Positions[corner % DynamicMeshPage::kSize] :
                        positions[indices[corner]];
                };
                for (std::size_t index = 0; index < indices.size(); index += 3)
                {
                    IntersectTriangle(origin, ray,
                        model.TransformPoint(position(index)),
                        model.TransformPoint(position(index + 1)),
                        model.TransformPoint(position(index + 2)), nearest);
                }
            });
            if (nearest < previousNearest)
            {
                selected = actor.AsRef();
            }
        });
        return selected;
    }

    void Scene::SetAssets(std::shared_ptr<AssetRegistry> assets) noexcept
    {
        m_state->Assets = std::move(assets);
    }

    std::shared_ptr<AssetRegistry> Scene::GetAssets() const noexcept
    {
        return m_state->Assets;
    }

    SharedRef<StaticMesh> Scene::LoadMesh(const ScriptText& guid) const
    {
        if (!m_state->Assets)
        {
            throw std::logic_error("This scene has no asset registry.");
        }
        return m_state->Assets->LoadStaticMesh(guid.ToAscii());
    }

    SharedRef<Material> Scene::LoadMaterial(const ScriptText& guid) const
    {
        if (!m_state->Assets)
        {
            throw std::logic_error("This scene has no asset registry.");
        }
        return m_state->Assets->LoadMaterial(guid.ToAscii());
    }

    SharedRef<Material> Scene::LoadAsset(const AssetRef<Material>& reference) const
    {
        if (!m_state->Assets)
        {
            throw std::logic_error("This scene has no asset registry.");
        }
        return m_state->Assets->LoadMaterial(reference.GetGuid());
    }

    DataAsset Scene::LoadAsset(const AssetRef<DataAsset>& reference) const
    {
        if (!m_state->Assets)
        {
            throw std::logic_error("This scene has no asset registry.");
        }
        return m_state->Assets->LoadDataAsset(reference.GetGuid());
    }

    std::shared_ptr<const ColorTexture> Scene::LoadColorTexture(const ScriptText& guid) const
    {
        if (!m_state->Assets)
        {
            throw std::logic_error("This scene has no asset registry.");
        }
        return m_state->Assets->LoadColorTexture(guid.ToAscii());
    }

    SharedRef<SkeletalMesh> Scene::LoadSkeletalMesh(const ScriptText& guid) const
    {
        if (!m_state->Assets)
        {
            throw std::logic_error("This scene has no asset registry.");
        }
        return m_state->Assets->LoadSkeletalMesh(guid.ToAscii());
    }

    SharedRef<AnimationClip> Scene::LoadAnimationClip(const ScriptText& guid) const
    {
        if (!m_state->Assets)
        {
            throw std::logic_error("This scene has no asset registry.");
        }
        return m_state->Assets->LoadAnimationClip(guid.ToAscii());
    }

    void Scene::EnsureCanCreate() const
    {
        if (m_state->IsFlushing || m_state->IsClosing)
        {
            throw std::logic_error("Cannot create actors during Scene destruction/cleanup.");
        }
    }

    SharedPtr<Actor> Scene::FindActorByName(const ScriptText& name)
    {
        SharedPtr<Actor> found;
        ForEachActor([&](Actor& actor)
        {
            if (!found && actor.GetName() == name.Value)
            {
                found = actor.AsRef();
            }
        });
        return found;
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

    void Scene::AddActorAt(const SharedRef<Actor>& actor, std::size_t position)
    {
        auto ordered = SnapshotActors();
        ordered.insert(ordered.begin() + std::min(position, ordered.size()), actor.AsPtr());
        AddActor(actor);
        ApplyActorOrder(ordered);
    }

    void Scene::MoveActorTo(const SharedRef<Actor>& actor, std::size_t position)
    {
        const auto lifetime = BorrowLifetime();
        if (!ContainsActor(actor.AsPtr()))
        {
            throw std::invalid_argument("Only a live member of this Scene can be moved.");
        }

        auto& slots = m_state->Slots;
        auto index = actor->m_sceneIndex;
        std::size_t target = 0;
        position = std::min(position, m_state->ActorCount - 1);
        for (;; ++target)
        {
            if (slots[target].Value && !slots[target].IsPendingDestroy && position-- == 0)
            {
                break;
            }
        }

        const auto advance = [target](std::size_t next)
        {
            return next < target ? next + 1 : next - 1;
        };
        for (auto next = static_cast<std::size_t>(index); next != target;)
        {
            next = advance(next);
            auto& slot = slots[next];
            if (slot.Value && !slot.IsPendingDestroy)
            {
                slot.Value->m_sceneIndex = index;
                std::swap(slots[index], slot);
                index = static_cast<uint32_t>(next);
                actor->m_sceneIndex = index;
            }
        }
    }

    void Scene::ApplyActorOrder(std::span<const SharedPtr<Actor>> ordered) noexcept
    {
        std::size_t next = 0;
        for (auto& slot : m_state->Slots)
        {
            if (!slot.Value || slot.IsPendingDestroy)
            {
                continue;
            }
            auto& wanted = *ordered[next++];
            auto& current = *slot.Value;
            if (&wanted != &current)
            {
                std::swap(slot, m_state->Slots[wanted.m_sceneIndex]);
                std::swap(current.m_sceneIndex, wanted.m_sceneIndex);
            }
        }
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

        MarkSubtreeForDestroy(index);
        if (m_state->IterationDepth == 0 && !m_state->IsFlushing)
        {
            FlushPending();
        }

        return true;
    }

    void Scene::MarkSubtreeForDestroy(uint32_t index) noexcept
    {
        // Reuse the registry links to walk deep trees without allocating or recursing.
        uint32_t work = kInvalidIndex;
        const auto previousPending = m_state->FirstPending;
        m_state->QueueForDestroy(index, work);
        while (work != kInvalidIndex)
        {
            auto& slot = m_state->Slots[work];
            auto& actor = **slot.Lifetime;
            const auto current = work;
            work = slot.Next;
            for (const auto& link : actor.m_children)
            {
                if (const auto child = link.Lock())
                {
                    child->m_parent.Reset();
                    if (!m_state->Slots[child->m_sceneIndex].IsPendingDestroy)
                    {
                        m_state->QueueForDestroy(child->m_sceneIndex, work);
                    }
                }
            }
            actor.m_children.clear();
            actor.DetachFromParent();
            slot.Next = m_state->FirstPending;
            m_state->FirstPending = current;
        }
        for (auto pending = m_state->FirstPending; pending != previousPending; pending = m_state->Slots[pending].Next)
        {
            m_state->Slots[pending].Value.Destroy();
        }
    }

    void Scene::Clear() noexcept
    {
        const auto lifetime = BorrowLifetime();
        if (m_state->IsFlushing)
        {
            return;
        }

        MarkAllRootsForDestroy();

        if (m_state->IterationDepth == 0)
        {
            FlushPending();
        }
    }

    bool Scene::HasTickableObjects() const
    {
        if (m_state->Simulation)
        {
            return true;
        }

        bool enabled = false;
        ForEachActor([&](const Actor& actor)
        {
            if (enabled || !actor.IsActiveInHierarchy())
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

        if (m_state->PlayTimeSeconds)
        {
            *m_state->PlayTimeSeconds += static_cast<double>(deltaTime);
        }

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
            if (actor == nullptr || !actor->IsActiveInHierarchy())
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
                if (!actor->IsActiveInHierarchy())
                {
                    break;
                }
                if (auto* component = reference.Get(); component != nullptr && component->IsTickEnabled())
                {
                    component->Tick(deltaTime);
                }
            }
        }

        if (m_state->Simulation)
        {
            m_state->Simulation->Advance(*this, deltaTime);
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
