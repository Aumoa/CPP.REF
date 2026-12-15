#pragma once

#include "Actor.h"
#include "ScenePropertyBytes.h"
#include "SharedRef.h"
#include <vector>
#include "ScriptActorFactory.generated.h"

namespace libe
{
    LIBEENUM()
    enum class ScenePropertyOperation : uint8_t
    {
        Describe,
        Capture,
        RestoreYaml,
        RestoreCooked,
    };

    LIBEENUM()
    enum class ScriptSessionOperation : uint8_t
    {
        SupportsReload,
        PrepareRefresh,
        CommitRefresh,
        DiscardRefresh,
        BeginPlay,
        FinishPlayClone,
        EndPlay,
    };

    LIBECLASS()
    class ScriptActorFactory : public Object
    {
        GENERATED_BODY()

    public:
        SharedRef<Actor> Construct(const String& type);
        SharedRef<Component> ConstructComponent(const String& type);

        LIBEFUNCTION()
        virtual void Create(const ScriptText& type);
        LIBEFUNCTION()
        virtual void CreateComponent(const ScriptText& type);

        LIBEFUNCTION()
        void Submit(const SharedRef<Actor>& actor);
        LIBEFUNCTION()
        void SubmitComponent(const SharedRef<Component>& component);

        std::vector<std::byte> ExchangeProperties(Actor& actor, ScenePropertyOperation operation,
            std::span<const std::byte> bytes = {});

        LIBEFUNCTION()
        virtual void TransferProperties(ScenePropertyOperation operation, const ScenePropertyBytes& bytes);
        LIBEFUNCTION()
        virtual bool ManageSession(ScriptSessionOperation operation);

        LIBEFUNCTION()
        SharedRef<Actor> GetPropertyActor();

        LIBEFUNCTION()
        void SubmitPropertyBytes(const ScenePropertyBytes& bytes);

        // The next standalone Launch consumes this owner-thread registration.
        LIBEFUNCTION()
        void RegisterForPlayerStartup();
        static SharedPtr<ScriptActorFactory> TakePlayerStartupFactory() noexcept;

    private:
        SharedRef<Object> ConstructObject(const String& type, bool isComponent);
        SharedPtr<Object> m_result;
        Actor* m_propertyActor = nullptr;
        std::vector<std::byte> m_propertyBytes;
    };
}
