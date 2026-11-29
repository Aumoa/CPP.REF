#include "ScriptActorFactory.h"

#include <stdexcept>
#include <utility>

namespace libe
{
    namespace
    {
        thread_local SharedPtr<ScriptActorFactory> s_playerStartupFactory;
    }

    SharedRef<Actor> ScriptActorFactory::Construct(const String& type)
    {
        try
        {
            Create(ScriptText
            {
                .Value = type,
            });
            auto result = std::exchange(m_result, nullptr);
            if (!result)
            {
                throw std::runtime_error("The Script actor constructor did not return an Actor.");
            }
            return result.AsRef();
        }
        catch (...)
        {
            m_result.Reset();
            throw;
        }
    }

    void ScriptActorFactory::Create(const ScriptText&)
    {
    }

    void ScriptActorFactory::Submit(const SharedRef<Actor>& actor)
    {
        m_result = actor;
    }

    void ScriptActorFactory::RegisterForPlayerStartup()
    {
        s_playerStartupFactory = AsRef();
    }

    SharedPtr<ScriptActorFactory> ScriptActorFactory::TakePlayerStartupFactory() noexcept
    {
        return std::exchange(s_playerStartupFactory, nullptr);
    }
}
