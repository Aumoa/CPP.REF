#pragma once

#include "NativeComponentInspector.h"
#include "ComponentInspector.generated.h"

namespace libe
{
    class Actor;
    void DrawReflectedActorFields(PropertiesEditor& view, const PropertyDrawerRegistry& drawers, Actor& actor);

    class SceneEdits;
    class ScriptComponentInspectorBridge;

    LIBECLASS()
    class CameraInspector final : public NativeComponentInspector
    {
        GENERATED_BODY()

    public:
        virtual const Type* GetComponentType() const noexcept override;
        virtual void Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
            const WeakPtr<Component>& component) const override;
    };

    LIBECLASS()
    class DirectionalLightInspector final : public NativeComponentInspector
    {
        GENERATED_BODY()

    public:
        virtual const Type* GetComponentType() const noexcept override;
        virtual void Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
            const WeakPtr<Component>& component) const override;
    };

    LIBECLASS()
    class StaticMeshInspector final : public NativeComponentInspector
    {
        GENERATED_BODY()

    public:
        virtual const Type* GetComponentType() const noexcept override;
        virtual void Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
            const WeakPtr<Component>& component) const override;
    };

    class ComponentInspector
    {
    public:
        void RegisterAssembly(const Assembly& assembly);
        void Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers, Actor& actor,
            const SharedPtr<ScriptComponentInspectorBridge>& scripts, SceneEdits& history);
        SharedPtr<Component> GetComponentAt(std::size_t row) const noexcept;
        SharedPtr<Component> GetMaterialTargetAt(std::size_t row) const noexcept;

    private:
        const NativeComponentInspector* Find(const Type& type) const noexcept;
        std::unordered_map<const Type*, SharedRef<NativeComponentInspector>> m_inspectors;
        std::unordered_map<std::size_t, WeakPtr<Component>> m_sections;
        std::unordered_map<std::size_t, WeakPtr<Component>> m_materialFields;
    };
}
