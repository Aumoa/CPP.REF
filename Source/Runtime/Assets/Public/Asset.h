#pragma once

#include "Object.h"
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

    protected:
        explicit Asset(std::string guid = {}) noexcept
            : m_guid(std::move(guid))
        {
        }

    private:
        std::string m_guid;
    };
}
