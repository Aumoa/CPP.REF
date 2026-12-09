#include "BoxColliderComponent.h"
#include "RigidBodyComponent.h"
#include "Scene.h"
#include "SceneSimulation.h"
#pragma push_macro("check")
#undef check
#include <PxPhysicsAPI.h>
#pragma pop_macro("check")
#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <stdexcept>
#include <unordered_map>

namespace libe
{
    namespace
    {
        using namespace physx;

        constexpr float kStepSeconds = 1.0f / 60.0f;
        constexpr float kMaxBacklog = kStepSeconds * 8.0f;

        struct ReleasePhysX
        {
            template<class T>
            void operator()(T* pointer) const noexcept
            {
                pointer->release();
            }
        };

        template<class T>
        using PxOwner = std::unique_ptr<T, ReleasePhysX>;

        template<class T>
        PxOwner<T> Own(T* pointer, const char* error)
        {
            if (!pointer)
            {
                throw std::runtime_error(error);
            }
            return PxOwner<T>(pointer);
        }

        struct Sdk
        {
            PxDefaultAllocator Allocator;
            PxDefaultErrorCallback Errors;
            PxOwner<PxFoundation> Foundation = Own(PxCreateFoundation(PX_PHYSICS_VERSION, Allocator, Errors),
                "Could not initialize the PhysX foundation.");
            PxOwner<PxPhysics> Physics = Own(PxCreatePhysics(PX_PHYSICS_VERSION, *Foundation, PxTolerancesScale()),
                "Could not initialize the PhysX SDK.");
            PxOwner<PxDefaultCpuDispatcher> Dispatcher = Own(PxDefaultCpuDispatcherCreate(0),
                "Could not create the PhysX CPU dispatcher.");
        };

        std::shared_ptr<Sdk> AcquireSdk()
        {
            // Scene simulation is created and released on the engine owner thread.
            static std::weak_ptr<Sdk> sdk;
            auto instance = sdk.lock();
            if (!instance)
            {
                instance = std::make_shared<Sdk>();
                sdk = instance;
            }
            return instance;
        }

        PxVec3 ToPhysX(const Vector3f& value) noexcept
        {
            return PxVec3(value[0], value[1], value[2]);
        }

        PxQuat ToPhysX(const Quaternionf& value) noexcept
        {
            return PxQuat(value.Vector_[0], value.Vector_[1], value.Vector_[2], value.W);
        }

        bool IsPositive(const PxVec3& value) noexcept
        {
            return value.isFinite() && value.x > 0.0f && value.y > 0.0f && value.z > 0.0f;
        }

        std::optional<PxVec3> GetHalfExtents(const Actor& actor, const BoxColliderComponent& collider,
            const Quaternionf& rotation)
        {
            const auto size = collider.GetSize();
            auto scale = actor.GetTransform().Scale;
            if (actor.GetParent())
            {
                const auto world = actor.GetWorldMatrix();
                for (std::size_t axis = 0; axis < 3; ++axis)
                {
                    const Vector3f edge(world[axis][0], world[axis][1], world[axis][2]);
                    Vector3f basis;
                    basis[axis] = 1.0f;
                    const auto direction = rotation.RotateVector(basis);
                    const auto projected = Vector3f::Dot(edge, direction);
                    // A PhysX box has orthogonal axes and cannot represent world shear.
                    if ((edge - direction * projected).Length() > 0.0001f * std::abs(projected))
                    {
                        return std::nullopt;
                    }
                    scale[axis] = projected;
                }
            }

            const PxVec3 halfExtents(0.5f * size[0] * std::abs(scale[0]), 0.5f * size[1] * std::abs(scale[1]),
                0.5f * size[2] * std::abs(scale[2]));
            if (!IsPositive(halfExtents))
            {
                return std::nullopt;
            }
            return halfExtents;
        }

        PxFilterFlags Filter(PxFilterObjectAttributes, PxFilterData, PxFilterObjectAttributes, PxFilterData,
            PxPairFlags& flags, const void*, PxU32)
        {
            flags = PxPairFlag::eCONTACT_DEFAULT;
            return PxFilterFlag::eDEFAULT;
        }

        struct Body
        {
            WeakPtr<Actor> Owner;
            PxOwner<PxRigidActor> Native;
            PxVec3 HalfExtents;
            float Mass;
            PxTransform LastPose;
            bool IsPresent = true;
        };

