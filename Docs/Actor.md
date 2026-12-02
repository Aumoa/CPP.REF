# Actor and spatial values

`libe::Actor` (`Source/Runtime/Engine`) derives directly from `Object` and owns a
`Transformf` value. `GetTransform()` provides mutable/const access;
`SetTransform()` replaces that value. Object identity remains noncopyable and
nonmovable. Scene creates typed SharedRef actors with borrowed GetScene() metadata;
detached actors use MakeShared returning SharedRef, with SharedPtr for nullable ownership. Keep WeakPtr for
non-owning relationships. See [Scene.md](Scene.md) for ownership, invalidation and iteration rules. Generated type metadata is implemented;
serialized properties, Actor parent/child relationships and gameplay lifecycle
callbacks remain future work.
Actor owns Components through SharedPtr; see [Components.md](Components.md).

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
- `Quaternion<T>` stores xyz in `Imaginary` and w in `W`. `Quaternionf` is float.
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
