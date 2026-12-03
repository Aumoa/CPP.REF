#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace libe
{
    // Borrowed for the duration of a synchronous binding call.
    struct ScenePropertyBytes
    {
        std::span<const std::byte> Value;
    };

    namespace bindings
    {
        struct ScenePropertyBytesArgument
        {
            uint64_t Address;
            uint64_t Length;
        };

        inline ScenePropertyBytesArgument ScenePropertyBytesToBoundary(const ScenePropertyBytes& data) noexcept
        {
            return
            {
                .Address = reinterpret_cast<uintptr_t>(data.Value.data()),
                .Length = data.Value.size(),
            };
        }

        inline ScenePropertyBytes ScenePropertyBytesFromBoundary(ScenePropertyBytesArgument data) noexcept
        {
            return
            {
                .Value = data.Length == 0 ? std::span<const std::byte>() :
                    std::span(reinterpret_cast<const std::byte*>(static_cast<uintptr_t>(data.Address)), data.Length),
            };
        }
    }
}
