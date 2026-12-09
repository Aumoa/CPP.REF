#pragma once

#include <memory>

namespace libe
{
    class Scene;

    // Optional simulation backend for a running Scene. All calls use the Scene's owner thread.
    class SceneSimulation
    {
    public:
        virtual ~SceneSimulation() noexcept = default;
        virtual void Advance(Scene& scene, float deltaTime) = 0;
    };

    using SceneSimulationFactory = std::unique_ptr<SceneSimulation>(*)();

    // A target may register one backend before any Scene starts playing.
    void RegisterSceneSimulation(SceneSimulationFactory factory) noexcept;
}
