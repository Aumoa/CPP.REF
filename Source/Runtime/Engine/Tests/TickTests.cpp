#include "FrameTimer.h"
#include "Scene.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

namespace
{
    void Require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    class TickComponent final : public libe::Component
    {
    public:
        TickComponent(std::vector<int>& calls, int id) : m_calls(calls), m_id(id)
        {
            SetTickEnabled(true);
        }

        virtual void Tick(float deltaTime) override
        {
            Require(deltaTime == 0.25f, "Component receives frame delta in seconds.");
            m_calls.push_back(m_id);
            if (RemoveOwnerOnTick)
            {
                GetOwner()->Destroy();
            }
        }

        bool RemoveOwnerOnTick = false;

    private:
        std::vector<int>& m_calls;
        int m_id;
    };

    class TickActor final : public libe::Actor
    {
    public:
        explicit TickActor(std::vector<int>& calls) : m_calls(calls)
        {
            SetTickEnabled(true);
        }

        virtual void Tick(float deltaTime) override
        {
            Require(deltaTime == 0.25f, "Actor receives frame delta in seconds.");
            m_calls.push_back(1);
            if (ReenterOnTick)
            {
                GetScene()->Tick(deltaTime);
            }

            if (AddComponentOnTick)
            {
                AddComponent<TickComponent>(m_calls, 3);
                AddComponentOnTick = false;
            }
        }

        bool AddComponentOnTick = false;
        bool ReenterOnTick = false;

    private:
        std::vector<int>& m_calls;
    };
}

#if defined(LIBE_TEST_SUITE)
int RunTickTests()
#else
int main()
#endif
{
    try
    {
        libe::FrameTimer timer;
        Require(timer.Advance() >= 0.0f, "Frame timer is monotonic.");
        timer.Reset();
        Require(timer.Advance() >= 0.0f, "Frame timer resets.");

        libe::Scene scene;
        std::vector<int> calls;
        const auto reference = scene.CreateActor<TickActor>(calls);
        auto* actor = static_cast<TickActor*>(reference.Get());
        const auto componentReference = actor->AddComponent<TickComponent>(calls, 2);
        auto* component = componentReference.Get();
        actor->AddComponentOnTick = true;
        Require(scene.HasTickableObjects(), "Enabled objects keep frames active.");
        scene.Tick(0.25f);
        Require(calls == std::vector<int>({1, 2}), "New components wait until the next tick.");
        calls.clear();
        scene.Tick(0.25f);
        Require(calls == std::vector<int>({1, 2, 3}), "Actor ticks before its components.");

        calls.clear();
        actor->SetActive(false);
        Require(!scene.HasTickableObjects(), "An inactive actor and its components are not tickable.");
        scene.Tick(0.25f);
        Require(calls.empty() && scene.ContainsActor(reference), "Deactivation preserves actor ownership and suppresses ticks.");
        actor->SetActive(true);
        scene.Tick(0.25f);
        Require(calls == std::vector<int>({1, 2, 3}), "Reactivation preserves the actor's and components' tick settings.");

        calls.clear();
        actor->ReenterOnTick = true;
        bool reentryRejected = false;
        try
        {
            scene.Tick(0.25f);
        }
        catch (const std::logic_error&)
        {
            reentryRejected = true;
        }

        Require(reentryRejected, "Recursive ticks are rejected.");
        actor->ReenterOnTick = false;
        calls.clear();
        actor->SetTickEnabled(false);
        component->RemoveOwnerOnTick = true;
        scene.Tick(0.25f);
        Require(calls == std::vector<int>({2}) && !scene.ContainsActor(reference),
            "Removing the owner prevents later components from ticking.");
        Require(!scene.HasTickableObjects(), "An empty scene can wait for events.");

        bool invalidRejected = false;
        try
        {
            scene.Tick(std::numeric_limits<float>::infinity());
        }
        catch (const std::invalid_argument&)
        {
            invalidRejected = true;
        }

        Require(invalidRejected, "Invalid delta time is rejected.");

        Require(scene.GetPlayTimeSeconds() == 0.0, "Edit ticks leave the play clock at zero.");
        scene.BeginPlay();
        scene.Tick(0.25f);
        scene.Tick(0.5f);
        Require(scene.GetPlayTimeSeconds() == 0.75, "Play time advances with simulation even in an empty scene.");
        scene.EndPlay();
        Require(scene.GetPlayTimeSeconds() == 0.0, "Ending Play clears its clock.");
        scene.BeginPlay();
        scene.Tick(0.125f);
        Require(scene.GetPlayTimeSeconds() == 0.125, "Each Play starts a fresh clock.");
        scene.EndPlay();
        std::cout << "Tick checks passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
