#include "SceneEdits.h"
#include "AssetRegistry.h"
#include "EditHistory.h"
#include "BinarySerializer.h"
#include "Scene.h"
#include "ScriptActorFactory.h"
#include "ScriptComponentInspectorBridge.h"
#include "SkeletalMeshComponent.h"
#include "StaticMeshComponent.h"
#include "Type.h"
#include <algorithm>
#include <stdexcept>
#include <limits>
#include <typeindex>
#include <unordered_map>
#include <unordered_set>

namespace libe
{
    namespace
    {
        Transformf GetReparentedTransform(const Actor& actor, const SharedPtr<Actor>& parent)
        {
            const auto world = actor.GetWorldMatrix();
            const auto parentWorld = parent ? parent->GetWorldMatrix() : Matrix4x4f::Identity();
            for (auto ancestor = parent; ancestor; ancestor = ancestor->GetParent())
            {
                if (std::ranges::find(ancestor->GetTransform().Scale.Values, 0.0f) !=
                    ancestor->GetTransform().Scale.Values.end())
                {
                    throw std::domain_error("Cannot preserve a world Transform under a zero-scale parent.");
                }
            }
            const auto local = world * parentWorld.Inverse();
            const auto rotation = parent ?
                (parent->GetWorldRotation().Inverse() * actor.GetWorldRotation()).Normalized() :
                actor.GetWorldRotation();
            const auto basis = Matrix4x4f::AffineTransformation(Vector3f(), Vector3f(1.0f), rotation);
            auto scale = Vector3f();
            for (std::size_t row = 0; row < 3; ++row)
            {
                const Vector3f worldAxis(world[row][0], world[row][1], world[row][2]);
                const Vector3f localAxis(local[row][0], local[row][1], local[row][2]);
                const Vector3f rotatedAxis(basis[row][0], basis[row][1], basis[row][2]);
                const auto axisLength = parentWorld.TransformDirection(rotatedAxis).Length();
                scale[row] = std::copysign(worldAxis.Length() / axisLength,
                    Vector3f::Dot(localAxis, rotatedAxis));
            }
            return Transformf
            {
                .Position = Vector3f(local[3][0], local[3][1], local[3][2]),
                .Rotation = rotation,
                .Scale = scale,
            };
        }
    }

    void SceneEdits::Discard()
    {
        m_history.Discard(EditHistory::Scope::Scene);
        m_targets.clear();
    }

    template<class MeshComponent>
    bool SceneEdits::AssignMeshMaterial(const SharedRef<MeshComponent>& target,
        const SharedPtr<Material>& material)
    {
        const auto previous = target->GetMaterial();
        if (previous == material)
        {
            return false;
        }

        const auto id = GetId(target);
        std::vector<EditHistory::Change> changes;
        changes.push_back(EditHistory::Change
        {
            .IsValid = [this, id]
            {
                return static_cast<bool>(Resolve(id));
            },
            .Apply = [this, id, previous, material](bool redo)
            {
                const auto mesh = static_pointer_cast<MeshComponent>(Resolve(id));
                mesh->SetMaterial(redo ? material : previous);
            },
        });
        return m_history.Execute(EditHistory::Scope::Scene, std::move(changes));
    }

    bool SceneEdits::AssignMaterial(const SharedRef<StaticMeshComponent>& target, const SharedPtr<Material>& material)
    {
        return AssignMeshMaterial(target, material);
    }

    bool SceneEdits::AssignMaterial(const SharedRef<SkeletalMeshComponent>& target, const SharedPtr<Material>& material)
    {
        return AssignMeshMaterial(target, material);
    }

    struct SceneEdits::ObjectState
    {
        std::vector<std::byte> Native;
        SharedPtr<InspectorScriptState> Managed;
    };

    struct SceneEdits::ComponentState
    {
        ObjectId Id;
        const Type* NativeType;
        std::type_index RuntimeType;
        String ManagedType;
        ObjectState Value;
        SharedPtr<StaticMesh> Mesh;
        SharedPtr<SkeletalMesh> Skeletal;
        SharedPtr<Material> Material_;
        SharedPtr<AnimationClip> Clip;
    };

    struct SceneEdits::ActorState
    {
        ObjectId Id;
        const Type* NativeType;
        std::type_index RuntimeType;
        String ManagedType;
        ObjectState Value;
        std::vector<ComponentState> Components;
        std::optional<ObjectId> Parent;
        std::size_t Position = 0;
        std::size_t SiblingPosition = 0;
    };

    namespace
    {
        String GetManagedName(const Object& object)
        {
            const auto* type = object.GetManagedType();
            return type ? type->GetQualifiedName() : String();
        }

