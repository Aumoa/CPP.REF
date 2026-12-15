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
        return static_pointer_cast<Actor>(ConstructObject(type, false));
    }

    SharedRef<Component> ScriptActorFactory::ConstructComponent(const String& type)
    {
        return static_pointer_cast<Component>(ConstructObject(type, true));
    }

    SharedRef<Object> ScriptActorFactory::ConstructObject(const String& type, bool isComponent)
    {
        try
        {
            const ScriptText request
            {
                .Value = type,
            };
            if (isComponent)
            {
                CreateComponent(request);
            }
            else
            {
                Create(request);
            }
            auto result = std::exchange(m_result, nullptr);
            if (!result || (isComponent ? !dynamic_pointer_cast<Component>(result) : !dynamic_pointer_cast<Actor>(result)))
            {
                throw std::runtime_error("The script constructor did not return an object.");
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

    void ScriptActorFactory::CreateComponent(const ScriptText&)
    {
    }

    bool ScriptActorFactory::ManageSession(ScriptSessionOperation)
    {
        return false;
    }

    void ScriptActorFactory::Submit(const SharedRef<Actor>& actor)
    {
        m_result = actor;
    }

    void ScriptActorFactory::SubmitComponent(const SharedRef<Component>& component)
    {
        m_result = component;
    }

    std::vector<std::byte> ScriptActorFactory::ExchangeProperties(Actor& actor, ScenePropertyOperation operation,
        std::span<const std::byte> bytes)
    {
        if (m_propertyActor)
        {
            throw std::logic_error("Cannot enter a second Script Actor property transfer.");
        }

        m_propertyActor = &actor;
        try
        {
            TransferProperties(operation, ScenePropertyBytes
            {
                .Value = bytes,
            });
            m_propertyActor = nullptr;
            return std::exchange(m_propertyBytes, {});
        }
        catch (...)
        {
            m_propertyActor = nullptr;
            m_propertyBytes.clear();
            throw;
        }
    }

    void ScriptActorFactory::TransferProperties(ScenePropertyOperation operation, const ScenePropertyBytes&)
    {
        if (operation == ScenePropertyOperation::RestoreYaml || operation == ScenePropertyOperation::RestoreCooked)
        {
            throw std::runtime_error("The Script actor factory cannot restore scene properties.");
        }
    }

    SharedRef<Actor> ScriptActorFactory::GetPropertyActor()
    {
        if (!m_propertyActor)
        {
            throw std::logic_error("No active Script Actor property transfer.");
        }
        return m_propertyActor->AsRef();
    }

    void ScriptActorFactory::SubmitPropertyBytes(const ScenePropertyBytes& bytes)
    {
        if (!m_propertyActor)
        {
            throw std::logic_error("No active Script Actor property transfer.");
        }
        m_propertyBytes.assign(bytes.Value.begin(), bytes.Value.end());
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
