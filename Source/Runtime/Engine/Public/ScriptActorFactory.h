#pragma once

#include "Actor.h"
#include "SharedRef.h"
#include "ScriptActorFactory.generated.h"

namespace libe
{
    LIBECLASS()
    class ScriptActorFactory : public Object
    {
        GENERATED_BODY()

    public:
        SharedRef<Actor> Construct(const String& type);

        LIBEFUNCTION()
        virtual void Create(const ScriptText& type);

        LIBEFUNCTION()
        void Submit(const SharedRef<Actor>& actor);

        // The next standalone Launch consumes this owner-thread registration.
        LIBEFUNCTION()
        void RegisterForPlayerStartup();
        static SharedPtr<ScriptActorFactory> TakePlayerStartupFactory() noexcept;

    private:
        SharedPtr<Actor> m_result;
    };
}
