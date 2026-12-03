#pragma once

#include "Actor.h"
#include "PropertiesEditor.h"
#include "WeakPtr.h"
#include <functional>
#include <vector>

namespace libe
{
    class ScriptActorFactory;
    class ScriptComponentInspectorBridge;

    class EditHistory final
    {
    public:
        explicit EditHistory(ScriptActorFactory* factory = nullptr, ScriptComponentInspectorBridge* inspector = nullptr)
            : m_factory(factory), m_inspector(inspector)
        {
        }
        EditHistory(const EditHistory&) = delete;
        EditHistory& operator=(const EditHistory&) = delete;

        enum class Scope
        {
            Scene,
            Asset,
        };

        void Record(Scope scope, std::function<bool()> isValid, std::function<void(bool redo)> apply);
        void RecordTransform(const WeakPtr<Actor>& target, const Transformf& before, const Transformf& after);
        void TrackObjectEdits(PropertiesEditor& view, std::size_t firstRow, const SharedRef<Object>& target);
        void AddActor(Scene& scene, const SharedRef<Actor>& actor);
        bool RemoveActor(Scene& scene, const SharedPtr<Actor>& actor);
        void AddComponent(Actor& actor, const Type& type);
        void RemoveComponent(Actor& actor, const SharedPtr<Component>& component);
        bool CanUndo() const noexcept;
        bool CanRedo() const noexcept;
        void Undo();
        void Redo();
        void DiscardSceneEdits() noexcept;

    private:
        using ObjectId = std::size_t;
        struct ObjectState;
        struct ComponentState;
        struct ActorState;

        ObjectId GetId(const SharedRef<Object>& object);
        SharedPtr<Object> Resolve(ObjectId id) const noexcept;
        ObjectState Capture(Object& object);
        void Restore(Object& object, const ObjectState& state);
        ComponentState CaptureComponent(Component& component);
        ActorState CaptureActor(Actor& actor);
        SharedRef<Component> ConstructComponent(const ComponentState& state);
        void RestoreComponent(Component& component, const ComponentState& state);
        void RecordActorPresence(Scene& scene, ActorState state, std::size_t position, bool isAddition);
        void RecordComponentPresence(Actor& actor, ComponentState state, std::size_t position, bool isAddition);

        struct EditTransaction
        {
            Scope Owner;
            std::function<bool()> IsValid;
            std::function<void(bool redo)> Apply;
        };

        std::vector<EditTransaction> m_entries;
        std::size_t m_cursor = 0;
        std::vector<WeakPtr<Object>> m_targets;
        ScriptActorFactory* m_factory;
        ScriptComponentInspectorBridge* m_inspector;
    };
}
