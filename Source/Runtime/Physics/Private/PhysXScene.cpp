#include "BoxColliderComponent.h"
#include "PhysXCapsuleMovement.h"
#include "PhysicsQueries.h"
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
#include <vector>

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

        Vector3f FromPhysX(const PxVec3& value) noexcept
        {
            return Vector3f(value.x, value.y, value.z);
        }

        PxQuat ToPhysX(const Quaternionf& value) noexcept
        {
            return PxQuat(value.Vector_[0], value.Vector_[1], value.Vector_[2], value.W);
        }

        bool IsPositive(const PxVec3& value) noexcept
        {
            return value.isFinite() && value.x > 0.0f && value.y > 0.0f && value.z > 0.0f;
        }

        std::optional<PxVec3> GetOrthogonalScale(const Actor& actor, const Quaternionf& rotation)
        {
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
                    // PhysX box and mesh transforms cannot represent world shear.
                    if ((edge - direction * projected).Length() > 0.0001f * std::abs(projected))
                    {
                        return std::nullopt;
                    }
                    scale[axis] = projected;
                }
            }

            return ToPhysX(scale);
        }

        PxFilterFlags Filter(PxFilterObjectAttributes, PxFilterData, PxFilterObjectAttributes, PxFilterData,
            PxPairFlags& flags, const void*, PxU32)
        {
            flags = PxPairFlag::eCONTACT_DEFAULT;
            return PxFilterFlag::eDEFAULT;
        }

        PxQueryFilterData MakeQueryFilterData(uint32_t layers) noexcept
        {
            return PxQueryFilterData(PxFilterData(layers, 0, 0, 0),
                PxQueryFlag::eSTATIC | PxQueryFlag::eDYNAMIC | PxQueryFlag::ePREFILTER);
        }

        const WeakPtr<Actor>& GetColliderOwner(const PxRigidActor& actor) noexcept
        {
            return *static_cast<const WeakPtr<Actor>*>(actor.userData);
        }

        class QueryFilter final : public PxQueryFilterCallback
        {
        public:
            explicit QueryFilter(const Actor* ignoredActor, const PxVec3* groundOrigin = nullptr) noexcept
                : m_ignoredActor(ignoredActor)
                , m_groundOrigin(groundOrigin)
            {
            }

            virtual PxQueryHitType::Enum preFilter(const PxFilterData&, const PxShape* shape,
                const PxRigidActor* actor, PxHitFlags&) override
            {
                const auto owner = GetColliderOwner(*actor).Lock();
                if (!owner || owner.Get() == m_ignoredActor || !owner->IsActiveInHierarchy())
                {
                    return PxQueryHitType::eNONE;
                }

                // A ray starting inside a box reports an initial hit even when its
                // top is above the origin. Ignore that shape to see the floor below.
                if (m_groundOrigin && shape->getGeometry().getType() == PxGeometryType::eBOX)
                {
                    const auto box = static_cast<const PxBoxGeometry&>(shape->getGeometry());
                    const auto pose = actor->getGlobalPose() * shape->getLocalPose();
                    const auto local = pose.transformInv(*m_groundOrigin).abs();
                    if (local.x < box.halfExtents.x && local.y < box.halfExtents.y &&
                        local.z < box.halfExtents.z)
                    {
                        return PxQueryHitType::eNONE;
                    }
                }
                return PxQueryHitType::eBLOCK;
            }

            virtual PxQueryHitType::Enum postFilter(const PxFilterData&, const PxQueryHit&, const PxShape*,
                const PxRigidActor*) override
            {
                return PxQueryHitType::eBLOCK;
            }

        private:
            const Actor* m_ignoredActor;
            const PxVec3* m_groundOrigin;
        };

        struct Body
        {
            WeakPtr<Actor> Owner;
            PxOwner<PxRigidActor> Native;
            PxVec3 HalfExtents;
            float Mass;
            PxTransform LastPose;
            uint32_t CollisionLayers;
            bool IsPresent = true;
        };

        struct Terrain
        {
            WeakPtr<Actor> Owner;
            PxOwner<PxRigidStatic> Native;
            std::vector<PxOwner<PxShape>> Chunks;
            PxVec3 Scale;
            uint32_t ChunksX;
            uint32_t ChunksZ;
            uint32_t CollisionLayers;
        };

        class PhysXScene final : public SceneSimulation
        {
        public:
            void Refresh(Scene& scene)
            {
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

                std::erase_if(m_terrains, [&](auto& entry)
                {
                    auto& terrain = *entry.second;
                    const auto owner = terrain.Owner.Lock();
                    if (!owner)
                    {
                        return true;
                    }
                    Synchronize(*owner, terrain);
                    return false;
                });
                m_hasSynchronized = true;
            }

            std::optional<GroundHit> FindGround(Scene& scene, const GroundQuery& query)
            {
                const auto origin = ToPhysX(query.Origin);
                if (!origin.isFinite() || !std::isfinite(query.MaxDistance) ||
                    query.MaxDistance <= 0.0f || query.CollisionLayers == 0)
                {
                    return std::nullopt;
                }

                const auto native = GetQueryScene(scene);
                if (!native)
                {
                    return std::nullopt;
                }

                QueryFilter filter(query.IgnoredActor, &origin);
                PxRaycastBuffer hits;
                if (!native->raycast(origin, PxVec3(0.0f, -1.0f, 0.0f), query.MaxDistance, hits, PxHitFlag::eDEFAULT,
                    MakeQueryFilterData(query.CollisionLayers), &filter))
                {
                    return std::nullopt;
                }

                const auto& hit = hits.block;
                return GroundHit
                {
                    .Position = FromPhysX(hit.position),
                    .Normal = FromPhysX(hit.normal),
                    .Distance = hit.distance,
                    .Owner = GetColliderOwner(*hit.actor),
                };
            }

            GroundedCharacterMoveResult SweepCapsule(Scene& scene, const CapsuleMove& move,
                float maxRecoveryDistance, bool reportSupport)
            {
                auto* native = move.CollisionLayers == 0 ? nullptr : GetQueryScene(scene);
                QueryFilter filter(move.IgnoredActor);
                return physics::SweepCapsule(native, move, MakeQueryFilterData(move.CollisionLayers), filter,
                    maxRecoveryDistance, reportSupport);
            }

            bool SetHeightField(Actor& actor, const HeightField& field, uint32_t layers)
            {
                const auto* plan = field.GetPlan();
                const auto rotation = actor.GetWorldRotation();
                const auto scale = GetOrthogonalScale(actor, rotation);
                const PxTransform pose(ToPhysX(actor.GetWorldPosition()), ToPhysX(rotation));
                if (!plan || !scale || !PxMeshScale(*scale).isValidForTriangleMesh() || !pose.isValid())
                {
                    return false;
                }

                Initialize();
                const auto chunkCount = plan->ChunksX * plan->ChunksZ;
                auto terrain = std::make_unique<Terrain>(Terrain
                {
                    .Owner = actor.AsRef(),
                    .Native = Own(m_sdk->Physics->createRigidStatic(pose), "Could not create a PhysX terrain actor."),
                    .Chunks = {},
                    .Scale = *scale,
                    .ChunksX = plan->ChunksX,
                    .ChunksZ = plan->ChunksZ,
                    .CollisionLayers = layers,
                });
                terrain->Chunks.reserve(chunkCount);
                for (HeightFieldChunkId chunk = 0; chunk < chunkCount; ++chunk)
                {
                    auto shape = CookTerrainChunk(field, chunk, *scale, layers);
                    if (!shape || !terrain->Native->attachShape(*shape))
                    {
                        return false;
                    }
                    terrain->Chunks.push_back(std::move(shape));
                }

                terrain->Native->userData = &terrain->Owner;
                if (actor.IsActiveInHierarchy())
                {
                    m_scene->addActor(*terrain->Native);
                    if (terrain->Native->getScene() != m_scene.get())
                    {
                        return false;
                    }
                }
                m_terrains.insert_or_assign(&actor, std::move(terrain));
                return true;
            }

            bool UpdateHeightField(Actor& actor, const HeightField& field, std::span<const HeightFieldChunkId> changed)
            {
                const auto existing = m_terrains.find(&actor);
                const auto* plan = field.GetPlan();
                if (existing == m_terrains.end() || existing->second->Owner.IsExpired() || !plan)
                {
                    return false;
                }
                auto& terrain = *existing->second;
                if (plan->ChunksX != terrain.ChunksX || plan->ChunksZ != terrain.ChunksZ)
                {
                    return false;
                }

                std::vector<HeightFieldChunkId> chunks(changed.begin(), changed.end());
                std::ranges::sort(chunks);
                chunks.erase(std::unique(chunks.begin(), chunks.end()), chunks.end());
                if (!chunks.empty() && chunks.back() >= terrain.Chunks.size())
                {
                    return false;
                }

                std::vector<PxOwner<PxShape>> shapes;
                shapes.reserve(chunks.size());
                for (const auto chunk : chunks)
                {
                    auto shape = CookTerrainChunk(field, chunk, terrain.Scale, terrain.CollisionLayers);
                    if (!shape)
                    {
                        return false;
                    }
                    shapes.push_back(std::move(shape));
                }

                // Stage all shapes on the native actor before discarding any of
                // the installed chunks. No queries or simulation interleave here.
                for (std::size_t index = 0; index < shapes.size(); ++index)
                {
                    if (!terrain.Native->attachShape(*shapes[index]))
                    {
                        for (std::size_t attached = 0; attached < index; ++attached)
                        {
                            terrain.Native->detachShape(*shapes[attached]);
                        }
                        return false;
                    }
                }
                for (std::size_t index = 0; index < shapes.size(); ++index)
                {
                    auto& previous = terrain.Chunks[chunks[index]];
                    terrain.Native->detachShape(*previous);
                    previous = std::move(shapes[index]);
                }
                return true;
            }

            void ClearHeightField(Actor& actor) noexcept
            {
                m_terrains.erase(&actor);
            }

            virtual void Advance(Scene& scene, float deltaTime) override
            {
                m_backlog = std::min(m_backlog + deltaTime, kMaxBacklog);
                if (m_backlog < kStepSeconds)
                {
                    return;
                }

                Refresh(scene);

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
            PxScene* GetQueryScene(Scene& scene)
            {
                if (!m_hasSynchronized)
                {
                    Refresh(scene);
                }
                return m_scene.get();
            }

            PxOwner<PxShape> CookTerrainChunk(const HeightField& field, HeightFieldChunkId chunk,
                const PxVec3& scale, uint32_t layers) const
            {
                const auto triangles = field.GetChunkTriangles(chunk);
                if (triangles.empty())
                {
                    return nullptr;
                }

                const auto source = field.GetVertices();
                std::unordered_map<HeightFieldVertexId, PxU32> remap;
                std::vector<PxVec3> vertices;
                std::vector<std::array<PxU32, 3>> indices;
                indices.reserve(triangles.size());
                for (const auto& triangle : triangles)
                {
                    std::array<PxU32, 3> corners;
                    for (std::size_t corner = 0; corner < corners.size(); ++corner)
                    {
                        const auto id = triangle[corner];
                        const auto [entry, added] = remap.try_emplace(id, static_cast<PxU32>(vertices.size()));
                        if (added)
                        {
                            vertices.push_back(ToPhysX(source[id].Position));
                        }
                        corners[corner] = entry->second;
                    }
                    indices.push_back(corners);
                }

                PxTriangleMeshDesc desc;
                desc.points.count = static_cast<PxU32>(vertices.size());
                desc.points.stride = sizeof(vertices.front());
                desc.points.data = vertices.data();
                desc.triangles.count = static_cast<PxU32>(indices.size());
                desc.triangles.stride = sizeof(indices.front());
                desc.triangles.data = indices.data();
                auto& physics = *m_sdk->Physics;
                const PxCookingParams params(physics.getTolerancesScale());
                const PxOwner<PxTriangleMesh> mesh(PxCreateTriangleMesh(params, desc, physics.getPhysicsInsertionCallback()));
                if (!mesh)
                {
                    return nullptr;
                }

                const PxTriangleMeshGeometry geometry(mesh.get(), PxMeshScale(scale));
                auto shape = Own(physics.createShape(geometry, *m_material, true), "Could not create a PhysX terrain shape.");
                shape->setQueryFilterData(PxFilterData(layers, 0, 0, 0));
                return shape;
            }

            void Synchronize(Actor& actor, Terrain& terrain)
            {
                const auto rotation = actor.GetWorldRotation();
                const auto scale = GetOrthogonalScale(actor, rotation);
                const PxTransform pose(ToPhysX(actor.GetWorldPosition()), ToPhysX(rotation));
                if (!actor.IsActiveInHierarchy() || !scale || !PxMeshScale(*scale).isValidForTriangleMesh() || !pose.isValid())
                {
                    if (terrain.Native->getScene())
                    {
                        m_scene->removeActor(*terrain.Native);
                    }
                    return;
                }

                const auto previousPose = terrain.Native->getGlobalPose();
                if (!(previousPose.p == pose.p) || !(previousPose.q == pose.q))
                {
                    terrain.Native->setGlobalPose(pose);
                }
                if (!(terrain.Scale == *scale))
                {
                    for (const auto& shape : terrain.Chunks)
                    {
                        auto geometry = static_cast<const PxTriangleMeshGeometry&>(shape->getGeometry());
                        geometry.scale = PxMeshScale(*scale);
                        shape->setGeometry(geometry);
                    }
                    terrain.Scale = *scale;
                }
                if (!terrain.Native->getScene())
                {
                    m_scene->addActor(*terrain.Native);
                }
            }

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
                const auto scale = GetOrthogonalScale(actor, rotation);
                const PxTransform pose(ToPhysX(actor.GetWorldPosition()), ToPhysX(rotation));
                if (!scale || !pose.isValid())
                {
                    return;
                }
                const auto extent = ToPhysX(collider->GetSize()).multiply(scale->abs()) * 0.5f;
                if (!IsPositive(extent))
                {
                    return;
                }
                const auto layers = collider->GetCollisionLayers();

                const auto existing = m_bodies.find(&actor);
                if (existing != m_bodies.end())
                {
                    auto& body = existing->second;
                    if (!body.Owner.IsExpired() && body.HalfExtents == extent && body.Mass == mass)
                    {
                        if (!(body.LastPose.p == pose.p) || !(body.LastPose.q == pose.q))
                        {
                            body.Native->setGlobalPose(pose);
                            body.LastPose = pose;
                        }
                        if (body.CollisionLayers != layers)
                        {
                            PxShape* shape = nullptr;
                            body.Native->getShapes(&shape, 1);
                            shape->setQueryFilterData(PxFilterData(layers, 0, 0, 0));
                            body.CollisionLayers = layers;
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
                const auto shape = Own(physics.createShape(PxBoxGeometry(extent), *m_material, true),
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

                shape->setQueryFilterData(PxFilterData(layers, 0, 0, 0));
                auto [entry, added] = m_bodies.emplace(&actor, Body
                {
                    .Owner = actor.AsRef(),
                    .Native = std::move(native),
                    .HalfExtents = extent,
                    .Mass = mass,
                    .LastPose = pose,
                    .CollisionLayers = layers,
                });
                auto& body = entry->second;
                body.Native->userData = &body.Owner;
                m_scene->addActor(*body.Native);
            }

            std::shared_ptr<Sdk> m_sdk;
            PxOwner<PxScene> m_scene;
            PxOwner<PxMaterial> m_material;
            std::unordered_map<Actor*, Body> m_bodies;
            std::unordered_map<Actor*, std::unique_ptr<Terrain>> m_terrains;
            float m_backlog = 0.0f;
            bool m_hasSynchronized = false;
        };

        PhysXScene* GetPhysics(Scene* scene) noexcept
        {
            return scene ? dynamic_cast<PhysXScene*>(scene->GetSimulation()) : nullptr;
        }

        const bool kRegistered = []
        {
            RegisterSceneSimulation([]() -> std::unique_ptr<SceneSimulation>
            {
                return std::make_unique<PhysXScene>();
            });
            return true;
        }();
    }

    std::optional<GroundHit> FindGround(Scene& scene, const GroundQuery& query)
    {
        if (auto* physics = GetPhysics(&scene))
        {
            return physics->FindGround(scene, query);
        }
        return std::nullopt;
    }

    CapsuleMoveResult MoveCapsule(Scene& scene, const CapsuleMove& move)
    {
        if (auto* physics = GetPhysics(&scene))
        {
            const auto result = physics->SweepCapsule(scene, move, 0.0f, false);
            return CapsuleMoveResult
            {
                .Feet = result.Feet,
                .WasBlocked = result.WasBlocked,
                .StartedOverlapping = result.StartedOverlapping,
            };
        }
        return CapsuleMoveResult
        {
            .Feet = move.Feet,
            .WasBlocked = true,
        };
    }

    GroundedCharacterMoveResult MoveGroundedCharacter(Scene& scene, const CapsuleMove& move,
        float maxRecoveryDistance)
    {
        if (auto* physics = GetPhysics(&scene))
        {
            return physics->SweepCapsule(scene, move, maxRecoveryDistance, true);
        }
        return GroundedCharacterMoveResult
        {
            .Feet = move.Feet,
            .WasBlocked = true,
        };
    }

    void RefreshPhysicsColliders(Scene& scene)
    {
        if (auto* physics = GetPhysics(&scene))
        {
            physics->Refresh(scene);
        }
    }

    bool SetHeightFieldCollision(Actor& actor, const HeightField& field, uint32_t collisionLayers)
    {
        if (auto* physics = GetPhysics(actor.GetScene()))
        {
            return physics->SetHeightField(actor, field, collisionLayers);
        }
        return false;
    }

    bool UpdateHeightFieldCollision(Actor& actor, const HeightField& field,
        std::span<const HeightFieldChunkId> changedChunks)
    {
        if (auto* physics = GetPhysics(actor.GetScene()))
        {
            return physics->UpdateHeightField(actor, field, changedChunks);
        }
        return false;
    }

    void ClearHeightFieldCollision(Actor& actor) noexcept
    {
        if (auto* physics = GetPhysics(actor.GetScene()))
        {
            physics->ClearHeightField(actor);
        }
    }
}
