#include "SceneEdits.h"
#include "EditHistory.h"
#include "BinarySerializer.h"
#include "PlatformProcess.h"
#include "Scene.h"
#include "ScriptActorFactory.h"
#include "ScriptComponentInspectorBridge.h"
#include "StaticMeshComponent.h"
#include "Type.h"
#include <algorithm>
#include <stdexcept>
#include <typeindex>

namespace libe
{
    void SceneEdits::Discard()
    {
        m_history.Discard(EditHistory::Scope::Scene);
        m_targets.clear();
    }

    bool SceneEdits::AssignMaterial(std::span<const SharedRef<StaticMeshComponent>> targets,
        const SharedPtr<Material>& material)
    {
        std::vector<EditHistory::Change> changes;
        changes.reserve(targets.size());
        for (const auto& target : targets)
        {
            const auto previous = target->GetMaterial();
            if (previous == material)
            {
                continue;
            }

            const auto id = GetId(target);
            changes.push_back(EditHistory::Change
            {
                .IsValid = [this, id]
                {
                    return static_cast<bool>(Resolve(id));
                },
                .Apply = [this, id, previous, material](bool redo)
                {
                    const auto mesh = static_pointer_cast<StaticMeshComponent>(Resolve(id));
                    mesh->SetMaterial(redo ? material : previous);
                },
            });
        }
        return m_history.Execute(EditHistory::Scope::Scene, std::move(changes));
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
        SharedPtr<Material> MaterialValue;
    };

    struct SceneEdits::ActorState
    {
        ObjectId Id;
        const Type* NativeType;
        std::type_index RuntimeType;
        String ManagedType;
        ObjectState Value;
        std::vector<ComponentState> Components;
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
        object.Serialize(archive);
    }

    void SceneEdits::TrackObjectEdits(PropertiesEditor& view, std::size_t firstRow, const SharedRef<Object>& target)
    {
        view.TrackEdits(firstRow, [this, target = WeakPtr<Object>(target)] -> PropertiesEditor::EditCallbacks
        {
            try
            {
                const auto object = target.Lock();
                if (!object)
                {
                    return PropertiesEditor::EditCallbacks
                    {
                        .CanEdit = false,
                    };
                }
                const auto id = GetId(object.AsRef());
                const auto before = std::make_shared<const ObjectState>(Capture(*object));
                return PropertiesEditor::EditCallbacks
                {
                    .Commit = [this, id, before]
                    {
                        const auto edited = Resolve(id);
                        if (!edited)
                        {
                            return;
                        }
                        auto after = Capture(*edited);
                        if (before->Native == after.Native &&
                            ((!before->Managed && !after.Managed) || m_inspector->StatesEqual(before->Managed, after.Managed)))
                        {
                            return;
                        }
                        m_history.Record(EditHistory::Scope::Scene, [this, id]
                        {
                            return static_cast<bool>(Resolve(id));
                        }, [this, id, before, after = std::move(after)](bool redo)
                        {
                            Restore(*Resolve(id), redo ? after : *before);
                        });
                    },
                    .Cancel = [this, id, before]
                    {
                        if (const auto edited = Resolve(id))
                        {
                            Restore(*edited, *before);
                        }
                    },
                };
            }
            catch (const std::exception& error)
            {
                PlatformProcess::WriteError(error.what());
                return PropertiesEditor::EditCallbacks
                {
                    .CanEdit = false,
                };
            }
        });
    }

    SceneEdits::ComponentState SceneEdits::CaptureComponent(Component& component)
    {
        RequireRestorable(component, m_factory, m_inspector);
        const auto* mesh = dynamic_cast<StaticMeshComponent*>(&component);
        return ComponentState
        {
            .Id = GetId(component.AsRef()),
            .NativeType = component.GetType(),
            .RuntimeType = typeid(component),
            .ManagedType = GetManagedName(component),
            .Value = Capture(component),
            .Mesh = mesh ? mesh->GetMesh() : nullptr,
            .MaterialValue = mesh ? mesh->GetMaterial() : nullptr,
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
            mesh->SetMaterial(state.MaterialValue);
        }
    }

    void SceneEdits::RecordActorPresence(Scene& scene, ActorState state, std::size_t position, bool isAddition)
    {
        const WeakPtr<Scene> owner(scene.AsRef());
        m_history.Record(EditHistory::Scope::Scene, [owner]
        {
            return !owner.IsExpired();
        }, [this, owner, state = std::move(state), position, isAddition](bool redo)
        {
            const auto scene = owner.Lock();
            if (redo != isAddition)
            {
                scene->DestroyActor(static_pointer_cast<Actor>(Resolve(state.Id)));
                return;
            }

            const auto actor = state.ManagedType.IsEmpty() ?
                dynamic_pointer_cast<Actor>(state.NativeType->CreateInstance()).AsRef() :
                m_factory->Construct(state.ManagedType);
            std::vector<SharedRef<Component>> components;
            components.reserve(state.Components.size());
            try
            {
                if (typeid(*actor) != state.RuntimeType)
                {
                    throw std::runtime_error("The Actor factory returned a different native type.");
                }
                // Script constructors can attach default components. The snapshot owns the final list.
                actor->ClearComponents();
                for (const auto& componentState : state.Components)
                {
                    const auto component = ConstructComponent(componentState);
                    actor->AttachComponent(component);
                    components.push_back(component);
                }
                for (std::size_t index = 0; index < components.size(); ++index)
                {
                    RestoreComponent(*components[index], state.Components[index]);
                }
                Restore(*actor, state.Value);
                scene->AddActorAt(actor, position);
            }
            catch (...)
            {
                actor.Destroy();
                throw;
            }

            m_targets[state.Id] = WeakPtr<Object>(actor);
            for (std::size_t index = 0; index < components.size(); ++index)
            {
                m_targets[state.Components[index].Id] = WeakPtr<Object>(components[index]);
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
        RecordActorPresence(scene, std::move(state), GetActorPosition(scene, *actor), true);
    }

    bool SceneEdits::RemoveActor(Scene& scene, const SharedPtr<Actor>& actor)
    {
        if (!scene.ContainsActor(actor))
        {
            return false;
        }
        auto state = CaptureActor(*actor);
        const auto position = GetActorPosition(scene, *actor);
        if (!scene.DestroyActor(actor))
        {
            return false;
        }
        RecordActorPresence(scene, std::move(state), position, false);
        return true;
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

    void SceneEdits::RecordTransform(const WeakPtr<Actor>& target, const Transformf& before, const Transformf& after)
    {
        const bool positionChanged = before.Position != after.Position;
        const bool rotationChanged = before.Rotation != after.Rotation;
        const bool scaleChanged = before.Scale != after.Scale;
        if (!positionChanged && !rotationChanged && !scaleChanged)
        {
            return;
        }

        const auto original = target.Lock();
        if (!original)
        {
            return;
        }
        const auto id = GetId(original.AsRef());
        m_history.Record(EditHistory::Scope::Scene, [this, id]
            {
                return static_cast<bool>(Resolve(id));
            },
            [this, id, before, after, positionChanged, rotationChanged, scaleChanged](bool redo)
            {
                if (const auto actor = static_pointer_cast<Actor>(Resolve(id)))
                {
                    const auto& value = redo ? after : before;
                    auto transform = actor->GetTransform();
                    if (positionChanged)
                    {
                        transform.Position = value.Position;
                    }
                    if (rotationChanged)
                    {
                        transform.Rotation = value.Rotation;
                    }
                    if (scaleChanged)
                    {
                        transform.Scale = value.Scale;
                    }
                    actor->SetTransform(transform);
                }
            });
    }

}
