#pragma once

#include "AssetRegistry.h"
#include "BinarySerializer.h"
#include "Object.h"
#include "String_.h"
#include <cstring>

namespace libe
{
    constexpr uint64_t CookedWireIdentity(std::string_view text) noexcept
    {
        uint64_t hash = 14695981039346656037ull;
        for (const unsigned char value : text)
        {
            hash = (hash ^ value) * 1099511628211ull;
        }
        return hash;
    }

    inline constexpr auto kSceneWire = "scene/2;actors[script:string;properties:LRA2;components[tag:u8;properties:LRA2;mesh:string;material:string]]";
    inline constexpr auto kScriptSceneWire = "scene/3;actors[script:string;properties:LRA2;components[tag:u8;properties:LRA2;mesh:string;material:string];scriptProperties:optional-LRA2]";
    inline constexpr auto kSkeletalSceneWire = "scene/4;actors[script:string;properties:LRA2;components[tag:u8;properties:LRA2;mesh:string;material:string;tag5:clip:string];scriptProperties:optional-LRA2]";
    inline constexpr auto kMaterialWire = "material/2;shader:string;layout:u64;values:2x4xf32;roughness:f32;metallic:f32;tint:bool+3xf32";
    inline constexpr auto kTexturedMaterialWire = "material/3;shader:string;layout:u64;values:2x4xf32;roughness:f32;metallic:f32;tint:bool+3xf32;baseColorTexture:string";
    inline constexpr auto kVariableMaterialWire = "material/4;shader:string;layout:u64;count:u32;values:countx4xf32;roughness:f32;metallic:f32;tint:bool+3xf32;baseColorTexture:string";

    class CookedAssetReader final
    {
    public:
        CookedAssetReader(std::string_view contents, std::string_view magic, uint64_t schema)
            : m_input(std::as_bytes(std::span(contents.data(), contents.size())))
        {
            if (!contents.starts_with(magic))
            {
                throw std::runtime_error("Invalid cooked asset format.");
            }
            std::array<std::byte, 4> header;
            m_input.ReadBytes(header);
            uint64_t identity;
            m_input << identity;
            if (identity != schema)
            {
                throw std::runtime_error("Cooked asset envelope schema mismatch.");
            }
        }

        template<class T>
        T Value()
        {
            T value;
            m_input << value;
            return value;
        }

        String Text()
        {
            return Value<String>();
        }

        std::string Reference()
        {
            const auto text = Text();
            std::string result;
            result.reserve(text.Length());
            for (const auto unit : text.View())
            {
                if (unit > 0x7f)
                {
                    throw std::runtime_error("Expected an ASCII asset GUID.");
                }
                result += static_cast<char>(unit);
            }
            return result;
        }

        uint32_t Count(std::size_t minimumRecordBytes)
        {
            const auto count = Value<uint32_t>();
            if (count > m_input.GetRemainingBytes().value() / minimumRecordBytes)
            {
                throw std::runtime_error("Truncated cooked asset records.");
            }
            return count;
        }

        void ObjectValues(Object& object, const AssetRegistry& assets)
        {
            const auto data = Payload();
            BinaryReader reader(std::span<const std::byte>(data.data(), data.size()));
            reader.SetReadContext(&assets);
            reader << object;
            if (reader.GetRemainingBytes() != 0)
            {
                throw std::runtime_error("Trailing cooked object data.");
            }
        }

        std::vector<std::byte> Payload()
        {
            const auto size = Value<uint32_t>();
            if (size > m_input.GetRemainingBytes().value())
            {
                throw std::runtime_error("Truncated cooked object payload.");
            }
            std::vector<std::byte> data(size);
            m_input.ReadBytes(data);
            return data;
        }

        void Finish() const
        {
            if (m_input.GetRemainingBytes() != 0)
            {
                throw std::runtime_error("Trailing cooked asset data.");
            }
        }

    private:
        MemoryReader m_input;
    };
}
