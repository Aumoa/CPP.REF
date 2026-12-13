#include "PlayScene.h"
#include "AssetRegistry.h"
#include "BinarySerializer.h"
#include "CameraComponent.h"
#include "DirectionalLightComponent.h"
#include "MovementComponent.h"
#include "SceneFile.h"
#include "ScriptActorFactory.h"
#include "SkeletalMeshComponent.h"
#include "StaticMeshComponent.h"
#include "Type.h"
#include "YamlSerializer.h"
#include <typeinfo>
#include <unordered_map>

namespace libe
{
    namespace
    {
        SharedPtr<Component> CopyComponent(Actor& target, const Component& source, const Assembly* gameAssembly,
            const AssetRegistry* assets)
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
            const auto* reflectedType = source.GetType();
            if (source.GetManagedType() || !reflectedType->IsExactNativeType(source) ||
                !IsSceneValueComponentType(*reflectedType))
            {
                return nullptr;
            }

            if (gameAssembly && reflectedType->GetAssembly()->GetName() == gameAssembly->GetName())
            {
                // A new DLL can change field order. Restore by name and retain defaults for new fields.
                const auto& current = detail::FindSceneComponentType(gameAssembly->GetName(),
                    reflectedType->GetFullName(), gameAssembly);
                YamlWriter saved;
                const_cast<Component&>(source).Serialize(saved);
                const auto copy = target.AddComponent(current);
                YamlReader input(saved.GetSerializer().GetDocument());
                input.SetReadContext(assets);
                copy->Serialize(input);
                return copy;
            }

            BinaryWriter values;
            const_cast<Component&>(source).Serialize(values);
            const auto copy = target.AddComponent(*reflectedType);
            BinaryReader input(values.GetSerializer().GetData());
            input.SetReadContext(assets);
            copy->Serialize(input);
            return copy;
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
        ScriptActorFactory* factory, const Assembly* gameAssembly)
    {
        const auto target = MakeShared<Scene>();
        const auto assets = source.GetAssets();
        target->SetAssets(assets);
        std::unordered_map<const Actor*, SharedRef<Actor>> copies;
        bool copied = true;
        source.ForEachActor([&](const Actor& actor)
        {
            if (!copied)
            {
                return;
            }
            const auto* managedType = actor.GetManagedType();
            const auto* type = actor.GetType();
            const bool native = managedType == nullptr && typeid(actor) != typeid(Actor);
            if (native && (!IsSceneActorType(*type) || !type->IsExactNativeType(actor)))
            {
                unsupportedType = DescribeType(actor, *Actor::StaticType());
                copied = false;
                return;
            }

            const auto copy = native ? CreateSceneActor(FindSceneActorType(
                type->GetAssembly()->GetName(), type->GetFullName(), gameAssembly)) :
                ConstructSceneActor(*target, managedType == nullptr ? String() : managedType->GetQualifiedName(), factory);
            if (native)
            {
                target->AddActor(copy);
                RestoreSceneActor(*copy, actor, assets.get());
            }
            else
            {
                copy->SetName(actor.GetName());
                copy->SetTransform(actor.GetTransform());
                copy->SetActive(actor.IsActive());
                copy->SetTickEnabled(actor.IsTickEnabled());
            }
            copies.emplace(&actor, copy);
            actor.ForEachComponent([&](const Component& component)
            {
                if (!copied)
                {
                    return;
                }
                if (const auto duplicate = CopyComponent(*copy, component, gameAssembly, assets.get()))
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
