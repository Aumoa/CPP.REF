#include "Launch.h"

#include "AssetMetadata.h"
#include "AssetRegistry.h"
#include "Engine.h"
#include "ManagedHost.h"
#include "PlatformProcess.h"
#include "SceneFile.h"
#include <exception>
#include <fstream>
#include <stdexcept>

extern "C" const libe::NativeObjectApi* LibeGetObjectBindingApi() noexcept;

namespace libe
{
    namespace
    {
        void LoadStartupScene(Engine& engine)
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

            AssetRegistry assets(
            {
                content / "Assets",
            }, executable / "Shaders");
            const auto issues = assets.Refresh();
            if (!issues.empty())
            {
                throw std::runtime_error(issues.front());
            }
            const auto path = assets.FindPath(first);
            if (!path)
            {
                throw std::runtime_error("Packaged startup scene GUID '" + std::string(first) + "' was not found.");
            }
            engine.ReplaceScene(LoadScene(*path, assets));
        }

        struct Application
        {
            Engine Instance;
            const NativeObjectApi* Objects = nullptr;
            std::exception_ptr Failure;
        };

        int32_t RunNative(void* context, const char* windowTitle) noexcept
        {
            auto& application = *static_cast<Application*>(context);
            try
            {
                auto desc = GetApplicationDesc();
                if (windowTitle != nullptr)
                {
                    desc.Window.Title = windowTitle;
                }
                application.Instance.Initialize(desc.Window);
                if constexpr (!LIBE_EDITOR)
                {
                    LoadStartupScene(application.Instance);
                }
                if (desc.Configure != nullptr)
                {
                    desc.Configure(application.Instance);
                }

                while (application.Instance.Tick())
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

            return result;
        }
        catch (const std::exception& exception)
        {
            PlatformProcess::WriteError(exception.what());
            return 1;
        }
        catch (...)
        {
            PlatformProcess::WriteError("Unknown application initialization or event-loop failure.");
            return 1;
        }
    }
}
