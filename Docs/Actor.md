# Actor and spatial values

`libe::Actor` (`Source/Runtime/Engine`) derives directly from `Object` and owns a
`TransformF` value. `GetTransform()` provides mutable/const access;
`SetTransform()` replaces that value. Object identity remains noncopyable and
nonmovable. There are no serialized properties, generated headers, scene
ownership, components, parent/child relationships or lifecycle callbacks yet.

## Numerics

The header-only `libe.Numerics` module adapts CPP.REF's
`Numerics/VectorInterface/Vector.h`, `Numerics/TransformInterface/Quaternion.h`
and `Numerics/TransformInterface/Transform.h`. It keeps dimension/scalar templates,
Hamilton quaternion multiplication and scale/rotate/translate evaluation, with
libeEngine naming and standard C++ implementations. It does not import the
reference's CoreMinimal, reflection, strings, DirectXMath or matrix dependencies.
This initial subset does not promise SIMD optimization.

- `Vector<T, N>` stores floating-point components in `m_values`, accessed with
  `operator[]`. `Vector2<T>`, `Vector3<T>`, `Vector4<T>` default to float;
  `Vector2F`, `Vector3F`, `Vector4F` are explicit float aliases.
- `Quaternion<T>` stores xyz in `m_vector` and w in `m_w`. `QuaternionF` is float.
  The default is identity. `FromAxisAngle(axis, angleRadians)` normalizes the axis.
  Positive angles follow the right-hand rule (positive Z rotates +X toward +Y).
  `(left * right).RotateVector(v)` applies right then left. Rotation accepts
  nonunit quaternions by normalizing them. This does not select a renderer's
  camera/projection convention.
- `Transform<T>` / `TransformF` store `m_position`, `m_rotation`, `m_scale`.
  Defaults are zero, identity, one. Points use rotation(scale * point) + position;
  vectors omit translation. Inverse operations undo translation, rotation, scale
  in reverse order, including nonuniform/negative scale. Zero scale is allowed
  for forward transforms but cannot be inverted.

Zero/non-finite normalization, invalid quaternion inversion, non-finite axis
angles and zero scalar division throw `std::domain_error`. Ordinary arithmetic
has normal floating-point behavior; callers supply finite spatial values.
There is no general TRS composition/inverse-value API: rotated nonuniform scales
can produce shear, which cannot always be represented by another TRS value.
Matrices, Euler conversion and interpolation can be added when required.

## Validation

`dotnet test Source/Tools/BuildTool.Tests/BuildTool.Tests.csproj` includes a C#
xUnit integration test that builds and runs `Engine/Tests/ActorTests.cpp` using
BuildTool. It checks float/double math, noncommuting rotations, inverse transforms,
invalid input and Actor identity/defaults. The native probe can also be compiled
with Core/Object.cpp and Engine/Actor.cpp on another supported C++23 toolchain.
