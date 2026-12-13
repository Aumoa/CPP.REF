#include "Launch.h"
#include "Log.h"
#include "Internal/LogHistory.h"

#include "AssetMetadata.h"
#include "AssetRegistry.h"
#include "Engine.h"
#include "BuildConfig.h"
#if LIBE_SERVER
#include "ServerLoop.h"
#endif
#include "ManagedHost.h"
#include "PlatformProcess.h"
#include "SceneFile.h"
#include "ScriptActorFactory.h"
#include <exception>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

extern "C" const libe::NativeObjectApi* LibeGetObjectBindingApi() noexcept;

namespace libe
{
    namespace
    {
        void LoadStartupScene(Engine& engine, const SharedPtr<ScriptActorFactory>& factory)
        {
            const auto executable = PlatformProcess::GetExecutablePath().parent_path();
            const auto content = executable / "GameContent";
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
            }, executable / "Shaders");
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
            const auto scene = LoadScene(*path, *assets, factory.Get());
            scene->SetAssets(std::move(assets));
            engine.ReplaceScene(scene);
        }

        struct Application
        {
            Engine Instance;
            const NativeObjectApi* Objects = nullptr;
            std::exception_ptr Failure;

            ~Application()
            {
                // A managed startup can fail before the native loop consumes the factory.
                ScriptActorFactory::TakePlayerStartupFactory();
            }
        };

        struct PlayerScene
        {
            SharedPtr<Scene> SceneToEnd;

            ~PlayerScene()
            {
                if (SceneToEnd)
                {
                    SceneToEnd->EndPlay();
                }
            }
        };

        int32_t RunNative(void* context, const char* windowTitle) noexcept
        {
            auto& application = *static_cast<Application*>(context);
            try
            {
                const auto factory = ScriptActorFactory::TakePlayerStartupFactory();
                auto desc = GetApplicationDesc();
#if LIBE_SERVER
                (void)windowTitle;
                ServerLoop loop(desc.ServerTickRate);
#else
                if (windowTitle != nullptr)
                {
                    desc.Window.Title = windowTitle;
                }
                application.Instance.Initialize(desc.Window);
#endif
                if constexpr (!LIBE_EDITOR)
                {
                    LoadStartupScene(application.Instance, factory);
                }
                if (desc.Configure != nullptr)
                {
                    desc.Configure(application.Instance);
                }

                PlayerScene player;
                if constexpr (!LIBE_EDITOR)
                {
                    player.SceneToEnd = application.Instance.GetScene();
                    if (player.SceneToEnd)
                    {
                        player.SceneToEnd->BeginPlay();
                    }
#if LIBE_SERVER
                    loop.Start();
#else
                    application.Instance.ResetFrameTimer();
#endif
                }

#if LIBE_SERVER
                while (loop.Tick(application.Instance))
#else
                while (application.Instance.Tick())
#endif
                {
                    if (application.Objects != nullptr)
                    {
                        application.Objects->Collect();
                    }
                }

                return 0;
            }
            catch (...)
            {
                application.Failure = std::current_exception();
                return 1;
            }
        }
    }

    int LaunchApplication(std::span<const char* const> arguments) noexcept
    {
        try
        {
            detail::StartLogFile(PlatformProcess::GetExecutablePath());
            Log::Info(u"Application starting", u"Launch");
            Application application;
            const auto managed = GetManagedApplicationDesc();
            int result = 0;
            if (managed.AssemblyName != nullptr)
            {
                application.Objects = LibeGetObjectBindingApi();
                if (application.Objects == nullptr)
                {
                    throw std::runtime_error("The target native object binding API could not be initialized.");
                }

                result = RunManagedApplication(managed, *application.Objects, RunNative, &application, arguments);
            }
            else
            {
                result = RunNative(&application, nullptr);
            }

            // The managed binding session has drained before Engine destroys native resources.
            if (application.Failure)
            {
                std::rethrow_exception(application.Failure);
            }
            if (result != 0)
            {
                throw std::runtime_error("The managed application failed without a diagnostic.");
            }

            Log::Info(u"Application stopping", u"Launch");
            return result;
        }
        catch (const std::exception& exception)
        {
            detail::LogException(u"Application failed", exception.what(), u"Launch");
            PlatformProcess::WriteError(exception.what());
            return 1;
        }
        catch (...)
        {
            Log::Error(u"Unknown application initialization or event-loop failure.", u"Launch");
            PlatformProcess::WriteError("Unknown application initialization or event-loop failure.");
            return 1;
        }
    }
}