        void RequireRestorable(const Object& object, const ScriptActorFactory* factory,
            const ScriptComponentInspectorBridge* inspector)
        {
            if (object.GetManagedType() ? (!factory || !inspector) : !object.GetType()->CanCreateInstance())
            {
                throw std::runtime_error("The object type has no factory for edit history.");
            }
        }

        std::size_t GetChildPosition(const Actor& parent, const Actor& child)
        {
            const auto children = parent.GetChildren();
            const auto entry = std::ranges::find_if(children, [&child](const WeakPtr<Actor>& entry)
            {
                return entry.Lock().Get() == &child;
            });
            check(entry != children.end());
            return static_cast<std::size_t>(entry - children.begin());
        }

        std::size_t GetActorPosition(const Scene& scene, const Actor& actor)
        {
            std::size_t position = 0;
            bool found = false;
            scene.ForEachActor([&](const Actor& candidate)
            {
                found |= &candidate == &actor;
                position += !found;
            });
            return position;
        }
    }

    SceneEdits::ObjectId SceneEdits::GetId(const SharedRef<Object>& object)
    {
        const auto entry = std::ranges::find_if(m_targets, [object = object.Get()](const WeakPtr<Object>& target)
        {
            return target.Lock().Get() == object;
        });
        if (entry != m_targets.end())
        {
            return static_cast<ObjectId>(entry - m_targets.begin());
        }
        m_targets.emplace_back(object);
        return m_targets.size() - 1;
    }

    SharedPtr<Object> SceneEdits::Resolve(ObjectId id) const noexcept
    {
        return m_targets[id].Lock();
    }

    SceneEdits::ObjectState SceneEdits::Capture(Object& object)
    {
        BinaryWriter archive;
        object.Serialize(archive);
        const auto data = archive.GetSerializer().GetData();
        return ObjectState
        {
            .Native = std::vector<std::byte>(data.begin(), data.end()),
            .Managed = object.GetManagedType() && m_inspector ? m_inspector->CaptureState(object) : nullptr,
        };
    }

    void SceneEdits::Restore(Object& object, const ObjectState& state)
    {
        if (state.Managed)
        {
            m_inspector->RestoreState(object, state.Managed);
        }
        BinaryReader archive(std::span<const std::byte>(state.Native));
        const auto assets = m_assets.lock();
        archive.SetReadContext(assets.get());
        object.Serialize(archive);
    }

    SceneEdits::ComponentState SceneEdits::CaptureComponent(Component& component)
    {
        RequireRestorable(component, m_factory, m_inspector);
        const auto* mesh = dynamic_cast<StaticMeshComponent*>(&component);
        const auto* skeletalMesh = dynamic_cast<SkeletalMeshComponent*>(&component);
        return ComponentState
        {
            .Id = GetId(component.AsRef()),
            .NativeType = component.GetType(),
            .RuntimeType = typeid(component),
            .ManagedType = GetManagedName(component),
            .Value = Capture(component),
            .Mesh = mesh ? mesh->GetMesh() : nullptr,
            .Skeletal = skeletalMesh ? skeletalMesh->GetMesh() : nullptr,
            .Material_ = mesh ? mesh->GetMaterial() : skeletalMesh ? skeletalMesh->GetMaterial() : nullptr,
            .Clip = skeletalMesh ? skeletalMesh->GetClip() : nullptr,
        };
    }

    SceneEdits::ActorState SceneEdits::CaptureActor(Actor& actor)
    {
        RequireRestorable(actor, m_factory, m_inspector);
        ActorState state
        {
            .Id = GetId(actor.AsRef()),
            .NativeType = actor.GetType(),
            .RuntimeType = typeid(actor),
            .ManagedType = GetManagedName(actor),
            .Value = Capture(actor),
        };
        actor.ForEachComponent([&](Component& component)
        {
            state.Components.push_back(CaptureComponent(component));
        }, Actor::ComponentOrder::Attachment);
        if (const auto parent = actor.GetParent())
        {
            state.Parent = GetId(parent.AsRef());
            state.SiblingPosition = GetChildPosition(*parent, actor);
        }
        return state;
    }

    SharedRef<Component> SceneEdits::ConstructComponent(const ComponentState& state)
    {
        const auto component = state.ManagedType.IsEmpty() ?
            dynamic_pointer_cast<Component>(state.NativeType->CreateInstance()).AsRef() :
            m_factory->ConstructComponent(state.ManagedType);
        if (typeid(*component) != state.RuntimeType)
        {
            component.Destroy();
            throw std::runtime_error("The Component factory returned a different native type.");
        }
        return component;
    }

