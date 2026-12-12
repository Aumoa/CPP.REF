#pragma once

#include "Object.h"
#include "NativeGameApi.h"
#include "ScriptText.h"
#include "ReflectionMacros.h"
#include <string>
#include <string_view>
#include <utility>
#include "Asset.generated.h"

namespace libe
{
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(push)
#pragma warning(disable: 4251 4275)
#endif
    LIBECLASS()
    class LIBE_GAME_API Asset : public Object
    {
        GENERATED_BODY()

    public:
        // Empty for assets created in memory without an authored identity.
        std::string_view GetGuid() const noexcept
        {
            return m_guid;
        }

        LIBEFUNCTION()
        bool HasGuid(const ScriptText& value) const
        {
            return m_guid == value.ToAscii();
        }

    protected:
        explicit Asset(std::string guid = {}) noexcept
            : m_guid(std::move(guid))
        {
        }

    private:
        std::string m_guid;
    };
#if PLATFORM_WINDOWS && defined(LIBE_NATIVE_GAME_HOST)
#pragma warning(pop)
#endif
}
