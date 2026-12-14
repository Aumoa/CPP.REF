#pragma once

#include "Archive.h"
#include "AssetMetadata.h"
#include "ScriptText.h"

namespace libe
{
    class Material;
    class DataAsset;

    template<class T>
    inline constexpr std::string_view kAssetRefType = {};

    template<>
    inline constexpr std::string_view kAssetRefType<Material> = kMaterialAssetType;

    template<>
    inline constexpr std::string_view kAssetRefType<DataAsset> = kDataAssetType;

    namespace detail
    {
        inline void DescribeAssetReference(ArchiveSchemaBuilder& builder, std::string_view schemaName,
            std::string_view assetType)
        {
            ArchiveSchemaBuilder payload(assetType);
            payload.Field<String>("type");
            payload.Field<String>("guid");
            builder.Name(schemaName);
            builder.Field("$asset", payload.Build());
        }

        inline void SerializeAssetReference(Archive& archive, const ArchiveSchema& schema,
            std::string_view assetType, std::string& guid)
        {
            archive.Schema(schema, [&]
            {
                archive.Record(0, [&]
                {
                    const String expected(std::u16string(assetType.begin(), assetType.end()));
                    auto type = expected;
                    String value(std::u16string(guid.begin(), guid.end()));
                    archive.Field(0, type);
                    archive.Field(1, value);
                    if (archive.IsLoading())
                    {
                        if (type != expected)
                        {
                            throw std::runtime_error("Asset reference type does not match the field type.");
                        }
                        auto decoded = ScriptText{value}.ToAscii();
                        if (!decoded.empty() && !IsAssetGuid(decoded))
                        {
                            throw std::runtime_error("Invalid asset reference GUID.");
                        }
                        guid = std::move(decoded);
                    }
                });
            });
        }
    }

    // A saved identity. Creating, copying and deserializing it never opens an asset.
    template<class T>
    class AssetRef final
    {
        static_assert(!kAssetRefType<T>.empty(), "AssetRef requires a registered asset type.");

    public:
        AssetRef() = default;
        explicit AssetRef(std::string_view guid) : m_guid(guid)
        {
            if (!guid.empty() && !IsAssetGuid(guid))
            {
                throw std::invalid_argument("Invalid asset reference GUID.");
            }
        }

        explicit operator bool() const noexcept
        {
            return !m_guid.empty();
        }

        const std::string& GetGuid() const noexcept
        {
            return m_guid;
        }

        bool operator==(const AssetRef&) const noexcept = default;

        static const ArchiveSchema& StaticArchiveSchema()
        {
            static const auto schema = []
            {
                ArchiveSchemaBuilder reference;
                detail::DescribeAssetReference(reference, "libe::AssetRef", kAssetRefType<T>);
                return reference.Build();
            }();
            return schema;
        }

        void Serialize(Archive& archive)
        {
            detail::SerializeAssetReference(archive, StaticArchiveSchema(), kAssetRefType<T>, m_guid);
        }

    private:
        std::string m_guid;
    };
}
