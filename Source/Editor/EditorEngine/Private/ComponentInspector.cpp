#include "ComponentInspector.h"

#include "Actor.h"
#include "CameraComponent.h"
#include "DirectionalLightComponent.h"
#include "PropertiesEditor.h"
#include "StaticMeshComponent.h"
#include "Type.h"
#include <algorithm>
#include <cmath>
#include <numbers>

namespace libe
{
    namespace
    {
        constexpr float kDegreesPerRadian = 180.0f / std::numbers::pi_v<float>;
        constexpr float kMinClipDistance = 0.0001f;
        constexpr float kMaxClipDistance = 1.0e9f;

        template<class Reader, class Writer>
        void AddCameraField(PropertiesEditor& view, const PropertyDrawerRegistry& drawers, String label,
            const WeakPtr<CameraComponent>& target, Reader read, Writer write,
            PropertyDrawerRegistry::DrawField custom = nullptr)
        {
            TypedPropertyHandle<float> property(
                [target, read]() -> std::optional<float>
                {
                    if (const auto camera = target.Lock())
                    {
                        return std::invoke(read, camera->GetCamera());
                    }
                    return std::nullopt;
                },
                [target, write](const float& value)
                {
                    if (const auto camera = target.Lock(); camera && std::isfinite(value))
                    {
                        std::invoke(write, camera->GetCamera(), value);
                    }
                });
            property.Label = std::move(label);
            drawers.Build(view, property, custom);
        }

        void DrawAngle(PropertiesEditor& view, const PropertyHandle& property)
        {
            FloatPropertyDrawer::BuildNumber(view, property, 0.25);
        }

        void BuildCameraFields(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
            const WeakPtr<Component>& component, PropertyDrawerRegistry::DrawField angleDrawer = nullptr)
        {
            const WeakPtr<CameraComponent> target(static_pointer_cast<CameraComponent>(component.Lock()));
            AddCameraField(view, drawers, String(u"FOV (deg)"), target, [](const Camera& optics)
            {
                return optics.VerticalFovRadians * kDegreesPerRadian;
            }, [](Camera& optics, float value)
            {
                if (value >= 1.0f && value <= 179.0f)
                {
                    optics.VerticalFovRadians = value / kDegreesPerRadian;
                }
            }, angleDrawer);

            AddCameraField(view, drawers, String(u"Near Clip"), target, &Camera::NearPlane,
                [](Camera& optics, float value)
                {
                    if (value >= kMinClipDistance && value <= kMaxClipDistance && value < optics.FarPlane)
                    {
                        optics.NearPlane = value;
                    }
                });
            AddCameraField(view, drawers, String(u"Far Clip"), target, &Camera::FarPlane,
                [](Camera& optics, float value)
                {
                    if (value <= kMaxClipDistance && value > optics.NearPlane && value >= kMinClipDistance)
                    {
                        optics.FarPlane = value;
                    }
                });
        }

        void BuildDefaultCamera(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
            const WeakPtr<Component>& component)
        {
            BuildCameraFields(view, drawers, component);
        }

        void BuildCamera(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
            const WeakPtr<Component>& component)
        {
            view.AddHeading(String(u"Lens"));
            BuildCameraFields(view, drawers, component, &DrawAngle);
        }

        void BuildDirectionalLight(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
            const WeakPtr<Component>& component)
        {
            const WeakPtr<DirectionalLightComponent> target(static_pointer_cast<DirectionalLightComponent>(component.Lock()));
            TypedPropertyHandle<float> intensity(
                [target]() -> std::optional<float>
                {
                    if (const auto light = target.Lock())
                    {
                        return light->GetIntensity();
                    }
                    return std::nullopt;
                },
                [target](const float& value)
                {
                    if (const auto light = target.Lock(); light && std::isfinite(value))
                    {
                        light->SetIntensity(std::max(0.0f, value));
                    }
                });
            intensity.Label = String(u"Intensity");
            drawers.Build(view, intensity);
        }

        void BuildStaticMesh(PropertiesEditor& view, const PropertyDrawerRegistry&, const WeakPtr<Component>& component)
        {
            const WeakPtr<StaticMeshComponent> target(static_pointer_cast<StaticMeshComponent>(component.Lock()));
            auto getMesh = [target]() -> SharedPtr<StaticMesh>
            {
                if (const auto meshComponent = target.Lock())
                {
                    return meshComponent->GetMesh();
                }
                return nullptr;
            };
            const auto initialMesh = getMesh();
            view.Observe([getMesh, previous = WeakPtr<StaticMesh>(initialMesh),
                hadMesh = static_cast<bool>(initialMesh)]() mutable
            {
                const auto mesh = getMesh();
                const bool hasMesh = static_cast<bool>(mesh);
                if (hasMesh == hadMesh && previous.Lock() == mesh)
                {
                    return false;
                }
                previous = WeakPtr<StaticMesh>(mesh);
                hadMesh = hasMesh;
                return true;
            });
            view.AddReadOnlyText(String(u"Mesh"),
            {
                .Read = [getMesh]
                {
                    if (const auto mesh = getMesh())
                    {
                        return String::Format(u"{} triangles", mesh->GetIndices().size() / 3);
                    }
                    return String(u"None");
                },
                .Write = {},
            });
            view.AddReadOnlyText(String(u"Material"),
            {
                .Read = [target]
                {
                    if (const auto mesh = target.Lock())
                    {
                        if (const auto material = mesh->GetMaterial())
                        {
                            return material->GetName();
                        }
                    }
                    return String(u"Default");
                },
                .Write = {},
            });
        }
    }

    ComponentInspector::ComponentInspector()
        : m_editors
        {
            {CameraComponent::StaticType(), Entry{&BuildDefaultCamera, &BuildCamera}},
            {DirectionalLightComponent::StaticType(), Entry{&BuildDirectionalLight}},
            {StaticMeshComponent::StaticType(), Entry{&BuildStaticMesh}},
        }
    {
    }

    void ComponentInspector::Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers, Actor& actor)
    {
        m_sections.clear();
        actor.ForEachComponent([&](Component& component)
        {
            const auto* type = component.GetType();
            const auto row = view.AddComponentSection(type->GetName());
            const WeakPtr<Component> target(component.AsRef());
            m_sections.emplace(row, target);
            const auto entry = m_editors.find(type);
            if (entry != m_editors.end())
            {
                const auto& editor = entry->second;
                const auto build = editor.CustomEditor ? editor.CustomEditor : editor.DefaultEditor;
                build(view, drawers, target);
            }
        }, Actor::ComponentOrder::Attachment);
    }

    SharedPtr<Component> ComponentInspector::GetComponentAt(std::size_t row) const noexcept
    {
        const auto entry = m_sections.find(row);
        return entry == m_sections.end() ? nullptr : entry->second.Lock();
    }
}
