#pragma once

#include "Actor.h"
#include "PropertiesEditor.h"
#include "WeakPtr.h"
#include <memory>

namespace libe
{
    class AssetRegistry;
    class EditHistory;
    class ScriptActorFactory;
    class ScriptComponentInspectorBridge;
    class Material;
    class SkeletalMeshComponent;
    class StaticMeshComponent;

    class SceneEdits final
    {
    public:
        SceneEdits(EditHistory& history, ScriptActorFactory* factory, ScriptComponentInspectorBridge* inspector)
            : m_history(history), m_factory(factory), m_inspector(inspector)
        {
        }
        SceneEdits(const SceneEdits&) = delete;
        SceneEdits& operator=(const SceneEdits&) = delete;

        void SetAssets(const std::shared_ptr<AssetRegistry>& assets) noexcept
        {
            m_assets = assets;
        }
        void RecordTransform(const WeakPtr<Actor>& target, const Transformf& before, const Transformf& after);
        void TrackObjectEdits(PropertiesEditor& view, std::size_t firstRow, const SharedRef<Object>& target);
        void AddActor(Scene& scene, const SharedRef<Actor>& actor);
        bool RemoveActor(Scene& scene, const SharedPtr<Actor>& actor);
        bool SetActorParent(const SharedRef<Actor>& actor, const SharedPtr<Actor>& parent,
            const SharedPtr<Actor>& sibling = nullptr, bool afterSibling = false);
        std::size_t GetHierarchyRevision() const noexcept;
        void AddComponent(Actor& actor, const Type& type);
        void RemoveComponent(Actor& actor, const SharedPtr<Component>& component);
        bool AssignMaterial(const SharedRef<StaticMeshComponent>& target, const SharedPtr<Material>& material);
        bool AssignMaterial(const SharedRef<SkeletalMeshComponent>& target, const SharedPtr<Material>& material);
        void Discard();

    private:
        using ObjectId = std::size_t;
        struct ObjectState;
        struct ComponentState;
        struct ActorState;

        template<class MeshComponent>
        bool AssignMeshMaterial(const SharedRef<MeshComponent>& target, const SharedPtr<Material>& material);
        ObjectId GetId(const SharedRef<Object>& object);
        SharedPtr<Object> Resolve(ObjectId id) const noexcept;
        ObjectState Capture(Object& object);
        void Restore(Object& object, const ObjectState& state);
        ComponentState CaptureComponent(Component& component);
        ActorState CaptureActor(Actor& actor);
        SharedRef<Component> ConstructComponent(const ComponentState& state);
        void RestoreComponent(Component& component, const ComponentState& state);
        void RecordActorPresence(Scene& scene, ObjectId root, std::vector<ActorState> states, bool isAddition);
        void RecordComponentPresence(Actor& actor, ComponentState state, std::size_t position, bool isAddition);

        EditHistory& m_history;
        std::weak_ptr<AssetRegistry> m_assets;
        std::vector<WeakPtr<Object>> m_targets;
        std::size_t m_hierarchyRevision = 0;
        ScriptActorFactory* m_factory;
        ScriptComponentInspectorBridge* m_inspector;
    };
}
