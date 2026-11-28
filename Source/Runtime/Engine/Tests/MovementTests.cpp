#include "MovementComponent.h"
#include "Scene.h"

#include <iostream>
#include <stdexcept>

namespace
{
    void Require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }
}

#if defined(LIBE_TEST_SUITE)
int RunMovementTests()
#else
int main()
#endif
{
    try
    {
        libe::Scene scene;
        const auto actor = scene.CreateActor();
        const auto movement = actor->AddComponent<libe::MovementComponent>();
        const auto* movementType = movement->GetType();
        Require(movementType == libe::MovementComponent::StaticType() &&
            movementType->GetBaseType() == libe::Component::StaticType(),
            "Movement reflection preserves its inheritance chain.");

        movement->MoveWorld(libe::Vector3f(1.0f, 2.0f, 3.0f));
        Require(actor->GetTransform().Position == libe::Vector3f(1.0f, 2.0f, 3.0f),
            "Movement applies world displacement.");
        Require(!movement->IsTickEnabled() && !scene.HasTickableObjects(), "Direct movement does not schedule ticks.");

        libe::MovementComponent detached;
        bool rejected = false;
        try
        {
            detached.MoveWorld(libe::Vector3f(1.0f, 0.0f, 0.0f));
        }
        catch (const std::logic_error&)
        {
            rejected = true;
        }

        Require(rejected, "Detached movement is rejected.");
        std::cout << "Movement checks passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
