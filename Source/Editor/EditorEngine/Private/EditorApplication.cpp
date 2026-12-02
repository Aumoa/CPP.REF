#include "Launch.h"
#include "EditorWorkspace.h"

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
            .Configure = ConfigureEditorWorkspace,
        };
    }
}
