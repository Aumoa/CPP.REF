#include "MovementComponent.h"
#include "Scene.h"

#include <iostream>
#include <numbers>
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

        const auto parent = scene.CreateActor();
        parent->SetTransform(libe::Transformf
        {
            .Position = libe::Vector3f(4.0f, -2.0f, 5.0f),
            .Rotation = libe::Quaternionf::FromAxisAngle(libe::Vector3f(0, 1, 0), std::numbers::pi_v<float> / 3),
            .Scale = libe::Vector3f(2.0f, -3.0f, 0.5f),
        });
        const auto ancestor = scene.CreateActor();
        ancestor->SetTransform(libe::Transformf
        {
            .Position = libe::Vector3f(-1.0f, 6.0f, 2.0f),
            .Rotation = libe::Quaternionf::FromAxisAngle(libe::Vector3f(0, 0, 1), std::numbers::pi_v<float> / 4),
            .Scale = libe::Vector3f(0.75f, 1.5f, 4.0f),
        });
        parent->SetParent(ancestor);
        actor->SetParent(parent);

        const auto startWorld = actor->GetWorldPosition();
        const auto startRotation = actor->GetTransform().Rotation;
        const auto startScale = actor->GetTransform().Scale;
        const libe::Vector3f displacement(3.0f, -2.0f, 1.0f);
        movement->MoveWorld(displacement);
        Require((actor->GetWorldPosition() - startWorld).NearlyEquals(displacement) &&
            actor->GetTransform().Rotation == startRotation && actor->GetTransform().Scale == startScale,
            "Movement must apply world displacement through rotated, nonuniformly scaled ancestors.");

        ancestor->GetTransform().Scale[2] = 0.0f;
        const auto beforeRejectedMove = actor->GetTransform().Position;
        bool singularRejected = false;
        try
        {
            movement->MoveWorld(displacement);
        }
        catch (const std::domain_error&)
        {
            singularRejected = true;
        }
        Require(singularRejected && actor->GetTransform().Position == beforeRejectedMove,
            "Movement through a singular ancestor must fail without modifying the Actor.");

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
