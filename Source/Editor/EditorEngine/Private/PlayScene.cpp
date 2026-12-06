#include "PlayScene.h"
#include "CameraComponent.h"
#include "DirectionalLightComponent.h"
#include "MovementComponent.h"
#include "RotatorComponent.h"
#include "ScriptActorFactory.h"
#include "SkeletalMeshComponent.h"
#include "StaticMeshComponent.h"
#include "Type.h"
#include <typeinfo>
#include <unordered_map>

namespace libe
{
    namespace
    {
        SharedPtr<Component> CopyComponent(Actor& target, const Component& source)
        {
            // Exact types prevent silently slicing native subclasses or managed virtual proxies.
            const auto& type = typeid(source);
            if (type == typeid(CameraComponent))
            {
                return target.AddComponent<CameraComponent>(static_cast<const CameraComponent&>(source).GetCamera());
            }
            if (type == typeid(DirectionalLightComponent))
            {
                const auto& light = static_cast<const DirectionalLightComponent&>(source);
                const auto copy = target.AddComponent<DirectionalLightComponent>();
                copy->SetColor(light.GetColor());
                copy->SetIntensity(light.GetIntensity());
                return copy;
            }
            if (type == typeid(MovementComponent))
            {
                return target.AddComponent<MovementComponent>();
            }
            if (type == typeid(RotatorComponent))
            {
                return target.AddComponent<RotatorComponent>();
            }
            if (type == typeid(StaticMeshComponent))
            {
                const auto copy = target.AddComponent<StaticMeshComponent>();
                const auto& mesh = static_cast<const StaticMeshComponent&>(source);
                copy->SetMesh(mesh.GetMesh());
                copy->SetMaterial(mesh.GetMaterial());
                return copy;
            }
            if (type == typeid(SkeletalMeshComponent))
            {
                const auto copy = target.AddComponent<SkeletalMeshComponent>();
                const auto& mesh = static_cast<const SkeletalMeshComponent&>(source);
                copy->SetMesh(mesh.GetMesh());
                copy->SetMaterial(mesh.GetMaterial());
                copy->SetClip(mesh.GetClip());
                return copy;
            }
            return nullptr;
        }

        String DescribeType(const Object& object, const Type& baseType)
        {
            const auto* type = object.GetType();
            if (type == &baseType)
            {
                return type->GetFullName() + String(u" (derived type)");
            }
            return type->GetFullName();
        }
    }

    SharedPtr<Scene> CreatePlayScene(const Scene& source, String& unsupportedType,
        ScriptActorFactory* factory)
    {
        const auto target = MakeShared<Scene>();
        std::unordered_map<const Actor*, SharedRef<Actor>> copies;
        bool copied = true;
        source.ForEachActor([&](const Actor& actor)
        {
            if (!copied)
            {
                return;
            }
            const auto* managedType = actor.GetManagedType();
            if (managedType == nullptr && typeid(actor) != typeid(Actor))
            {
                unsupportedType = DescribeType(actor, *Actor::StaticType());
                copied = false;
                return;
            }

            const auto copy = ConstructSceneActor(*target,
                managedType == nullptr ? String() : managedType->GetQualifiedName(), factory);
            copies.emplace(&actor, copy);
            copy->SetName(actor.GetName());
            copy->SetTransform(actor.GetTransform());
            copy->SetActive(actor.IsActive());
            copy->SetTickEnabled(actor.IsTickEnabled());
            actor.ForEachComponent([&](const Component& component)
            {
                if (!copied)
                {
                    return;
                }
                if (const auto duplicate = CopyComponent(*copy, component))
                {
                    duplicate->SetTickEnabled(component.IsTickEnabled());
                }
                else
                {
                    unsupportedType = component.GetType()->GetFullName();
                    copied = false;
                }
            }, Actor::ComponentOrder::Attachment);
            if (copied && managedType)
            {
                const auto values = factory->ExchangeProperties(const_cast<Actor&>(actor), ScenePropertyOperation::Capture);
                if (!values.empty())
                {
                    factory->ExchangeProperties(*copy, ScenePropertyOperation::RestoreCooked, values);
                }
            }
        });
        if (!copied)
        {
            return nullptr;
        }
        source.ForEachActor([&](const Actor& actor)
        {
            if (const auto parent = actor.GetParent())
            {
                copies.at(&actor)->SetParent(copies.at(parent.Get()));
            }
        });
        return target.AsPtr();
    }
}
