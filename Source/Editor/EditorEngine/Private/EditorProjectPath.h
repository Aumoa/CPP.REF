#pragma once

#include <string_view>

namespace libe
{
    using EditorProjectPath = std::u16string_view;

    namespace bindings
    {
        // EditorStartup pins a null-terminated path for the duration of Install.
        inline EditorProjectPath ProjectPathFromBoundary(const char16_t* value) noexcept
        {
            return value ? EditorProjectPath(value) : EditorProjectPath();
        }

        inline const char16_t* ProjectPathToBoundary(const EditorProjectPath& value) noexcept
        {
            return value.data();
        }
    }
}
