#pragma once

#include "Archive.h"
#include "AssetYaml.h"
#include <filesystem>
#include <functional>

namespace libe
{
    class AssetRegistry;

    // A value document. Parsing it does not load any referenced assets.
    class DataAsset final
    {
    public:
        static LIBE_GAME_API DataAsset Load(const std::filesystem::path& path);
        LIBE_GAME_API std::string ToYaml() const;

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

        static LIBE_GAME_API DataAsset WriteValues(std::string_view schema, const std::function<void(Archive&)>& serialize);
        LIBE_GAME_API void ReadValues(std::string_view schema, const AssetRegistry* assets,
            const std::function<void(Archive&)>& serialize) const;

        std::string m_schema;
        YamlNode m_properties;
    };
}
