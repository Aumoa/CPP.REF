#pragma once

#include "AssetMetadata.h"
#include "AssetRegistry.h"
#include "BuildConfig.h"
#include "Engine.h"
#include "Launch.h"
#include "SceneFile.h"
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace libe
{
    // One session per application, independent of the number of drawable lifetimes.
    class PlayerSession final
    {
    public:
        PlayerSession() = default;
        PlayerSession(const PlayerSession&) = delete;
        PlayerSession& operator=(const PlayerSession&) = delete;

        void Start(Engine& engine, const ApplicationDesc& desc, const std::filesystem::path& root,
            ScriptActorFactory* factory = nullptr)
        {
            if constexpr (!LIBE_EDITOR)
            {
                LoadStartupScene(engine, root, factory);
            }

            if (desc.Configure)
            {
                desc.Configure(engine);
            }
            if constexpr (!LIBE_EDITOR)
            {
                m_scene = engine.GetScene();
                if (m_scene)
                {
                    m_scene->BeginPlay();
                }
            }
        }

        ~PlayerSession() noexcept
        {
            if (m_scene)
            {
                m_scene->EndPlay();
            }
        }

    private:
        static void LoadStartupScene(Engine& engine, const std::filesystem::path& root, ScriptActorFactory* factory)
        {
            const auto content = root / "GameContent";
            const auto index = content / "Scenes.txt";
            if (!std::filesystem::exists(index))
            {
                return;
            }

            std::ifstream file(index, std::ios::binary);
            if (!file)
            {
                throw std::runtime_error("Could not open GameContent/Scenes.txt.");
            }

            char first[37];
            if (!file.getline(first, sizeof(first)) && file.eof() && file.gcount() == 0)
            {
                return;
            }
            if (!file || !IsAssetGuid(first))
            {
                throw std::runtime_error("Invalid startup scene GUID in GameContent/Scenes.txt.");
            }

            auto assets = std::make_shared<AssetRegistry>(std::vector<std::filesystem::path>
            {
                content / "Assets",
            }, root / "Shaders");
            const auto issues = assets->Refresh();
            if (!issues.empty())
            {
                throw std::runtime_error(issues.front());
            }
            const auto path = assets->FindPath(first);
            if (!path)
            {
                throw std::runtime_error("Packaged startup scene GUID '" + std::string(first) + "' was not found.");
            }
            const auto scene = LoadScene(*path, *assets, factory);
            scene->SetAssets(std::move(assets));
            engine.ReplaceScene(scene);
        }

        SharedPtr<Scene> m_scene = nullptr;
    };
}
