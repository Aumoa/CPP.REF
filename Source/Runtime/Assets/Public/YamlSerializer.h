#pragma once

#include "AssetYaml.h"
#include "BasicArchive.h"
#include "String_.h"

namespace libe
{
    class YamlSerializerState
    {
    public:
        explicit YamlSerializerState(ArchiveMode mode);
        explicit YamlSerializerState(const YamlNode& document);
        explicit YamlSerializerState(std::string_view text);
        YamlSerializerState(const YamlSerializerState&) = delete;
        YamlSerializerState& operator=(const YamlSerializerState&) = delete;

        std::size_t GetPosition() const noexcept;
        std::optional<std::size_t> GetRemainingBytes() const noexcept
        {
            return std::nullopt;
        }
        void Configure(ArchiveOptions options) noexcept
        {
            m_options = options;
        }
        bool BeginField(std::string_view name, std::string_view formerName = {});
        void EndField() noexcept;
        void TransferScalar(ArchiveScalar kind, std::span<std::byte> bytes);
        void TransferString(String& value);
        void ReadBytes(std::span<std::byte>);
        void WriteBytes(std::span<const std::byte>);
        const YamlNode& GetDocument() const noexcept;
        std::string GetText() const;

    private:
        ArchiveMode m_mode;
        ArchiveOptions m_options;
        YamlNode m_document;
        std::vector<YamlNode*> m_stack;
        std::size_t m_values = 0;
    };

    template<ArchiveMode Direction>
    class YamlSerializer : public YamlSerializerState
    {
    public:
        static constexpr ArchiveMode Mode = Direction;
        static constexpr bool Structured = true;

        YamlSerializer() requires (Direction == ArchiveMode::Saving)
            : YamlSerializerState(Direction)
        {
        }

        explicit YamlSerializer(const YamlNode& document) requires (Direction == ArchiveMode::Loading)
            : YamlSerializerState(document)
        {
        }

        explicit YamlSerializer(std::string_view text) requires (Direction == ArchiveMode::Loading)
            : YamlSerializerState(text)
        {
        }
    };

    using YamlWriter = BasicArchive<YamlSerializer<ArchiveMode::Saving>>;
    using YamlReader = BasicArchive<YamlSerializer<ArchiveMode::Loading>>;
}
