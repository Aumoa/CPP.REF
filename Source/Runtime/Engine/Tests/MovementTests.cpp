#include "DebugCameraMovementComponent.h"
#include "Scene.h"

#include <cmath>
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

    bool Near(float left, float right)
    {
        return std::abs(left - right) < 0.0001f;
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
        const auto actorReference = scene.CreateActor();
        auto* actor = actorReference.Get();
        const auto reference = actor->AddComponent<libe::DebugCameraMovementComponent>();
        auto* movement = reference.Get();
        const auto* movementType = movement->GetType();
        Require(movementType == libe::DebugCameraMovementComponent::StaticType() &&
            movementType->GetBaseType() == libe::MovementComponent::StaticType() &&
            movementType->GetBaseType()->GetBaseType() == libe::Component::StaticType(),
            "Movement reflection preserves its inheritance chain.");
        Require(scene.GetType() == libe::Scene::StaticType() &&
            scene.GetType()->GetBaseType() == libe::Object::StaticType(), "Scene has its own reflection metadata.");
        libe::KeyboardState input;
        Require(!movement->IsTickEnabled(), "Movement is initially idle.");

        input.SetDown(libe::Key::W, true);
        movement->SetInput(input);
        scene.Tick(0.5f);
        Require(Near(actor->GetTransform().Position[2], -1.0f), "Forward movement uses seconds.");

        input.SetDown(libe::Key::D, true);
        movement->SetInput(input);
        const auto before = actor->GetTransform().Position;
        scene.Tick(0.5f);
        Require(Near((actor->GetTransform().Position - before).Length(), 1.0f), "Diagonal movement is normalized.");

        input.Clear();
        input.SetDown(libe::Key::Left, true);
        movement->SetInput(input);
        scene.Tick(1.0f);
        const auto forward = actor->GetTransform().Rotation.RotateVector(libe::Vector3f(0.0f, 0.0f, -1.0f));
        Require(Near(forward[0], -1.0f) && Near(forward[2], 0.0f), "Yaw rotates the camera around world up.");

        input.Clear();
        movement->SetInput(input);
        Require(!movement->IsTickEnabled() && !scene.HasTickableObjects(), "Released keys stop ticking.");
        movement->MoveWorld(libe::Vector3f(1.0f, 2.0f, 3.0f));
        Require(Near(actor->GetTransform().Position[1], 2.0f), "Base movement applies world displacement.");

        libe::DebugCameraMovementComponent detached;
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
