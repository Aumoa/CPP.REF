#pragma once

#include "SharedRef.h"
#include <filesystem>
#include <string>
#include <string_view>

namespace libe
{
    class Actor;
    class Assembly;
    class AssetRegistry;
    class Type;
    class String;
    class Scene;
    class ScriptActorFactory;

    inline constexpr std::string_view kSceneAssetType = "Scene";

    // Native types with a reflected factory and no legacy asset-reference requirements.
    bool IsSceneValueComponentType(const Type& type);
    bool IsSceneActorType(const Type& type);
    const Type& FindSceneActorType(const String& module, const String& name, const Assembly* gameAssembly);
    SharedRef<Actor> CreateSceneActor(const Type& type);
    void RestoreSceneActor(Actor& actor, const Actor& source, const AssetRegistry* assets = nullptr);

    namespace detail
    {
        const Type& FindSceneComponentType(const String& module, const String& name, const Assembly* gameAssembly);
        SharedRef<Scene> DeserializeScene(std::string_view contents, const AssetRegistry& assets,
            ScriptActorFactory* factory, const Assembly* gameAssembly);
    }

    // Deterministic versioned YAML snapshot of the supported scene data.
    std::string SerializeScene(const Scene& scene, ScriptActorFactory* factory = nullptr);
    // Creates a companion metadata file on first save and preserves it on later saves.
    std::string SaveScene(const std::filesystem::path& path, const Scene& scene, ScriptActorFactory* factory = nullptr);
    // Creates a detached, fully restored scene or throws without changing the active scene.
    SharedRef<Actor> ConstructSceneActor(Scene& scene, const String& scriptType, ScriptActorFactory* factory);
    SharedRef<Scene> LoadScene(const std::filesystem::path& path, const AssetRegistry& assets,
        ScriptActorFactory* factory = nullptr, const Assembly* gameAssembly = nullptr);
}
