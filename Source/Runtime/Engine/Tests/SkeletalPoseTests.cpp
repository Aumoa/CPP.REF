#include "Scene.h"
#include "SkeletalMeshComponent.h"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace
{
    using namespace libe;

    constexpr TwoBoneIkChain kRightLeg{1, 2, 3};
    constexpr TwoBoneIkChain kLeftLeg{5, 6, 7};

    void Require(bool condition, const char* message)
    {
        if (!condition)
        {
            throw std::runtime_error(message);
        }
    }

    SkeletonNode Node(int32_t parent, const char8_t* name, const Vector3f& position)
    {
        return SkeletonNode
        {
            .Parent = parent,
            .Name = name,
            .LocalPose = {.Position = position},
        };
    }

    Vector3f Position(const SkeletalPose& pose, uint32_t node)
    {
        return pose.GetModelTransform(node).TransformPoint({});
    }

    void RequireBoneLengths(std::span<const Vector3f> positions)
    {
        const float first = (positions[kRightLeg.Middle] - positions[kRightLeg.Root]).Length();
        const float second = (positions[kRightLeg.End] - positions[kRightLeg.Middle]).Length();
        Require(std::abs(first - 1.0f) < 0.0001f && std::abs(second - 1.0f) < 0.0001f,
            "Post-processed skinning must retain both segment lengths.");
    }

    SharedRef<SkeletalMesh> MakeMesh()
    {
        const auto skeleton = MakeShared<Skeleton>("test-rig", u8"Two legs", std::vector<SkeletonNode>
        {
            Node(-1, u8"Pelvis", {}),
            Node(0, u8"Right hip", {1, 0, 0}),
            Node(1, u8"Right knee", {0, -1, 0}),
            Node(2, u8"Right ankle", {0, -1, 0}),
            Node(3, u8"Right toe", {0, 0, 0.25f}),
            Node(0, u8"Left hip", {-1, 0, 0}),
            Node(5, u8"Left knee", {0, -1, 0}),
            Node(6, u8"Left ankle", {0, -1, 0}),
        });
        const auto reference = skeleton->GetReferenceToModel();
        SkeletalMeshData data{};
        for (uint32_t node = 0; node < reference.size(); ++node)
        {
            data.Geometry.Positions.push_back(reference[node].TransformPoint({}));
            data.Influences.push_back({{node, 0, 0, 0}, {1, 0, 0, 0}});
            data.Joints.push_back({node, reference[node].Inverse()});
        }
        return MakeShared<SkeletalMesh>("test-mesh", u8"One skinned vertex per bone", skeleton, std::move(data));
    }

    void CheckPausedPlayback(Scene& scene, SkeletalMeshComponent& corrected, const SkeletalMeshComponent& other)
    {
        const auto initialPose = corrected.GetDeformation();
        const auto initialPositions = corrected.GetPickingPositions();
        const std::vector<Vector3f> initial(initialPositions.begin(), initialPositions.end());
        TwoBoneIkTarget right{.Position = {1, -1.5f, 0}, .PolePosition = {1, 0, 1}};
        corrected.SetPosePostProcessor([&](SkeletalPose& pose)
        {
            Require(pose.GetNodes()[kRightLeg.End].Name == u8"Right ankle", "Post-processing exposes the rig.");
            Require(Position(pose, kRightLeg.End).NearlyEquals(initial[kRightLeg.End]),
                "Every evaluation starts from a fresh clip sample.");
            Require(pose.SolveTwoBoneIk(kRightLeg, right), "The right leg must solve.");
        });

        scene.Tick(0.25f);
        auto positions = corrected.GetPickingPositions();
        Require(positions[kRightLeg.End].NearlyEquals(right.Position, 0.0001f) && positions[kRightLeg.Middle][2] > 0,
            "A stationary clip applies the right ankle target and pole.");
        RequireBoneLengths(positions);

        right.Position[1] = -0.75f;
        scene.Tick(0.25f);
        positions = corrected.GetPickingPositions();
        Require(positions[kRightLeg.End].NearlyEquals(right.Position, 0.0001f),
            "A changed target updates skinning while the clip cursor is stationary.");
        Require(positions[0] == initial[0] && positions[kRightLeg.Root] == initial[kRightLeg.Root] &&
            positions[kLeftLeg.End] == initial[kLeftLeg.End] && positions[kRightLeg.Middle][2] > 0,
            "The pelvis and left ankle stay put and the right knee keeps its bend direction.");
        Require((positions[4] - positions[kRightLeg.End]).NearlyEquals(initial[4] - initial[kRightLeg.End], 0.0001f),
            "The toe follows the solved ankle, whose model rotation is preserved by default.");
        Require(other.GetPickingPositions()[kRightLeg.End] == initial[kRightLeg.End],
            "A second mesh sampling the same clip remains uncorrected.");

        right.Weight = 0.5f;
        scene.Tick(0.25f);
        positions = corrected.GetPickingPositions();
        Require(positions[kRightLeg.End][1] > initial[kRightLeg.End][1] && positions[kRightLeg.End][1] < right.Position[1],
            "Partial weight blends the correction.");
        RequireBoneLengths(positions);

        right.Weight = 0.0f;
        scene.Tick(0.25f);
        Require(corrected.GetDeformation()->Palette == initialPose->Palette, "Zero weight restores the input pose exactly.");

        right.Weight = 1.0f;
        scene.Tick(0.25f);
        const auto previous = corrected.GetDeformation();
        corrected.SetPosePostProcessor({});
        scene.Tick(0.25f);
        Require(corrected.GetDeformation()->Palette == initialPose->Palette && previous->Palette != initialPose->Palette,
            "Clearing post-processing restores the paused pose without changing a previously published frame.");
        const auto restored = corrected.GetDeformation();
        scene.Tick(0.25f);
        Require(corrected.GetDeformation() == restored, "The regular cache applies again after clearing the processor.");
    }

    void CheckBlendedPose(Scene& scene, SkeletalMeshComponent& mesh, const SharedRef<AnimationClip>& idle)
    {
        const auto raised = MakeShared<AnimationClip>("raised", u8"Raised pose", "test-rig", 1.0f, true,
            std::vector<AnimationTrack>
            {
                {.Node = 0, .Positions = {{.Time = 0, .Value = {0, 2, 0}}}},
            });
        float expectedHeight = 1.0f;
        mesh.SetPosePostProcessor([&](SkeletalPose& pose)
        {
            auto pelvis = pose.GetLocalTransform(0);
            Require(std::abs(pelvis.Position[1] - expectedHeight) < 0.0001f,
                "Post-processing runs after blending, and edits do not feed into the next transition.");
            pelvis.Position[0] += 1;
            pose.SetLocalTransform(0, pelvis);
            const auto hip = Position(pose, kRightLeg.Root);
            Require(hip.NearlyEquals(pelvis.Position + Vector3f(1, 0, 0)), "A local edit updates descendant models.");

            const auto original = pose.GetModelTransform(kRightLeg.End);
            const TwoBoneIkTarget invalidTarget{.Position = hip, .PolePosition = hip};
            Require(!pose.SolveTwoBoneIk({0, 2, 3}, invalidTarget) && pose.GetModelTransform(kRightLeg.End) == original,
                "A disconnected chain leaves the pose untouched.");

            const auto endRotation = Quaternionf::FromAxisAngle({0, 1, 0}, 1.0f);
            Require(pose.SolveTwoBoneIk(kRightLeg,
                {.Position = hip + Vector3f(0, -5, 0), .PolePosition = hip, .EndRotation = endRotation}),
                "A collinear pole and an unreachable target still produce a finite solution.");
            Require(Position(pose, kRightLeg.End).NearlyEquals(hip + Vector3f(0, -2, 0), 0.0001f) &&
                pose.GetModelTransform(kRightLeg.End).TransformDirection({0, 0, 1}).NearlyEquals(
                    endRotation.RotateVector({0, 0, 1}), 0.0001f), "Reach and the explicit end rotation are applied in model space.");
            Require(pose.SolveTwoBoneIk(kRightLeg, {.Position = hip, .PolePosition = hip + Vector3f(0, 0, 1)}) &&
                Position(pose, kRightLeg.End).NearlyEquals(hip, 0.0001f), "Equal segments can fold at the chain root.");
        });

        mesh.BlendToClip(raised, 1.0f);
        scene.Tick(0.5f);
        RequireBoneLengths(mesh.GetPickingPositions());
        expectedHeight = 0.5f;
        mesh.BlendToClip(idle, 1.0f);
        scene.Tick(0.5f);
        RequireBoneLengths(mesh.GetPickingPositions());
        mesh.SetPosePostProcessor({});
        scene.Tick(0.5f);
        Require(mesh.GetPickingPositions()[0] == Vector3f(), "Finishing the blend restores the original pelvis.");
    }
}

#if LIBE_TEST_SUITE
int RunSkeletalPoseTests()
#else
int main()
#endif
{
    try
    {
        const auto mesh = MakeMesh();
        const auto idle = MakeShared<AnimationClip>("idle", u8"Idle", "test-rig", 1.0f, true, std::vector<AnimationTrack>{});
        Scene scene;
        const auto first = scene.CreateActor()->AddComponent<SkeletalMeshComponent>();
        const auto second = scene.CreateActor()->AddComponent<SkeletalMeshComponent>();
        for (const auto& component : {first, second})
        {
            component->SetMesh(mesh);
            component->SetClip(idle);
            component->SetPlaybackRate(0.0f);
        }

        scene.Tick(0.25f);
        CheckPausedPlayback(scene, *first, *second);
        CheckBlendedPose(scene, *first, idle);
        std::cout << "Skeletal pose: paused targets, restoration, blend isolation and IK bounds passed.\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
