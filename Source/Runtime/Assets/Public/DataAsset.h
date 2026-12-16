#pragma once

#include "NativeGameApi.h"
#include "Archive.h"
#include "AssetYaml.h"
#include <filesystem>
#include <functional>

namespace libe
{
    class AssetRegistry;

    // A value document. Parsing it does not load any referenced assets.
    LIBE_BEGIN_HOST_API
    class ASSETS_API DataAsset final
    {
    public:
        static DataAsset Load(const std::filesystem::path& path);
        std::string ToYaml() const;

        template<class T>
        static DataAsset From(T& values)
        {
            return WriteValues(T::StaticArchiveSchema().GetName(), [&values](Archive& archive)
            {
                values.Serialize(archive);
            });
        }

        template<class T>
        T Read(const AssetRegistry* assets = nullptr) const
        {
            T values = T();
            ReadValues(T::StaticArchiveSchema().GetName(), assets, [&values](Archive& archive)
            {
                values.Serialize(archive);
            });
            return values;
        }

    private:
        DataAsset(std::string schema, YamlNode properties);

        static DataAsset WriteValues(std::string_view schema, const std::function<void(Archive&)>& serialize);
        void ReadValues(std::string_view schema, const AssetRegistry* assets,
            const std::function<void(Archive&)>& serialize) const;

        std::string m_schema;
        YamlNode m_properties;
    };
    LIBE_END_HOST_API
}
