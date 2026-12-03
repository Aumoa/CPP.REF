#pragma once

#include "ArchiveSchema.h"
#include "String_.h"
#include <map>
#include <optional>
#include <span>

namespace libe
{
    class Actor;
    class ScriptActorFactory;
    struct YamlNode;

    class SceneScriptProperties
    {
    public:
        explicit SceneScriptProperties(ScriptActorFactory* factory) noexcept;
        std::string WriteYaml(Actor& actor);
        void ReadYaml(Actor& actor, const YamlNode& node);
        void ReadCooked(Actor& actor, std::span<const std::byte> bytes);

    private:
        const ArchiveSchema* GetSchema(Actor& actor);

        ScriptActorFactory* m_factory;
        std::map<String, std::optional<ArchiveSchema>> m_schemas;
    };
}
