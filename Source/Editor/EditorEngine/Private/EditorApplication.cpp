#include "Launch.h"
#include "EditorWorkspace.h"
#include "Engine.h"
#include "PlatformDefines.h"

namespace libe
{
    ApplicationDesc GetApplicationDesc()
    {
        return ApplicationDesc
        {
            .Window =
            {
                .Title = "libeEngine Editor",
                .Placement = GetEditorWindowPlacement(),
            },
            .Configure = [](Engine& engine)
            {
                if constexpr (PLATFORM_WINDOWS)
                {
                    auto settings = engine.GetRenderSettings();
                    settings.Shadows = ShadowMethod::Adaptive16;
                    engine.SetRenderSettings(settings);
                }
                ConfigureEditorWorkspace(engine);
            },
        };
    }
}
