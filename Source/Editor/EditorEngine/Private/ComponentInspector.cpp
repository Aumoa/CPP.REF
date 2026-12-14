#include "ComponentInspector.h"

#include "Actor.h"
#include "AssetRef.h"
#include "CameraComponent.h"
#include "DirectionalLightComponent.h"
#include "SceneEdits.h"
#include "PropertyVisitor.h"
#include "ScriptComponentInspectorBridge.h"
#include "SkeletalMeshComponent.h"
#include "StaticMeshComponent.h"
#include "Type.h"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace libe
{
    namespace
    {
        constexpr float kDegreesPerRadian = 180.0f / std::numbers::pi_v<float>;
        constexpr float kMinClipDistance = 0.0001f;
        constexpr float kMaxClipDistance = 1.0e9f;

        String FieldLabel(std::string_view name)
        {
            if (name.starts_with("m_"))
            {
                name.remove_prefix(2);
            }
            std::u16string label;
            for (const auto character : name)
            {
                if (character >= 'A' && character <= 'Z' && !label.empty() &&
                    label.back() >= u'a' && label.back() <= u'z')
                {
                    label.push_back(u' ');
                }
                label.push_back(character == '_' ? u' ' : static_cast<char16_t>(character));
            }
            if (!label.empty() && label.front() >= u'a' && label.front() <= u'z')
            {
                label.front() -= u'a' - u'A';
            }
            return String(std::move(label));
        }

        class ReflectedFields final : public PropertyVisitor
        {
        public:
            ReflectedFields(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
                const WeakPtr<Object>& target, bool hideActorBase = false)
                : m_view(view), m_drawers(drawers), m_target(target), m_hideActorBase(hideActorBase)
            {
            }

        private:
            virtual bool BeginRecord(std::string_view name) override
            {
                if (m_hideActorBase && m_records.empty() && name == "m_transform")
                {
                    return false;
                }
                m_records.push_back(m_prefix);
                m_prefix = m_prefix + FieldLabel(name) + TEXT(" / ");
                return true;
            }

            virtual void EndRecord() override
            {
                m_prefix = std::move(m_records.back());
                m_records.pop_back();
            }

            virtual void Visit(std::string_view name, std::type_index type, void* value) override
            {
                if (m_hideActorBase && m_records.empty() &&
                    (name == "m_name" || name == "m_isActive" || name == "m_transform"))
                {
                    return;
                }
                const auto label = m_prefix + FieldLabel(name);
                const auto drawAssetReference = [&]<class T>(std::type_identity<T>)
                {
                    if (type != typeid(T))
                    {
                        return false;
                    }
                    auto property = Bind(*static_cast<T*>(value));
                    property.Label = label;
                    m_drawers.BuildAssetReference(m_view, property);
                    return true;
                };
                if (drawAssetReference(std::type_identity<AssetRef<Material>>()) ||
                    drawAssetReference(std::type_identity<SharedPtr<Material>>()) ||
                    drawAssetReference(std::type_identity<AssetRef<DataAsset>>()))
                {
                    return;
                }
                const auto draw = [&]<class... T>(std::type_identity<T>...)
                {
                    return ((type == typeid(T) && Draw(label, *static_cast<T*>(value))) || ...);
                };
                if (!draw(std::type_identity<bool>(), std::type_identity<String>(), std::type_identity<float>(),
                    std::type_identity<double>(), std::type_identity<int8_t>(), std::type_identity<uint8_t>(),
                    std::type_identity<int16_t>(), std::type_identity<uint16_t>(), std::type_identity<int32_t>(),
                    std::type_identity<uint32_t>(), std::type_identity<int64_t>(), std::type_identity<uint64_t>(),
                    std::type_identity<Vector2f>(), std::type_identity<Vector3f>(), std::type_identity<Vector4f>(),
                    std::type_identity<Transformf>()))
                {
                    m_view.AddText(label,
                    {
                        .Read = []
                        {
                            return TEXT("No drawer");
                        },
                        .Write = {},
                    });
                }
            }

            template<class T>
            TypedPropertyHandle<T> Bind(T& value) const
            {
                return TypedPropertyHandle<T>(
                    [target = m_target, value = &value]() -> std::optional<T>
                    {
                        if (const auto owner = target.Lock())
                        {
                            return *value;
                        }
                        return std::nullopt;
                    },
                    [target = m_target, value = &value](const T& replacement)
                    {
                        if (const auto owner = target.Lock())
                        {
                            *value = replacement;
                        }
                    });
            }

            template<class T>
            bool Draw(const String& label, T& value)
            {
                auto property = Bind(value);
                property.Label = label;
                if constexpr (std::same_as<T, Vector2f> || std::same_as<T, Vector3f> || std::same_as<T, Vector4f>)
                {
                    if (!m_drawers.TryBuild(m_view, property))
                    {
                        constexpr std::u16string_view kAxes = u"XYZW";
                        std::vector<PropertiesEditor::NumberField> fields;
                        for (std::size_t axis = 0; axis < std::size(value.Values); ++axis)
                        {
                            fields.push_back(PropertiesEditor::NumberField
                            {
                                .Label = String(kAxes[axis]),
                                .Binding = PropertyDrawerRegistry::Bind(m_view, Bind(value[axis])),
                            });
                        }
                        m_view.AddRow(label, std::move(fields));
                    }
                }
                else if constexpr (std::same_as<T, Transformf>)
                {
                    return m_drawers.TryBuild(m_view, property);
                }
                else
                {
                    m_drawers.BuildValue(m_view, property);
                }
                return true;
            }

            PropertiesEditor& m_view;
            const PropertyDrawerRegistry& m_drawers;
            WeakPtr<Object> m_target;
            bool m_hideActorBase;
            String m_prefix;
            std::vector<String> m_records;
        };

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
            view.AddText(String(u"Mesh"),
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
        }

        template<class MeshComponent>
        void BuildMaterialField(PropertiesEditor& view, MeshComponent& component)
        {
            const WeakPtr<MeshComponent> target(component.AsRef());
            const auto readMaterial = [target]
            {
                if (const auto mesh = target.Lock())
                {
                    if (const auto material = mesh->GetMaterial())
                    {
                        return material->GetName();
                    }
                }
                return String(u"Default");
            };
            view.Observe([readMaterial, previous = readMaterial()]() mutable
            {
                auto current = readMaterial();
                if (current == previous)
                {
                    return false;
                }
                previous = std::move(current);
                return true;
            });
            view.AddText(String(u"Material"),
            {
                .Read = readMaterial,
                .Write = {},
            });
        }
    }

    void NativeComponentInspector::DrawDefault(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
        const WeakPtr<Component>& component)
    {
        if (const auto target = component.Lock())
        {
            ReflectedFields visitor(view, drawers, component);
            target->VisitProperties(visitor);
        }
    }

    void DrawReflectedActorFields(PropertiesEditor& view, const PropertyDrawerRegistry& drawers, Actor& actor)
    {
        ReflectedFields visitor(view, drawers, WeakPtr<Object>(actor.AsRef()), true);
        actor.VisitProperties(visitor);
    }

    const Type* CameraInspector::GetComponentType() const noexcept
    {
        return CameraComponent::StaticType();
    }

    void CameraInspector::Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
        const WeakPtr<Component>& component) const
    {
        BuildCamera(view, drawers, component);
    }

    const Type* DirectionalLightInspector::GetComponentType() const noexcept
    {
        return DirectionalLightComponent::StaticType();
    }

    void DirectionalLightInspector::Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
        const WeakPtr<Component>& component) const
    {
        BuildDirectionalLight(view, drawers, component);
    }

    const Type* StaticMeshInspector::GetComponentType() const noexcept
    {
        return StaticMeshComponent::StaticType();
    }

    void StaticMeshInspector::Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers,
        const WeakPtr<Component>& component) const
    {
        BuildStaticMesh(view, drawers, component);
    }

    void ComponentInspector::RegisterAssembly(const Assembly& assembly)
    {
        const auto* base = NativeComponentInspector::StaticType();
        for (const auto* type : assembly.GetTypes())
        {
            if (!base->IsAssignableFrom(*type) || !type->CanCreateInstance())
            {
                continue;
            }

            auto inspector = static_pointer_cast<NativeComponentInspector>(type->CreateInstance());
            const auto* target = inspector->GetComponentType();
            if (!target || !Component::StaticType()->IsAssignableFrom(*target))
            {
                throw std::logic_error("A native Inspector must target a reflected Component type.");
            }
            if (!m_inspectors.try_emplace(target, std::move(inspector)).second)
            {
                throw std::logic_error("Multiple native Inspectors target the same Component type.");
            }
        }
    }

    const NativeComponentInspector* ComponentInspector::Find(const Type& type) const noexcept
    {
        for (auto* current = &type; current; current = current->GetBaseType())
        {
            if (const auto entry = m_inspectors.find(current); entry != m_inspectors.end())
            {
                return entry->second.Get();
            }
        }
        return nullptr;
    }

    void ComponentInspector::Build(PropertiesEditor& view, const PropertyDrawerRegistry& drawers, Actor& actor,
        const SharedPtr<ScriptComponentInspectorBridge>& scripts, SceneEdits& history)
    {
        m_sections.clear();
        m_materialFields.clear();
        actor.ForEachComponent([&](Component& component)
        {
            const auto* type = component.GetType();
            const auto* managedType = component.GetManagedType();
            const auto row = view.AddComponentSection(managedType ? managedType->GetFullName() : type->GetName());
            const WeakPtr<Component> target(component.AsRef());
            m_sections.emplace(row, target);
            const auto* inspector = Find(*type);
            const auto firstField = view.GetRowCount();
            if (!scripts || !scripts->Build(view, drawers, target, inspector))
            {
                if (inspector)
                {
                    inspector->Build(view, drawers, target);
                }
                else
                {
                    NativeComponentInspector::DrawDefault(view, drawers, target);
                }
            }
            history.TrackObjectEdits(view, firstField, component.AsRef());
            const auto materialRow = view.GetRowCount();
            if (auto* mesh = dynamic_cast<StaticMeshComponent*>(&component))
            {
                BuildMaterialField(view, *mesh);
            }
            else if (auto* skeletal = dynamic_cast<SkeletalMeshComponent*>(&component))
            {
                BuildMaterialField(view, *skeletal);
            }
            if (view.GetRowCount() != materialRow)
            {
                m_materialFields.emplace(materialRow, target);
            }
        }, Actor::ComponentOrder::Attachment);
    }

    SharedPtr<Component> ComponentInspector::GetComponentAt(std::size_t row) const noexcept
    {
        const auto entry = m_sections.find(row);
        return entry == m_sections.end() ? nullptr : entry->second.Lock();
    }

    SharedPtr<Component> ComponentInspector::GetMaterialTargetAt(std::size_t row) const noexcept
    {
        const auto entry = m_materialFields.find(row);
        return entry == m_materialFields.end() ? nullptr : entry->second.Lock();
    }
}
