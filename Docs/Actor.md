# Actor and spatial values

`libe::Actor` (`Source/Runtime/Engine`) derives directly from `Object` and owns a
`Transformf` value. `GetTransform()` provides mutable/const access;
`SetTransform()` replaces that value. Object identity remains noncopyable and
nonmovable. Scene creates typed SharedRef actors with borrowed GetScene() metadata;
detached actors use MakeShared returning SharedRef, with SharedPtr for nullable ownership. Keep WeakPtr for
non-owning relationships. See [Scene.md](Scene.md) for ownership, invalidation and iteration rules.
Actor owns Components through SharedPtr; see [Components.md](Components.md).

## Parent and child Actors

```csharp
var parent = scene.CreateActor();
var child = scene.CreateActor();
child.Transform = new Transformf
{
    Position = new Vector3f(1, 0, 0),
};
child.SetParent(parent);
var worldPosition = child.WorldPosition;
child.SetParent(null);
```

`Transform` in C# and `GetTransform()` in C++ describe the local pose. Assigning
or clearing a parent keeps those local values. Both Actors must be live members
of the same Scene. Parenting to self or a descendant throws before changing
either link. C# exposes `Parent`, `ChildCount`, and zero-based `GetChild(index)`.
Outliner displays descendants under their parents. Drag an Actor onto another
Actor's row center to make it a child. The top and bottom edges show an
insertion line and place the dragged Actor before or after that row, under
the same parent as the row. This also works for root Actors. Dropping at the
current parent's edge promotes the child out of that hierarchy. The scene name
and empty Outliner space move it to the root. A row's left indentation also
targets a shallower parent. The prospective parent is marked while dragging.
Esc cancels the drag. Undo/Redo replays the parent, order and local Transform
as one edit. Saving the scene preserves root and sibling order.
Editor parent changes, including **Set Parent…**, preserve world position,
quaternion rotation and world-axis lengths. When the new local matrix is
representable as TRS, its full world matrix is preserved. Rotated nonuniform
scales can introduce shear, so that case preserves those world values while
approximating the affine shape. Zero-scale destination ancestors reject the edit
before changing the hierarchy. The native `SetParent` API retains its local-pose
contract. Properties edits the local pose.

`GetWorldMatrix()` / `WorldMatrix` composes `local * parentWorld` and retains
shear from rotated, nonuniformly scaled ancestors. Meshes, ray instances, and
mesh picking use that affine matrix. World position follows the full matrix.
World rotation composes the ancestor quaternions and supplies the camera and
directional light orientation. Queries read the current local transforms and
walk the ancestor chain without a cache.

`TranslateWorld()` moves the Actor by a world-space displacement while preserving
its local rotation and scale. It uses `GetWorldToParentMatrix()` to convert the
displacement, including rotation, nonuniform scale and shear from the ancestor
chain. `MovementComponent::MoveWorld()` uses this path. The Scene View move gizmo
captures the same conversion at the start of a drag and applies each preview to
the starting local position. A non-invertible parent chain throws `std::domain_error`
before changing the Actor and prevents the gizmo from beginning a move drag.

`Active` is the Actor's local switch. `ActiveInHierarchy` is true when the
Actor and its ancestors are active. Rendering, picking, and ticking use the
effective state. The Scene owns all Actors. Destroying an Actor invalidates the
whole subtree, and editor Undo restores all Actors and their links.

## Numerics

The header-only `libe.Numerics` module adapts CPP.REF's
`Numerics/VectorInterface/Vector.h`, `Numerics/TransformInterface/Quaternion.h`,
`Numerics/TransformInterface/Transform.h` and `Numerics/MatrixInterface/`. It keeps dimension/scalar templates,
Hamilton quaternion multiplication and scale/rotate/translate evaluation, with
libeEngine naming and standard C++ implementations. It does not import the
reference's CoreMinimal, reflection, strings or DirectXMath dependencies.
Common runtime float operations have measured SIMD/fixed-expression paths;
see [NumericsOptimization.md](NumericsOptimization.md) for scope and results.

`Color<T>` and its `Colorf` alias provide linear RGBA values, explicit sRGB
conversion and C# value bindings; see [Color values](Color.md).

- `Vector<T, N>` stores floating-point components in `Values`, accessed with
  `operator[]`. `Vector2<T>`, `Vector3<T>`, `Vector4<T>` default to float;
  `Vector2f`, `Vector3f`, `Vector4f` are explicit float aliases.
- `Quaternion<T>` stores xyz in `Vector_` and w in `W`. `Quaternionf` is float.
  The default is identity. `FromAxisAngle(axis, angleRadians)` normalizes the axis.
  Positive angles follow the right-hand rule (positive Z rotates +X toward +Y).
  `(left * right).RotateVector(v)` applies right then left. Rotation accepts
  nonunit quaternions by normalizing them. This does not select a renderer's
  camera/projection convention.
- `Transform<T>` / `Transformf` store `Position`, `Rotation`, `Scale`.
  Defaults are zero, identity, one. Points use rotation(scale * point) + position;
  vectors omit translation. Inverse operations undo translation, rotation, scale
  in reverse order, including nonuniform/negative scale. Zero scale is allowed
  for forward transforms but cannot be inverted.

Zero/non-finite normalization, invalid quaternion inversion, non-finite axis
angles and zero scalar division throw `std::domain_error`. Ordinary arithmetic
has normal floating-point behavior; callers supply finite spatial values.
There is no general TRS composition/inverse-value API: rotated nonuniform scales
can produce shear, which cannot always be represented by another TRS value.
`Matrix<T, Rows, Columns>` stores row-major `Rows` and supports rectangular
multiplication and transpose. Square matrices provide determinant and inverse.
Common float3x3/4x4 runtime operations have SSE2 specializations; inverse falls
back to partial pivoting for sensitive/range-limited candidates. Other scalars,
dimensions and unsupported ISAs use the generic implementation. Inverse rejects singular matrices and non-finite input/results; determinant rejects
non-finite input, with normal floating-point overflow behavior;
ill-conditioned matrices have ordinary floating-point accuracy limits. Aliases
include Matrix2x2/3x2/3x3/4x4 and float aliases ending in F. Default matrices are
zero; `Identity()` is explicit (rectangular identity sets the available diagonal).

Matrices use row vectors: `v * (a * b)` applies a then b. Translation is in the
last row. `Transform.GetMatrix()` converts scale/rotate/translate to an affine
4x4 matrix; `TransformPoint()` uses w=1 without perspective divide,
`TransformDirection()` uses w=0, and generic `TransformVector()` accepts the full
row vector, including w. This matrix composition order differs from quaternion
products, which apply the right operand first. Matrices preserve shear when
composed. ViewFromPose and finite PerspectiveRightHanded/OrthographicRightHanded
factories use the row-vector, -Z-forward, zero-to-one depth convention described
in [Camera.md](Camera.md). Decomposition, Euler conversion and interpolation
remain future work.

## Validation

`dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj` includes a C#
xUnit integration test that builds and runs `Engine/Tests/ActorTests.cpp` using
BuildTool. It checks float/double math, noncommuting rotations, inverse transforms,
invalid input and Actor identity/defaults. Standalone Actor probes now also link Engine/Scene.cpp and Engine/Component.cpp
alongside CoreObject/Object.cpp and Engine/Actor.cpp for native lifetime helpers.