        class PhysXScene final : public SceneSimulation
        {
        public:
            virtual void Advance(Scene& scene, float deltaTime) override
            {
                m_backlog = std::min(m_backlog + deltaTime, kMaxBacklog);
                if (m_backlog < kStepSeconds)
                {
                    return;
                }

                for (auto& entry : m_bodies)
                {
                    entry.second.IsPresent = false;
                }
                scene.ForEachActor([&](Actor& actor)
                {
                    Synchronize(actor);
                });
                std::erase_if(m_bodies, [](const auto& entry)
                {
                    return !entry.second.IsPresent;
                });

                while (!m_bodies.empty() && m_backlog >= kStepSeconds)
                {
                    m_scene->simulate(kStepSeconds);
                    if (!m_scene->fetchResults(true))
                    {
                        throw std::runtime_error("Could not finish a PhysX simulation step.");
                    }
                    m_backlog -= kStepSeconds;
                }
                if (m_bodies.empty())
                {
                    m_backlog = 0.0f;
                }

                for (auto& entry : m_bodies)
                {
                    auto& body = entry.second;
                    if (body.Mass > 0.0f)
                    {
                        const auto pose = body.Native->getGlobalPose();
                        auto& transform = entry.first->GetTransform();
                        transform.Position = Vector3f(pose.p.x, pose.p.y, pose.p.z);
                        transform.Rotation = Quaternionf(pose.q.x, pose.q.y, pose.q.z, pose.q.w);
                        body.LastPose = PxTransform(pose.p, ToPhysX(transform.Rotation.Normalized()));
                    }
                }
            }

        private:
            void Initialize()
            {
                if (m_scene)
                {
                    return;
                }
                auto sdk = AcquireSdk();
                auto& physics = *sdk->Physics;
                PxSceneDesc settings(physics.getTolerancesScale());
                settings.gravity = PxVec3(0.0f, -9.81f, 0.0f);
                settings.cpuDispatcher = sdk->Dispatcher.get();
                settings.filterShader = Filter;
                auto scene = Own(physics.createScene(settings), "Could not create the PhysX scene.");
                auto material = Own(physics.createMaterial(0.6f, 0.5f, 0.0f),
                    "Could not create the default PhysX material.");

                m_sdk = std::move(sdk);
                m_scene = std::move(scene);
                m_material = std::move(material);
            }

            void Synchronize(Actor& actor)
            {
                if (!actor.IsActiveInHierarchy())
                {
                    return;
                }
                const auto collider = actor.GetComponent<BoxColliderComponent>();
                if (!collider)
                {
                    return;
                }
                const auto rigidBody = actor.GetComponent<RigidBodyComponent>();
                const auto mass = rigidBody ? rigidBody->GetMass() : 0.0f;
                if (rigidBody && (!std::isfinite(mass) || mass <= 0.0f || actor.GetParent()))
                {
                    return;
                }

                const auto rotation = actor.GetWorldRotation();
                const auto extent = GetHalfExtents(actor, *collider, rotation);
                const PxTransform pose(ToPhysX(actor.GetWorldPosition()), ToPhysX(rotation));
                if (!extent || !pose.isValid())
                {
                    return;
                }

                const auto existing = m_bodies.find(&actor);
                if (existing != m_bodies.end())
                {
                    auto& body = existing->second;
                    if (!body.Owner.IsExpired() && body.HalfExtents == *extent && body.Mass == mass)
                    {
                        if (!(body.LastPose.p == pose.p) || !(body.LastPose.q == pose.q))
                        {
                            body.Native->setGlobalPose(pose);
                            body.LastPose = pose;
                        }
                        body.IsPresent = true;
                        return;
                    }
                    m_bodies.erase(existing);
                }

                Initialize();
                auto& physics = *m_sdk->Physics;
                auto native = Own(mass > 0.0f ? static_cast<PxRigidActor*>(physics.createRigidDynamic(pose)) :
                    physics.createRigidStatic(pose), "Could not create a PhysX body.");
                const auto shape = Own(physics.createShape(PxBoxGeometry(*extent), *m_material, true),
                    "Could not create a PhysX box shape.");
                if (!native->attachShape(*shape))
                {
                    throw std::runtime_error("Could not attach the PhysX box shape.");
                }
                if (mass > 0.0f &&
                    !PxRigidBodyExt::setMassAndUpdateInertia(static_cast<PxRigidDynamic&>(*native), mass))
                {
                    throw std::runtime_error("Could not compute the PhysX box inertia.");
                }

                m_scene->addActor(*native);
                m_bodies.emplace(&actor, Body
                {
                    .Owner = actor.AsRef(),
                    .Native = std::move(native),
                    .HalfExtents = *extent,
                    .Mass = mass,
                    .LastPose = pose,
                });
            }

            std::shared_ptr<Sdk> m_sdk;
            PxOwner<PxScene> m_scene;
            PxOwner<PxMaterial> m_material;
            std::unordered_map<Actor*, Body> m_bodies;
            float m_backlog = 0.0f;
        };

        const bool kRegistered = []
        {
            RegisterSceneSimulation([]() -> std::unique_ptr<SceneSimulation>
            {
                return std::make_unique<PhysXScene>();
            });
            return true;
        }();
    }
}
