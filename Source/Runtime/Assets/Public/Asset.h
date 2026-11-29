#pragma once

#include "Object.h"
#include "ScriptText.h"
#include "ReflectionMacros.h"
#include <string>
#include <string_view>
#include <utility>
#include "Asset.generated.h"

namespace libe
{
    LIBECLASS()
    class Asset : public Object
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
}
