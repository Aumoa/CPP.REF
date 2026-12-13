#include "SkeletalPose.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace libe
{
    namespace
    {
        bool IsFinite(const Vector3f& value) noexcept
        {
            return std::isfinite(value[0]) && std::isfinite(value[1]) && std::isfinite(value[2]);
        }

        bool IsUsableRotation(const Quaternionf& rotation) noexcept
        {
            const auto length = Vector4f(rotation.Vector_[0], rotation.Vector_[1], rotation.Vector_[2], rotation.W).Length();
            return std::isfinite(length) && length > 0.0f;
        }

        bool IsPositiveUniformScale(const Vector3f& scale) noexcept
        {
            const auto minimum = std::min({scale[0], scale[1], scale[2]});
            const auto maximum = std::max({scale[0], scale[1], scale[2]});
            return IsFinite(scale) && minimum > 0.0f && maximum - minimum <= maximum * 0.00001f;
        }

        Vector3f PerpendicularTo(const Vector3f& direction)
        {
            const auto axis = std::abs(direction[0]) < 0.7071f ? Vector3f(1, 0, 0) : Vector3f(0, 1, 0);
            return (axis - direction * Vector3f::Dot(axis, direction)).Normalized();
        }

        std::optional<Vector3f> ProjectDirection(const Vector3f& vector, const Vector3f& axis)
        {
            const auto projected = vector - axis * Vector3f::Dot(vector, axis);
            const float length = projected.Length();
            // A nearly collinear hint has no reliable bend direction.
            if (std::isfinite(length) && length > vector.Length() * 0.0001f)
            {
                return projected / length;
            }
            return std::nullopt;
        }

        Quaternionf RotateBetween(const Vector3f& from, const Vector3f& to)
        {
            const auto a = from.Normalized();
            const auto b = to.Normalized();
            const auto axis = Vector3f::Cross(a, b);
            const float sine = axis.Length();
            const float cosine = Vector3f::Dot(a, b);
            if (sine > 0.000001f)
            {
                return Quaternionf::FromAxisAngle(axis, std::atan2(sine, cosine));
            }
            return cosine >= 0.0f ? Quaternionf::Identity() : Quaternionf(PerpendicularTo(a), 0.0f);
        }

        Quaternionf BlendRotation(const Quaternionf& from, const Quaternionf& to, float weight)
        {
            const float dot = Vector3f::Dot(from.Vector_, to.Vector_) + from.W * to.W;
            const float targetWeight = dot < 0.0f ? -weight : weight;
            return Quaternionf(from.Vector_ * (1.0f - weight) + to.Vector_ * targetWeight,
                from.W * (1.0f - weight) + to.W * targetWeight).Normalized();
        }

        Vector3f PositionOf(const Matrix4x4f& transform) noexcept
        {
            return Vector3f(transform[3][0], transform[3][1], transform[3][2]);
        }
    }

    SkeletalPose::SkeletalPose(const Skeleton& skeleton, std::span<Transformf> localPose,
        std::span<Matrix4x4f> modelPose) noexcept
        : m_skeleton(skeleton)
        , m_localPose(localPose)
        , m_modelPose(modelPose)
    {
    }

    std::span<const SkeletonNode> SkeletalPose::GetNodes() const noexcept
    {
        return m_skeleton.GetNodes();
    }

    Transformf SkeletalPose::GetLocalTransform(uint32_t node) const
    {
        if (node >= m_localPose.size())
        {
            throw std::out_of_range("Pose node is outside the skeleton.");
        }
        return m_localPose[node];
    }

    Matrix4x4f SkeletalPose::GetModelTransform(uint32_t node) const
    {
        if (node >= m_modelPose.size())
        {
            throw std::out_of_range("Pose node is outside the skeleton.");
        }
        return m_modelPose[node];
    }

    void SkeletalPose::SetLocalTransform(uint32_t node, const Transformf& transform)
    {
        if (node >= m_localPose.size())
        {
            throw std::out_of_range("Pose node is outside the skeleton.");
        }
        if (!IsFinite(transform.Position) || !IsFinite(transform.Scale) || !IsUsableRotation(transform.Rotation))
        {
            throw std::invalid_argument("Pose transform must be finite with a usable rotation.");
        }
        m_localPose[node] = transform;
        m_skeleton.BuildModelPose(m_localPose, m_modelPose);
    }

    bool SkeletalPose::SolveTwoBoneIk(const TwoBoneIkChain& chain, const TwoBoneIkTarget& target)
    {
        const auto nodes = GetNodes();
        if (chain.Root >= nodes.size() || chain.Middle >= nodes.size() || chain.End >= nodes.size() ||
            nodes[chain.Middle].Parent != static_cast<int32_t>(chain.Root) ||
            nodes[chain.End].Parent != static_cast<int32_t>(chain.Middle) ||
            !IsFinite(target.Position) || !IsFinite(target.PolePosition) || !std::isfinite(target.Weight) ||
            (target.EndRotation && !IsUsableRotation(*target.EndRotation)))
        {
            return false;
        }

        auto& root = m_localPose[chain.Root];
        auto& middle = m_localPose[chain.Middle];
        auto& end = m_localPose[chain.End];
        if (!IsPositiveUniformScale(root.Scale) || !IsPositiveUniformScale(middle.Scale) ||
            !IsFinite(end.Scale) || std::min({end.Scale[0], end.Scale[1], end.Scale[2]}) <= 0.0f)
        {
            return false;
        }

        Quaternionf parentRotation;
        for (auto index = nodes[chain.Root].Parent; index >= 0; index = nodes[index].Parent)
        {
            const auto& parent = m_localPose[index];
            if (!IsPositiveUniformScale(parent.Scale))
            {
                return false;
            }
            parentRotation = parent.Rotation.Normalized() * parentRotation;
        }
        parentRotation = parentRotation.Normalized();

        const auto rootPosition = PositionOf(m_modelPose[chain.Root]);
        const auto firstSegment = PositionOf(m_modelPose[chain.Middle]) - rootPosition;
        const auto endOffset = PositionOf(m_modelPose[chain.End]) - rootPosition;
        const auto secondSegment = endOffset - firstSegment;
        const float firstLength = firstSegment.Length();
        const float secondLength = secondSegment.Length();
        const float maximumReach = firstLength + secondLength;
        const auto targetOffset = target.Position - rootPosition;
        const float targetDistance = targetOffset.Length();
        if (!std::isfinite(maximumReach) || firstLength <= 0.0f || secondLength <= 0.0f || !std::isfinite(targetDistance))
        {
            return false;
        }

        const float weight = std::clamp(target.Weight, 0.0f, 1.0f);
        if (weight == 0.0f)
        {
            return true;
        }

        const float endDistance = endOffset.Length();
        const auto axis = targetDistance > 0.0f ? targetOffset / targetDistance :
            (endDistance > maximumReach * 0.000001f ? endOffset / endDistance : firstSegment / firstLength);
        auto bend = ProjectDirection(target.PolePosition - rootPosition, axis);
        if (!bend)
        {
            bend = ProjectDirection(firstSegment, axis);
        }
        const auto bendDirection = bend ? *bend : PerpendicularTo(axis);

        // Solve the model-space triangle, with double precision near full extension or folding.
        const double a = firstLength;
        const double b = secondLength;
        const double reach = std::clamp(static_cast<double>(targetDistance), std::abs(a - b), a + b);
        const double along = reach > 0.0 ? std::clamp(0.5 * (reach + (a - b) * (a + b) / reach), -a, a) : 0.0;
        const double height = std::sqrt((a - along) * (a + along));
        const auto solvedFirst = axis * static_cast<float>(along) + bendDirection * static_cast<float>(height);
        const auto solvedSecond = axis * static_cast<float>(reach - along) - bendDirection * static_cast<float>(height);
        if (solvedFirst.Length() == 0.0f || solvedSecond.Length() == 0.0f)
        {
            return false;
        }

        const auto rootLocal = root.Rotation.Normalized();
        const auto middleLocal = middle.Rotation.Normalized();
        const auto rootModel = parentRotation * rootLocal;
        const auto middleModel = rootModel * middleLocal;
        const auto endModel = (middleModel * end.Rotation.Normalized()).Normalized();
        const auto rootSwing = RotateBetween(firstSegment, solvedFirst);
        const auto middleSwing = RotateBetween(rootSwing.RotateVector(secondSegment), solvedSecond);
        const auto solvedRoot = (rootSwing * rootModel).Normalized();
        const auto solvedMiddle = (middleSwing * rootSwing * middleModel).Normalized();

        root.Rotation = BlendRotation(rootLocal, parentRotation.Conjugate() * solvedRoot, weight);
        middle.Rotation = BlendRotation(middleLocal, solvedRoot.Conjugate() * solvedMiddle, weight);
        const auto desiredEnd = target.EndRotation ? BlendRotation(endModel, target.EndRotation->Normalized(), weight) : endModel;
        const auto correctedParent = (parentRotation * root.Rotation * middle.Rotation).Normalized();
        end.Rotation = correctedParent.Conjugate() * desiredEnd;
        m_skeleton.BuildModelPose(m_localPose, m_modelPose);
        return true;
    }
}
