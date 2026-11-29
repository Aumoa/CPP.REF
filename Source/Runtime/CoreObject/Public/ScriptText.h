#pragma once

#include "String_.h"
#include <cstdint>
#include <stdexcept>

namespace libe
{
    // Text carried across a synchronous binding call. The wire view borrows from its caller.
    struct ScriptText
    {
        String Value;

        std::string ToAscii() const
        {
            const auto view = Value.View();
            std::string result;
            result.reserve(view.size());
            for (auto character : view)
            {
                if (character > 0x7f)
                {
                    throw std::invalid_argument("Expected ASCII text.");
                }
                result.push_back(static_cast<char>(character));
            }
            return result;
        }
    };

    namespace bindings
    {
        struct ScriptTextArgument
        {
            uint64_t Address;
            uint64_t Length;
        };

        inline ScriptTextArgument ScriptTextToBoundary(const ScriptText& text) noexcept
        {
            const auto view = text.Value.View();
            return ScriptTextArgument
            {
                .Address = reinterpret_cast<uintptr_t>(view.data()),
                .Length = view.size(),
            };
        }

        inline ScriptText ScriptTextFromBoundary(ScriptTextArgument text)
        {
            const auto* data = reinterpret_cast<const char16_t*>(static_cast<uintptr_t>(text.Address));
            return ScriptText
            {
                .Value = text.Length == 0 ? String() : String(std::u16string_view(data, text.Length)),
            };
        }
    }
}
