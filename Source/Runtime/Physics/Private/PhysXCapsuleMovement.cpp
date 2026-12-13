#include "PhysXCapsuleMovement.h"
#pragma push_macro("check")
#undef check
#include <PxPhysicsAPI.h>
#pragma pop_macro("check")
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace libe::physics
{
    namespace
    {
        using namespace physx;

        struct FloorContact
        {
            float Distance;
            float SurfaceHeight;
            PxVec3 Normal;
        };

        class RecoveryFilter final : public PxQueryFilterCallback
        {
        public:
            RecoveryFilter(PxQueryFilterCallback& filter, std::span<const PxOverlapHit> overlaps)
                : m_filter(filter)
                , m_overlaps(overlaps)
            {
            }

            virtual PxQueryHitType::Enum preFilter(const PxFilterData& data, const PxShape* shape,
                const PxRigidActor* actor, PxHitFlags& flags) override
            {
                for (const auto& hit : m_overlaps)
                {
                    if (hit.shape == shape && hit.actor == actor)
                    {
                        return PxQueryHitType::eNONE;
                    }
                }
                return m_filter.preFilter(data, shape, actor, flags);
            }

            virtual PxQueryHitType::Enum postFilter(const PxFilterData& data, const PxQueryHit& hit,
                const PxShape* shape, const PxRigidActor* actor) override
            {
                return m_filter.postFilter(data, hit, shape, actor);
            }

        private:
            PxQueryFilterCallback& m_filter;
            std::span<const PxOverlapHit> m_overlaps;
        };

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
                return Sweep(feet, direction, distance, m_filter);
            }

            PxVec3 ValidatedAdvance(const PxVec3& feet, const PxVec3& direction, float distance)
            {
                const auto end = feet + direction * distance;
                if (distance <= 0.0f || !Overlaps(end))
                {
                    return end;
                }

                // Narrow-phase sweep and overlap use different tests. Keep the
                // safe side of their disagreement, including at glancing contacts.
                float safe = 0.0f;
                float unsafe = distance;
                for (int i = 0; i < 8 && unsafe - safe > kContactTolerance; ++i)
                {
                    const float middle = (safe + unsafe) * 0.5f;
                    if (Overlaps(feet + direction * middle))
                    {
                        unsafe = middle;
                    }
                    else
                    {
                        safe = middle;
                    }
                }
                return feet + direction * safe;
            }

            std::optional<PxVec3> Recover(PxVec3 feet, float maxDistance)
            {
                constexpr PxU32 kMaxOverlaps = 16;
                constexpr int kMaxCorrections = 4;
                auto overlapFilter = m_filterData;
                overlapFilter.flags |= PxQueryFlag::eNO_BLOCK;
                for (int i = 0; i < kMaxCorrections; ++i)
                {
                    PxOverlapBufferN<kMaxOverlaps + 1> hits;
                    const auto pose = Pose(feet);
                    if (!m_scene.overlap(m_capsule, pose, hits, overlapFilter, &m_filter))
                    {
                        return feet;
                    }
                    if (hits.nbTouches > kMaxOverlaps)
                    {
                        return std::nullopt;
                    }

                    const std::span<const PxOverlapHit> overlaps(hits.touches, hits.nbTouches);
                    float deepest = -1.0f;
                    PxVec3 direction(0.0f);
                    for (const auto& hit : overlaps)
                    {
                        PxVec3 normal;
                        float depth;
                        const auto shapePose = hit.actor->getGlobalPose() * hit.shape->getLocalPose();
                        if (!PxGeometryQuery::computePenetration(normal, depth, m_capsule, pose,
                            hit.shape->getGeometry(), shapePose) || !std::isfinite(depth) || !normal.isNormalized() ||
                            depth < 0.0f)
                        {
                            continue;
                        }
                        if (depth > deepest)
                        {
                            deepest = depth;
                            direction = normal;
                        }
                    }

                    const float distance = deepest + kContactTolerance;
                    if (deepest < 0.0f || distance > maxDistance)
                    {
                        return std::nullopt;
                    }

                    // Permit exiting only the shapes that already overlap at
                    // this iteration. A separate collider still blocks the correction.
                    RecoveryFilter filter(m_filter, overlaps);
                    if (Sweep(feet, direction, distance, filter))
                    {
                        return std::nullopt;
                    }
                    feet += direction * distance;
                    maxDistance -= distance;
                }
                if (!Overlaps(feet))
                {
                    return feet;
                }
                return std::nullopt;
            }

            std::optional<FloorContact> Support(const PxVec3& feet, float distance)
            {
                const auto hit = Sweep(feet, PxVec3(0.0f, -1.0f, 0.0f),
                    std::min(distance + m_skin, PX_MAX_SWEEP_DISTANCE));
                if (hit)
                {
                    if (const auto normal = SupportNormal(*hit))
                    {
                        return FloorContact
                        {
                            .Distance = hit->distance,
                            .SurfaceHeight = hit->position.y,
                            .Normal = *normal,
                        };
                    }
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

                auto candidate = ValidatedAdvance(feet, up, lift);
                const float actualLift = candidate.y - feet.y;
                if (actualLift <= kContactTolerance)
                {
                    return std::nullopt;
                }
                const auto direction = horizontal / distance;
                const auto front = Sweep(candidate, direction, std::min(distance, PX_MAX_SWEEP_DISTANCE));
                const float advance = front ? StopBefore(front->distance) : distance;
                if (advance <= kContactTolerance)
                {
                    return std::nullopt;
                }

                const auto advanced = ValidatedAdvance(candidate, direction, advance);
                if ((advanced - candidate).dot(direction) <= kContactTolerance)
                {
                    return std::nullopt;
                }
                candidate = advanced;
                const auto rest = Support(candidate, actualLift);
                if (!rest || rest->SurfaceHeight > feet.y + maxHeight + kContactTolerance)
                {
                    return std::nullopt;
                }
                candidate = ValidatedAdvance(candidate, -up, std::max(0.0f, rest->Distance - m_skin));
                if (candidate.y <= feet.y + kContactTolerance)
                {
                    return std::nullopt;
                }
                return candidate;
            }

            PxVec3 UpdateGround(PxVec3& feet, float distance)
            {
                if (const auto floor = Support(feet, std::max(distance, kContactTolerance)))
                {
                    const float drop = std::min(distance, std::max(0.0f, floor->Distance - m_skin));
                    const auto end = ValidatedAdvance(feet, PxVec3(0.0f, -1.0f, 0.0f), drop);
                    const float gap = floor->Distance - (feet.y - end.y);
                    feet = end;
                    if (gap <= m_skin + kContactTolerance)
                    {
                        return floor->Normal;
                    }
                }
                return PxVec3(0.0f);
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
            std::optional<PxSweepHit> Sweep(const PxVec3& feet, const PxVec3& direction, float distance,
                PxQueryFilterCallback& filter)
            {
                PxSweepBuffer hits;
                if (m_scene.sweep(m_capsule, Pose(feet), direction, distance, hits,
                    PxHitFlag::eDEFAULT | PxHitFlag::ePRECISE_SWEEP, m_filterData, &filter))
                {
                    return hits.block;
                }
                return std::nullopt;
            }

            std::optional<PxVec3> SupportNormal(const PxSweepHit& hit) const
            {
                if (hit.hadInitialOverlap() || hit.normal.y <= 0.0f)
                {
                    return std::nullopt;
                }
                // Use the supporting face. The rounded contact normal at a
                // horizontal ledge is angled and would introduce a false uphill ramp.
                const auto pose = hit.actor->getGlobalPose() * hit.shape->getLocalPose();
                const auto& geometry = hit.shape->getGeometry();
                if (geometry.getType() == PxGeometryType::eTRIANGLEMESH &&
                    hit.flags.isSet(PxHitFlag::eFACE_INDEX) && hit.faceIndex != PX_INVALID_U32)
                {
                    const auto& mesh = static_cast<const PxTriangleMeshGeometry&>(geometry);
                    PxTriangle triangle;
                    PxMeshQuery::getTriangle(mesh, pose, hit.faceIndex, triangle);
                    PxVec3 normal;
                    triangle.normal(normal);
                    if (normal.y < m_minFloorNormalY)
                    {
                        return std::nullopt;
                    }
                    constexpr float kFlatNormalY = 0.9999f;
                    if (normal.y < kFlatNormalY && hit.normal.y >= m_minFloorNormalY)
                    {
                        // The actual contact tangent follows the capsule around
                        // a sloped crest, even when the sweep selects the far triangle.
                        return hit.normal;
                    }
                    return normal;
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
                            const auto faceNormal = pose.q.rotate(normal);
                            if (faceNormal.y >= m_minFloorNormalY)
                            {
                                return faceNormal;
                            }
                        }
                    }
                    return std::nullopt;
                }
                return hit.normal.y >= m_minFloorNormalY ? std::optional(hit.normal) : std::nullopt;
            }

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

        PxVec3 ConstrainSlide(const PxVec3& desired, std::span<const PxVec3> contacts)
        {
            // The nearest feasible displacement lies inside the contact cone,
            // on one face, on the crease between two faces, or at zero.
            const auto isAllowed = [&](const PxVec3& candidate)
            {
                return std::ranges::all_of(contacts, [&](const PxVec3& normal)
                {
                    return normal.dot(candidate) >= -1.0e-6f;
                });
            };
            if (isAllowed(desired))
            {
                return desired;
            }

            PxVec3 closest(0.0f);
            float closestDistance = desired.magnitudeSquared();
            const auto consider = [&](const PxVec3& candidate)
            {
                const float distance = (desired - candidate).magnitudeSquared();
                if (distance < closestDistance && isAllowed(candidate))
                {
                    closest = candidate;
                    closestDistance = distance;
                }
            };
            for (size_t i = 0; i < contacts.size(); ++i)
            {
                const auto& normal = contacts[i];
                consider(desired - normal * normal.dot(desired));
                for (size_t j = 0; j < i; ++j)
                {
                    auto crease = normal.cross(contacts[j]);
                    constexpr float kMinCreaseLength = 1.0e-4f;
                    if (crease.normalize() > kMinCreaseLength)
                    {
                        consider(crease * crease.dot(desired));
                    }
                }
            }
            return closest;
        }
    }

    using namespace physx;

    GroundedCharacterMoveResult SweepCapsule(PxScene* scene, const CapsuleMove& move,
        const PxQueryFilterData& filterData, PxQueryFilterCallback& filter, float maxRecoveryDistance, bool reportSupport)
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
            !std::isfinite(maxRecoveryDistance) || maxRecoveryDistance < 0.0f ||
            maxRecoveryDistance > PX_MAX_SWEEP_DISTANCE ||
            !std::isfinite(move.MaxSlopeRadians) || move.MaxSlopeRadians < 0.0f ||
            move.MaxSlopeRadians >= std::numbers::pi_v<float> * 0.5f)
        {
            throw std::invalid_argument("Invalid capsule move or displacement.");
        }

        if (!scene)
        {
            return GroundedCharacterMoveResult
            {
                .Feet = move.Feet + move.Displacement,
                .AppliedDisplacement = move.Displacement,
            };
        }

        CapsuleCast cast(*scene, move, filterData, filter);
        auto feet = origin;
        const bool startedOverlapping = cast.Overlaps(origin);
        if (startedOverlapping)
        {
            const auto recovered = maxRecoveryDistance > 0.0f ? cast.Recover(origin, maxRecoveryDistance) : std::nullopt;
            if (!recovered)
            {
                return GroundedCharacterMoveResult
                {
                    .Feet = move.Feet,
                    .WasBlocked = true,
                    .StartedOverlapping = true,
                    .UnresolvedOverlap = true,
                };
            }
            feet = *recovered;
        }

        bool blocked = false;
        if (remaining.y == 0.0f && length > CapsuleCast::kContactTolerance)
        {
            // Establish the uphill direction before the first sweep. A purely
            // horizontal cast can hit the rounded contact at a convex ridge
            // before it hits the walkable face that currently supports the foot.
            if (const auto support = cast.Support(feet, CapsuleCast::kContactTolerance))
            {
                const auto normal = support->Normal;
                remaining.y = std::max(0.0f, -normal.dot(remaining) / normal.y);
            }
        }
        constexpr int kMaxSlides = 6;
        std::array<PxVec3, kMaxSlides> contacts;
        for (int slide = 0; slide < kMaxSlides; ++slide)
        {
            const float distance = remaining.magnitude();
            if (distance <= CapsuleCast::kContactTolerance)
            {
                break;
            }

            const auto direction = remaining / distance;
            const float sweepDistance = std::min(distance, PX_MAX_SWEEP_DISTANCE);
            const auto hit = cast.Sweep(feet, direction, sweepDistance);
            const float advance = hit ? CapsuleCast::StopBefore(hit->distance) : sweepDistance;
            const auto next = cast.ValidatedAdvance(feet, direction, advance);
            const auto travelled = next - feet;
            feet = next;
            if (!hit)
            {
                blocked |= advance < distance ||
                    travelled.dot(direction) < advance - CapsuleCast::kContactTolerance;
                break;
            }

            remaining -= travelled;

            auto normal = hit->normal;
            const bool walkable = cast.IsWalkableSlope(*hit);
            // Precise sweeps can put a vertical riser's normal slightly below
            // horizontal. Test for a step within that numerical tolerance.
            constexpr float kVerticalNormalTolerance = 1.0e-4f;
            if (move.MaxStepHeight > 0.0f && !walkable && normal.y >= -kVerticalNormalTolerance &&
                std::abs(remaining.y) <= CapsuleCast::kContactTolerance)
            {
                if (const auto step = cast.TryStep(feet, PxVec3(remaining.x, 0.0f, remaining.z), move.MaxStepHeight))
                {
                    feet = *step;
                    break;
                }
            }

            blocked = true;
            if (!walkable && normal.y >= -kVerticalNormalTolerance)
            {
                // A steep upward-facing surface behaves like a wall for lateral motion.
                normal.y = 0.0f;
                normal.normalizeSafe();
            }
            const float inward = normal.dot(remaining);
            const auto previous = remaining;
            auto desired = previous;
            if (walkable && inward < 0.0f && move.Displacement[1] == 0.0f)
            {
                // Keep the requested horizontal stride while walking uphill.
                desired.y -= inward / normal.y;
            }
            contacts[slide] = normal;
            remaining = ConstrainSlide(desired, std::span(contacts).first(static_cast<size_t>(slide) + 1));
            if (remaining == previous && travelled.magnitudeSquared() == 0.0f)
            {
                break;
            }
        }

        const float snapDistance = move.Displacement[1] <= 0.0f ? move.GroundSnapDistance : 0.0f;
        const auto groundNormal = reportSupport || snapDistance > 0.0f ?
            cast.UpdateGround(feet, snapDistance) : PxVec3(0.0f);
        const auto applied = feet - origin;
        return GroundedCharacterMoveResult
        {
            .Feet = Vector3f(feet.x, feet.y, feet.z),
            .AppliedDisplacement = Vector3f(applied.x, applied.y, applied.z),
            .GroundNormal = Vector3f(groundNormal.x, groundNormal.y, groundNormal.z),
            .Grounded = groundNormal.y > 0.0f,
            .WasBlocked = blocked,
            .StartedOverlapping = startedOverlapping,
            .RecoveredOverlap = startedOverlapping,
        };
    }
}
