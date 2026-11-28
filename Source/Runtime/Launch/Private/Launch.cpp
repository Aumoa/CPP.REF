#include "Launch.h"

#include "Engine.h"
#include "ManagedHost.h"
#include "PlatformProcess.h"
#include <exception>
#include <stdexcept>

extern "C" const libe::NativeObjectApi* LibeGetObjectBindingApi() noexcept;

namespace libe
{
    namespace
    {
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