    void SceneEdits::RestoreComponent(Component& component, const ComponentState& state)
    {
        Restore(component, state.Value);
        if (auto* mesh = dynamic_cast<StaticMeshComponent*>(&component))
        {
            mesh->SetMesh(state.Mesh);
            mesh->SetMaterial(state.Material_);
        }
        else if (auto* skeletalMesh = dynamic_cast<SkeletalMeshComponent*>(&component))
        {
            skeletalMesh->SetMesh(state.Skeletal);
            skeletalMesh->SetClip(state.Clip);
            skeletalMesh->SetMaterial(state.Material_);
        }
    }

    void SceneEdits::RecordActorPresence(Scene& scene, ObjectId root, std::vector<ActorState> states, bool isAddition)
    {
        const WeakPtr<Scene> owner(scene.AsRef());
        m_history.Record(EditHistory::Scope::Scene, [owner]
        {
            return !owner.IsExpired();
        }, [this, owner, root, states = std::move(states), isAddition](bool redo)
        {
            const auto scene = owner.Lock();
            if (redo != isAddition)
            {
                scene->DestroyActor(static_pointer_cast<Actor>(Resolve(root)));
                return;
            }

            std::unordered_map<ObjectId, SharedRef<Actor>> actors;
            std::vector<std::pair<ObjectId, SharedRef<Component>>> components;
            try
            {
                for (const auto& state : states)
                {
                    const auto actor = state.ManagedType.IsEmpty() ?
                        dynamic_pointer_cast<Actor>(state.NativeType->CreateInstance()).AsRef() : m_factory->Construct(state.ManagedType);
                    actors.emplace(state.Id, actor);
                    if (typeid(*actor) != state.RuntimeType)
                    {
                        throw std::runtime_error("The Actor factory returned a different native type.");
                    }
                    // Script constructors can attach default components. The snapshot owns the final list.
                    actor->ClearComponents();
                    const auto firstComponent = components.size();
                    for (const auto& componentState : state.Components)
                    {
                        const auto component = ConstructComponent(componentState);
                        actor->AttachComponent(component);
                        components.emplace_back(componentState.Id, component);
                    }
                    for (std::size_t index = 0; index < state.Components.size(); ++index)
                    {
                        RestoreComponent(*components[firstComponent + index].second, state.Components[index]);
                    }
                    Restore(*actor, state.Value);
                    scene->AddActorAt(actor, state.Position);
                }
                std::vector<const ActorState*> children;
                for (const auto& state : states)
                {
                    if (state.Parent)
                    {
                        children.push_back(&state);
                    }
                }
                std::ranges::sort(children, {}, &ActorState::SiblingPosition);
                for (const auto* state : children)
                {
                    const auto parent = actors.find(*state->Parent);
                    actors.at(state->Id)->SetParentAt(parent == actors.end() ?
                        static_pointer_cast<Actor>(Resolve(*state->Parent)) : parent->second.AsPtr(),
                        state->SiblingPosition);
                }
            }
            catch (...)
            {
                for (const auto& [id, actor] : actors)
                {
                    actor.Destroy();
                }
                throw;
            }

            for (const auto& [id, actor] : actors)
            {
                m_targets[id] = WeakPtr<Object>(actor);
            }
            for (const auto& [id, component] : components)
            {
                m_targets[id] = WeakPtr<Object>(component);
            }
        });
    }

    void SceneEdits::RecordComponentPresence(Actor& actor, ComponentState state, std::size_t position, bool isAddition)
    {
        const auto owner = GetId(actor.AsRef());
        m_history.Record(EditHistory::Scope::Scene, [this, owner]
        {
            return static_cast<bool>(Resolve(owner));
        }, [this, owner, state = std::move(state), position, isAddition](bool redo)
        {
            const auto actor = static_pointer_cast<Actor>(Resolve(owner));
            if (redo != isAddition)
            {
                actor->RemoveComponent(static_pointer_cast<Component>(Resolve(state.Id)));
                return;
            }

            const auto component = ConstructComponent(state);
            actor->AttachComponentAt(component, position);
            try
            {
                RestoreComponent(*component, state);
            }
            catch (...)
            {
                actor->RemoveComponent(component);
                throw;
            }
            m_targets[state.Id] = WeakPtr<Object>(component);
        });
    }

    void SceneEdits::AddActor(Scene& scene, const SharedRef<Actor>& actor)
    {
        auto state = CaptureActor(*actor);
        scene.AddActor(actor);
        state.Position = GetActorPosition(scene, *actor);
        const auto id = state.Id;
        std::vector<ActorState> states;
        states.push_back(std::move(state));
        RecordActorPresence(scene, id, std::move(states), true);
    }

