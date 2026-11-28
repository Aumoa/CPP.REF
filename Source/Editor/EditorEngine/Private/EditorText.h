#pragma once

#include "String_.h"
#include <cstdint>

namespace libe
{
    struct EditorText
    {
        String Value;
    };

    namespace bindings
    {
        struct EditorTextArgument
        {
            uint64_t Address;
            uint64_t Length;
        };

        inline EditorText EditorTextFromBoundary(EditorTextArgument argument)
        {
            if (argument.Length == 0)
            {
                return EditorText();
            }

            const auto* data = reinterpret_cast<const char16_t*>(static_cast<uintptr_t>(argument.Address));
            return EditorText
            {
                .Value = String(std::u16string_view(data, static_cast<std::size_t>(argument.Length))),
            };
        }
    }
}
