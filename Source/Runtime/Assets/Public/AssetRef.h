#pragma once

#include "Archive.h"
#include "AssetMetadata.h"
#include "ScriptText.h"

namespace libe
{
    class Material;

    template<class T>
    inline constexpr std::string_view kAssetRefType = {};

    template<>
    inline constexpr std::string_view kAssetRefType<Material> = kMaterialAssetType;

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
                ArchiveSchemaBuilder payload;
                payload.Name(kAssetRefType<T>);
                payload.Field<String>("type");
                payload.Field<String>("guid");
                ArchiveSchemaBuilder reference("libe::AssetRef");
                reference.Field("$asset", payload.Build());
                return reference.Build();
            }();
            return schema;
        }

        void Serialize(Archive& archive)
        {
            archive.Schema(StaticArchiveSchema(), [&]
            {
                archive.Record(0, [&]
                {
                    const String expected(std::u16string(kAssetRefType<T>.begin(), kAssetRefType<T>.end()));
                    auto type = expected;
                    String guid(std::u16string(m_guid.begin(), m_guid.end()));
                    archive.Field(0, type);
                    archive.Field(1, guid);
                    if (archive.IsLoading())
                    {
                        if (type != expected)
                        {
                            throw std::runtime_error("Asset reference type does not match the field type.");
                        }
                        *this = AssetRef(ScriptText{guid}.ToAscii());
                    }
                });
            });
        }

    private:
        std::string m_guid;
    };
}
