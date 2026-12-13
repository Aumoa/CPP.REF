#include "PhysXCapsuleMovement.h"
#pragma push_macro("check")
#undef check
#include <PxPhysicsAPI.h>
#pragma pop_macro("check")
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace libe::physics
{
    namespace
    {
        using namespace physx;

        class CapsuleCast
        {
        public:
            CapsuleCast(PxScene& scene, const CapsuleMove& move, const PxQueryFilterData& filterData,
                PxQueryFilterCallback& filter)
                : m_scene(scene)
                , m_filter(filter)
                , m_filterData(filterData)
                , m_skin(std::min(move.Radius * 0.1f, 0.001f))
                , m_centerHeight(move.Height * 0.5f)
                , m_minFloorNormalY(std::cos(move.MaxSlopeRadians))
                , m_capsule(move.Radius - m_skin, m_centerHeight - move.Radius)
            {
            }

            bool Overlaps(const PxVec3& feet)
            {
                auto filterData = m_filterData;
                filterData.flags |= PxQueryFlag::eANY_HIT | PxQueryFlag::eNO_BLOCK;
                PxOverlapBuffer hits;
                return m_scene.overlap(m_capsule, Pose(feet), hits, filterData, &m_filter);
            }

            std::optional<PxSweepHit> Sweep(const PxVec3& feet, const PxVec3& direction, float distance)
            {
                PxSweepBuffer hits;
                if (m_scene.sweep(m_capsule, Pose(feet), direction, distance, hits,
                    PxHitFlag::eDEFAULT | PxHitFlag::ePRECISE_SWEEP, m_filterData, &m_filter))
                {
                    return hits.block;
                }
                return std::nullopt;
            }

            bool CanWalkOn(const PxSweepHit& hit) const
            {
                if (hit.hadInitialOverlap() || hit.normal.y <= 0.0f)
                {
                    return false;
                }
                if (hit.normal.y >= m_minFloorNormalY)
                {
                    return true;
                }

                // The capsule's contact normal at a ledge points away from the
                // edge. Check the geometric face to distinguish it from a slope.
                const auto pose = hit.actor->getGlobalPose() * hit.shape->getLocalPose();
                const auto& geometry = hit.shape->getGeometry();
                if (geometry.getType() == PxGeometryType::eTRIANGLEMESH && hit.flags.isSet(PxHitFlag::eFACE_INDEX) && hit.faceIndex != PX_INVALID_U32)
                {
                    const auto& mesh = static_cast<const PxTriangleMeshGeometry&>(geometry);
                    PxTriangle triangle;
                    PxMeshQuery::getTriangle(mesh, pose, hit.faceIndex, triangle);
                    PxVec3 normal;
                    triangle.normal(normal);
                    return normal.y >= m_minFloorNormalY;
                }

                if (geometry.getType() == PxGeometryType::eBOX)
                {
                    const auto& box = static_cast<const PxBoxGeometry&>(geometry);
                    const auto local = pose.transformInv(hit.position);
                    for (int axis = 0; axis < 3; ++axis)
                    {
                        if (std::abs(std::abs(local[axis]) - box.halfExtents[axis]) <= kContactTolerance)
                        {
                            PxVec3 normal(0.0f);
                            normal[axis] = local[axis] >= 0.0f ? 1.0f : -1.0f;
                            if (pose.q.rotate(normal).y >= m_minFloorNormalY)
                            {
                                return true;
                            }
                        }
                    }
                }
                return false;
            }

            std::optional<PxSweepHit> Support(const PxVec3& feet, float distance)
            {
                auto hit = Sweep(feet, PxVec3(0.0f, -1.0f, 0.0f), distance + m_skin);
                if (hit && CanWalkOn(*hit))
                {
                    return hit;
                }
                return std::nullopt;
            }

            std::optional<PxVec3> TryStep(const PxVec3& feet, const PxVec3& horizontal, float maxHeight)
            {
                const float distance = horizontal.magnitude();
                if (distance <= kContactTolerance || !Support(feet, m_skin * 2.0f + kContactTolerance))
                {
                    return std::nullopt;
                }

                const PxVec3 up(0.0f, 1.0f, 0.0f);
                const auto overhead = Sweep(feet, up, maxHeight);
                const float lift = overhead ? StopBefore(overhead->distance) : maxHeight;
                if (lift <= kContactTolerance)
                {
                    return std::nullopt;
                }

                auto candidate = feet + up * lift;
                const auto direction = horizontal / distance;
                const auto front = Sweep(candidate, direction, distance);
                const float advance = front ? StopBefore(front->distance) : distance;
                if (advance <= kContactTolerance)
                {
                    return std::nullopt;
                }

                candidate += direction * advance;
                const auto rest = Support(candidate, lift);
                if (!rest || rest->position.y > feet.y + maxHeight + kContactTolerance)
                {
                    return std::nullopt;
                }
                candidate.y -= std::max(0.0f, rest->distance - m_skin);
                if (candidate.y <= feet.y + kContactTolerance || Overlaps(candidate))
                {
                    return std::nullopt;
                }
                return candidate;
            }

            void SnapToGround(PxVec3& feet, float distance)
            {
                if (const auto floor = Support(feet, distance))
                {
                    feet.y -= std::max(0.0f, floor->distance - m_skin);
                }
            }

            bool IsWalkableSlope(const PxSweepHit& hit) const
            {
                if (hit.hadInitialOverlap() || hit.normal.y < m_minFloorNormalY)
                {
                    return false;
                }

                // A rounded capsule can climb a ledge with a steep riser by
                // projecting onto the rim normal. Only walk up actual faces.
                const auto pose = hit.actor->getGlobalPose() * hit.shape->getLocalPose();
                const auto& geometry = hit.shape->getGeometry();
                constexpr float kFaceAlignment = 0.9999f;
                if (geometry.getType() == PxGeometryType::eTRIANGLEMESH &&
                    hit.flags.isSet(PxHitFlag::eFACE_INDEX) && hit.faceIndex != PX_INVALID_U32)
                {
                    const auto& mesh = static_cast<const PxTriangleMeshGeometry&>(geometry);
                    PxTriangle triangle;
                    PxMeshQuery::getTriangle(mesh, pose, hit.faceIndex, triangle);
                    PxVec3 normal;
                    triangle.normal(normal);
                    return normal.y >= m_minFloorNormalY && normal.dot(hit.normal) >= kFaceAlignment;
                }
                if (geometry.getType() == PxGeometryType::eBOX)
                {
                    return pose.q.rotateInv(hit.normal).abs().maxElement() >= kFaceAlignment;
                }
                return true;
            }

            static float StopBefore(float distance) noexcept
            {
                return std::max(0.0f, distance - kContactTolerance);
            }

            static constexpr float kContactTolerance = 0.0001f;

        private:
            PxTransform Pose(const PxVec3& feet) const noexcept
            {
                // A native capsule's segment is X-aligned. Rotate that axis to +Y.
                constexpr float kQuarterTurnComponent = 0.7071067812f;
                return PxTransform(feet + PxVec3(0.0f, m_centerHeight, 0.0f),
                    PxQuat(0.0f, 0.0f, kQuarterTurnComponent, kQuarterTurnComponent));
            }

            PxScene& m_scene;
            PxQueryFilterCallback& m_filter;
            const PxQueryFilterData& m_filterData;
            float m_skin;
            float m_centerHeight;
            float m_minFloorNormalY;
            PxCapsuleGeometry m_capsule;
        };
    }

    using namespace physx;

    CapsuleMoveResult SweepCapsule(PxScene* scene, const CapsuleMove& move, const PxQueryFilterData& filterData,
        PxQueryFilterCallback& filter)
    {
        const auto origin = PxVec3(move.Feet[0], move.Feet[1], move.Feet[2]);
        auto remaining = PxVec3(move.Displacement[0], move.Displacement[1], move.Displacement[2]);
        const float length = remaining.magnitude();
        if (!origin.isFinite() || !std::isfinite(length) || length > PX_MAX_SWEEP_DISTANCE ||
            !std::isfinite(move.Radius) || move.Radius <= 0.0f ||
            !std::isfinite(move.Height) || move.Height < 2.0f * move.Radius ||
            !std::isfinite(move.MaxStepHeight) || move.MaxStepHeight < 0.0f ||
            move.MaxStepHeight > PX_MAX_SWEEP_DISTANCE ||
            !std::isfinite(move.GroundSnapDistance) || move.GroundSnapDistance < 0.0f ||
            move.GroundSnapDistance > PX_MAX_SWEEP_DISTANCE ||
            !std::isfinite(move.MaxSlopeRadians) || move.MaxSlopeRadians < 0.0f ||
            move.MaxSlopeRadians >= std::numbers::pi_v<float> * 0.5f)
        {
            throw std::invalid_argument("Invalid capsule move or displacement.");
        }

        if (!scene)
        {
            return CapsuleMoveResult
            {
                .Feet = move.Feet + move.Displacement,
            };
        }

        CapsuleCast cast(*scene, move, filterData, filter);
        if (cast.Overlaps(origin))
        {
            return CapsuleMoveResult
            {
                .Feet = move.Feet,
                .WasBlocked = true,
                .StartedOverlapping = true,
            };
        }

        auto feet = origin;
        bool blocked = false;
        constexpr int kMaxSlides = 6;
        for (int slide = 0; slide < kMaxSlides; ++slide)
        {
            const float distance = remaining.magnitude();
            if (distance <= CapsuleCast::kContactTolerance)
            {
                break;
            }

            const auto direction = remaining / distance;
            const auto hit = cast.Sweep(feet, direction, distance);
            if (!hit)
            {
                feet += remaining;
                break;
            }

            const float advance = CapsuleCast::StopBefore(hit->distance);
            feet += direction * advance;
            remaining -= direction * advance;

            auto normal = hit->normal;
            const bool walkable = cast.IsWalkableSlope(*hit);
            if (move.MaxStepHeight > 0.0f && !walkable && normal.y >= 0.0f &&
                std::abs(remaining.y) <= CapsuleCast::kContactTolerance)
            {
                if (const auto step = cast.TryStep(feet, PxVec3(remaining.x, 0.0f, remaining.z), move.MaxStepHeight))
                {
                    feet = *step;
                    break;
                }
            }

            blocked = true;
            if (!walkable && normal.y > 0.0f)
            {
                // A steep upward-facing surface behaves like a wall for lateral motion.
                normal.y = 0.0f;
                normal.normalizeSafe();
            }
            const float inward = normal.dot(remaining);
            if (inward >= -CapsuleCast::kContactTolerance)
            {
                break;
            }
            remaining -= normal * inward;
        }

        if (move.GroundSnapDistance > 0.0f && move.Displacement[1] <= 0.0f)
        {
            cast.SnapToGround(feet, move.GroundSnapDistance);
        }
        return CapsuleMoveResult
        {
            .Feet = Vector3f(feet.x, feet.y, feet.z),
            .WasBlocked = blocked,
        };
    }
}
