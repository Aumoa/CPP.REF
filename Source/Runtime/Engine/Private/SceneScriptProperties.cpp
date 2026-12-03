#include "SceneScriptProperties.h"

#include "BinarySerializer.h"
#include "MemoryArchive.h"
#include "ScriptActorFactory.h"
#include "YamlSerializer.h"

namespace libe
{
    namespace
    {
        std::string ReadDescriptorText(MemoryReader& input)
        {
            uint32_t length;
            input << length;
            if (length > input.GetRemainingBytes().value())
            {
                throw std::runtime_error("Truncated archive schema name.");
            }
            std::string text(length, '\0');
            input.ReadBytes(std::as_writable_bytes(std::span(text.data(), text.size())));
            return text;
        }

        ArchiveSchema ReadDescriptor(MemoryReader& input, unsigned depth)
        {
            uint8_t kind;
            uint8_t width;
            input << kind << width;
            auto name = ReadDescriptorText(input);
            uint32_t count;
            input << count;
            if (depth >= 32 || kind > static_cast<uint8_t>(ArchiveScalar::Record) ||
                count > input.GetRemainingBytes().value() / 14)
            {
                throw std::runtime_error("Invalid Script Actor property schema descriptor.");
            }

            const auto scalar = static_cast<ArchiveScalar>(kind);
            if (scalar != ArchiveScalar::Record)
            {
                if (count != 0)
                {
                    throw std::runtime_error("Expected a scalar Script Actor property.");
                }
                return ArchiveSchema(scalar, width);
            }
            ArchiveSchemaBuilder builder(name);
            for (uint32_t index = 0; index < count; ++index)
            {
                const auto key = ReadDescriptorText(input);
                builder.Field(key, ReadDescriptor(input, depth + 1));
            }
            return builder.Build();
        }

        void Transfer(Archive& source, Archive& destination, const ArchiveSchema& schema, bool sparse)
        {
            if (schema.GetKind() != ArchiveScalar::Record)
            {
                source.CopyScalarTo(destination, schema);
                return;
            }

            const auto fields = schema.GetFields();
            for (std::size_t index = 0; index < fields.size(); ++index)
            {
                bool present = false;
                source.Record(index, [&]
                {
                    present = true;
                    if (sparse)
                    {
                        destination << present;
                        Transfer(source, destination, fields[index], true);
                    }
                    else
                    {
                        destination.Record(index, [&]
                        {
                            Transfer(source, destination, fields[index], false);
                        });
                    }
                });
                if (sparse && !present)
                {
                    destination << present;
                }
            }
        }
    }

    SceneScriptProperties::SceneScriptProperties(ScriptActorFactory* factory) noexcept : m_factory(factory)
    {
    }

    const ArchiveSchema* SceneScriptProperties::GetSchema(Actor& actor)
    {
        const auto* type = actor.GetManagedType();
        if (!type || !m_factory)
        {
            return nullptr;
        }
        const auto& name = type->GetQualifiedName();
        auto [entry, inserted] = m_schemas.try_emplace(name);
        if (inserted)
        {
            const auto descriptor = m_factory->ExchangeProperties(actor, ScenePropertyOperation::Describe);
            if (!descriptor.empty())
            {
                MemoryReader reader(descriptor);
                entry->second.emplace(ReadDescriptor(reader, 0));
                if (reader.GetRemainingBytes() != 0 || entry->second->GetKind() != ArchiveScalar::Record)
                {
                    throw std::runtime_error("Invalid Script Actor property schema.");
                }
            }
        }
        return entry->second ? &*entry->second : nullptr;
    }

    std::string SceneScriptProperties::WriteYaml(Actor& actor)
    {
        const auto* schema = GetSchema(actor);
        if (!schema)
        {
            return {};
        }

        const auto bytes = m_factory->ExchangeProperties(actor, ScenePropertyOperation::Capture);
        BinaryReader source(std::span<const std::byte>(bytes.data(), bytes.size()));
        YamlWriter yaml;
        source.Schema(*schema, [&]
        {
            yaml.Schema(*schema, [&]
            {
                Transfer(source, yaml, *schema, false);
            });
        });
        if (source.GetRemainingBytes() != 0)
        {
            throw std::runtime_error("Trailing Script Actor property data.");
        }
        return yaml.GetSerializer().GetText();
    }

    void SceneScriptProperties::ReadYaml(Actor& actor, const YamlNode& node)
    {
        const auto* schema = GetSchema(actor);
        if (!schema)
        {
            throw std::runtime_error("No schema for the Script Actor's serialized properties.");
        }

        YamlReader yaml(node);
        MemoryWriter payload;
        yaml.Schema(*schema, [&]
        {
            Transfer(yaml, payload, *schema, true);
        });
        m_factory->ExchangeProperties(actor, ScenePropertyOperation::RestoreYaml, payload.GetData());
    }

    void SceneScriptProperties::ReadCooked(Actor& actor, std::span<const std::byte> bytes)
    {
        if (!actor.GetManagedType() || !m_factory)
        {
            throw std::runtime_error("Cooked Script Actor properties require a Script Actor.");
        }
        m_factory->ExchangeProperties(actor, ScenePropertyOperation::RestoreCooked, bytes);
    }
}
