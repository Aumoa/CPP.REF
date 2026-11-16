#include "Launch.h"

#include "Engine.h"
#include "PlatformProcess.h"
#include <exception>

namespace libe
{
    int LaunchApplication() noexcept
    {
        try
        {
            const auto desc = GetApplicationWindowDesc();
            Engine engine;
            engine.Initialize(desc);
            while (engine.Tick())
            {
            }

            engine.Shutdown();
            return 0;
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
