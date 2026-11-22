# Camera and RenderView

Camera is a scene-independent Engine value type containing optics, not a managed
Object or an Actor. It stores projection mode, vertical FOV in radians,
orthographic height in world units, and near/far distances. Pose belongs to the
caller. CameraComponent now owns Camera settings and supplies its Actor's
Transform; an editor viewport can keep its own pose/settings outside the scene.
[Scene](Scene.md) now owns Actors, while Camera/RenderView remain independent of
that ownership. [CameraComponent](Components.md) connects them without a global
active camera. CameraActor convenience classes and controllers are not implemented.

## Constructing a view

```cpp
const libe::Camera camera
{
    .Projection = libe::CameraProjection::Perspective,
    .VerticalFovRadians = std::numbers::pi_v<float> / 3.0f,
    .NearPlane = 0.1f,
    .FarPlane = 1000.0f,
};
const libe::Transformf cameraPose
{
    .Position = libe::Vector3f(0.0f, 0.0f, 3.0f),
    .Rotation = libe::Quaternionf::Identity(),
};
const libe::RhiViewport viewport
{
    .Width = 1280,
    .Height = 720,
};
const auto view = camera.CreateRenderView(cameraPose, viewport);
const auto localToClip = view.GetLocalToClip(model.GetMatrix());
```

Include Camera.h and provide a Transformf named model for the example's last
line. Camera defaults to perspective, 60-degree vertical FOV, near 0.1 and far
1000. Orthographic mode uses OrthographicHeight (default 10); width follows
viewport aspect. GetProjectionMatrix(aspectRatio) is also available independently
of creating a RenderView. Only the selected projection mode's settings are used.

CreateRenderView derives the view from Position and Rotation. Rotation is
normalized using Quaternion's existing range/error behavior; nonunit input is
supported, while zero/non-finite rotations are rejected. Scale is deliberately
ignored, including zero/negative/non-finite scale values; a scaled parent must
supply an appropriate world pose if scene hierarchies are added later.

RenderView owns copies of position, view, projection, cached view-projection and
viewport. Getters return const references. It has no default/invalid state and no
camera/scene pointers; later camera edits do not change an existing view. Copies
and assignments use ordinary C++ value semantics. Create another snapshot when
pose, optics or viewport changes. There are no lazy caches or allocations.
The snapshot has no target resource reference: the caller selects the render
target and supplies its view's viewport with the draw.

## Coordinates and projection

- Right-handed coordinates, +X right, +Y up, camera forward -Z.
- Matrices remain row-major with row vectors. ViewProjection is View * Projection;
  LocalToClip is Model * View * Projection. Quaternion multiplication retains its
  existing opposite application order.
- Finite forward depth maps near to 0 and far to 1. Perspective requires
  0 < near < far; orthographic permits 0 <= near < far. Reversed/infinite depth,
  asymmetric projection, jitter and stereo are not implemented.
- Perspective VerticalFovRadians must be finite and strictly between 0 and pi.
  Dimensions/aspect must be finite and positive. Parameters outside these ranges,
  non-finite poses, invalid rotations and unrepresentable matrices throw
  std::domain_error. These checks do not establish an error bound for extreme or
  poorly conditioned floating-point inputs.
- Projection produces homogeneous clip coordinates. Use TransformVector with a
  Vector4 and divide xyz by w when CPU NDC coordinates are needed; the existing
  affine TransformPoint intentionally performs no perspective divide. Points
  behind a perspective camera have negative clip w and are not visible points.
- RhiViewport uses a top-left pixel origin and positive integer extent. View
  creation rejects empty or overflowing rectangles. A minimized window skips
  view creation. RHI drawing additionally checks that the viewport fits the
  actual render target, and uses it for viewport/scissor in both APIs. The entire
  target is cleared before the viewport-limited draw. Target limits still apply.

Generic float/double projection and pose math lives in Numerics Matrix<T,4,4>:
ViewFromPose, PerspectiveRightHanded and OrthographicRightHanded. Camera/RenderView
use the engine's float aliases. RHI consumes only a 64-byte LocalToClip array
and RhiViewport, without a Camera/RenderView dependency. Vulkan's existing DXC
vertex Y inversion preserves the common screen orientation.

The finite right-handed perspective convention follows the
[DirectXMath RH projection contract](https://learn.microsoft.com/en-us/windows/win32/api/directxmath/nf-directxmath-xmmatrixperspectivefovrh)
and the common [Vulkan zero-to-one clip-depth convention](https://docs.vulkan.org/guide/latest/depth.html).
These references describe conventions, not runtime library dependencies.

## Bootstrap and validation

The static triangle uses an explicitly selected perspective CameraComponent on
an Actor at (0.2,0.1,1), identity rotation
and 90-degree vertical FOV. The model retains scale (0.8,0.8,1) and position
(0.1,0.05,0). Resize updates viewport aspect; world dimensions retain their pixel
proportions. The loop is still event-driven. Camera controls, depth testing,
indexed geometry and continuous simulation are separate work.

CameraTests.cpp checks float/double near/far mapping, FOV/aspect corners,
perspective foreshortening versus orthographic size, positive/negative clip w,
rotated/translated nonunit-quaternion view round trips, snapshot independence,
copying, ignored scale, viewport overflow and invalid settings. C# xUnit tests
compile/run it through BuildTool in Debug and Release. Run:

```powershell
dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj --filter FullyQualifiedName~NativeRuntimeTests
./Scripts/BuildEditor.ps1 -Platform Windows -SmokeTest
./Scripts/BuildEditor.ps1 -Platform Linux -SmokeTest
```

EditorSmokeTest uses an independent analytic projection of the diagnostic triangle
to check three RGB barycentric samples and its center across resize/restore,
alongside background, idle wait and close checks. Actual captures remain under
Artifacts/Tests/EditorSmokeTest. See [Graphics.md](Graphics.md) for graphics
validation layers and software-Vulkan limitations.

Validated on 2026-11-15: all 51 C# tests passed, including Debug/Release native
Camera and existing Numerics probes. An independent GCC 15 `-O2 -Wall -Wextra
-Wpedantic -Werror` build of CameraTests.cpp + Camera.cpp + RenderView.cpp passed
without Object/GPU implementations. Windows MSVC Debug/Release and WSLg Clang 20
Debug/GCC 15 Release passed visible camera-projected output, resize, restore,
idle wait and close checks. Vulkan synchronization validation passed on llvmpipe;
this is software correctness evidence, not hardware performance validation.
