#pragma once

#include "SharedRef.h"
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace libe
{
    class Actor;
    class AssetRegistry;
    class String;
    class Scene;

    inline constexpr std::string_view kSceneAssetType = "Scene";

    // Deterministic versioned YAML snapshot of the supported scene data.
    std::string SerializeScene(const Scene& scene);
    // Creates a companion metadata file on first save and preserves it on later saves.
    std::string SaveScene(const std::filesystem::path& path, const Scene& scene);
    // Creates a detached, fully restored scene or throws without changing the active scene.
    using ScriptActorConstructor = std::function<SharedRef<Actor>(const String&)>;
    SharedRef<Actor> ConstructSceneActor(Scene& scene, const String& scriptType, const ScriptActorConstructor& constructor);
    SharedRef<Scene> LoadScene(const std::filesystem::path& path, const AssetRegistry& assets,
        const ScriptActorConstructor& constructor = {});
}