    bool SceneEdits::RemoveActor(Scene& scene, const SharedPtr<Actor>& actor)
    {
        if (!scene.ContainsActor(actor))
        {
            return false;
        }
        const auto id = GetId(actor.AsRef());
        std::vector<SharedPtr<Actor>> subtree{actor};
        std::unordered_set<const Actor*> members;
        for (std::size_t index = 0; index < subtree.size(); ++index)
        {
            const auto current = subtree[index];
            members.insert(current.Get());
            for (const auto& child : current->GetChildren())
            {
                if (auto live = child.Lock())
                {
                    subtree.push_back(std::move(live));
                }
            }
        }
        std::vector<ActorState> states;
        states.reserve(subtree.size());
        std::size_t position = 0;
        scene.ForEachActor([&](Actor& candidate)
        {
            if (members.contains(&candidate))
            {
                auto state = CaptureActor(candidate);
                state.Position = position;
                states.push_back(std::move(state));
            }
            ++position;
        });
        if (!scene.DestroyActor(actor))
        {
            return false;
        }
        RecordActorPresence(scene, id, std::move(states), false);
        return true;
    }

    bool SceneEdits::SetActorParent(const SharedRef<Actor>& actor, const SharedPtr<Actor>& parent,
        const SharedPtr<Actor>& sibling, bool afterSibling)
    {
        constexpr auto kAppend = std::numeric_limits<std::size_t>::max();
        const auto previous = actor->GetParent();
        const bool changesParent = parent != previous;
        if ((!changesParent && !sibling) || sibling.Get() == actor.Get())
        {
            return false;
        }

        const auto* scene = actor->GetScene();
        const bool changesSceneOrder = sibling && !parent;
        const auto oldScenePosition = changesSceneOrder ? GetActorPosition(*scene, *actor) : 0;
        auto newScenePosition = oldScenePosition;
        const auto oldChildPosition = previous ? GetChildPosition(*previous, *actor) : kAppend;
        auto newChildPosition = kAppend;
        if (sibling && parent)
        {
            const auto siblingPosition = GetChildPosition(*parent, *sibling);
            newChildPosition = siblingPosition + afterSibling - (!changesParent && oldChildPosition < siblingPosition);
        }
        else if (changesSceneOrder)
        {
            const auto siblingPosition = GetActorPosition(*scene, *sibling);
            newScenePosition = siblingPosition + afterSibling - (oldScenePosition < siblingPosition);
        }
        if (!changesParent && oldChildPosition == newChildPosition && oldScenePosition == newScenePosition)
        {
            return false;
        }

        const auto id = GetId(actor);
        const auto from = previous ? std::optional(GetId(previous.AsRef())) : std::nullopt;
        const auto to = parent ? std::optional(GetId(parent.AsRef())) : std::nullopt;
        const auto before = actor->GetTransform();
        const auto after = changesParent ? GetReparentedTransform(*actor, parent) : before;
        return m_history.Execute(EditHistory::Scope::Scene,
        {
            EditHistory::Change
            {
                .IsValid = [this, id, from, to]
                {
                    return Resolve(id) && (!from || Resolve(*from)) && (!to || Resolve(*to));
                },
                .Apply = [this, id, from, to, before, after, changesParent, changesSceneOrder,
                    oldChildPosition, newChildPosition, oldScenePosition, newScenePosition](bool redo)
                {
                    const auto parentId = redo ? to : from;
                    const auto target = parentId ? static_pointer_cast<Actor>(Resolve(*parentId)) : nullptr;
                    const auto actor = static_pointer_cast<Actor>(Resolve(id));
                    actor->SetParentAt(target, redo ? newChildPosition : oldChildPosition);
                    if (changesSceneOrder)
                    {
                        actor->GetScene()->MoveActorTo(actor.AsRef(), redo ? newScenePosition : oldScenePosition);
                    }
                    if (changesParent)
                    {
                        actor->SetTransform(redo ? after : before);
                    }
                    ++m_hierarchyRevision;
                },
            },
        });
    }

    std::size_t SceneEdits::GetHierarchyRevision() const noexcept
    {
        return m_hierarchyRevision;
    }

    void SceneEdits::AddComponent(Actor& actor, const Type& type)
    {
        const auto component = dynamic_pointer_cast<Component>(type.CreateInstance()).AsRef();
        auto state = CaptureComponent(*component);
        const auto position = actor.GetComponentCount();
        actor.AttachComponent(component);
        RecordComponentPresence(actor, std::move(state), position, true);
    }

    void SceneEdits::RemoveComponent(Actor& actor, const SharedPtr<Component>& component)
    {
        if (!actor.ContainsComponent(component))
        {
            return;
        }
        auto state = CaptureComponent(*component);
        std::size_t position = 0;
        bool found = false;
        actor.ForEachComponent([&](const Component& candidate)
        {
            found |= &candidate == component.Get();
            position += !found;
        }, Actor::ComponentOrder::Attachment);
        if (actor.RemoveComponent(component))
        {
            RecordComponentPresence(actor, std::move(state), position, false);
        }
    }
}
