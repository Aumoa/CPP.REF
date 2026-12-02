# Color values

`Color.h` in the header-only Numerics module provides `Color<T>` for floating-point
scalars and `Colorf = Color<float>`. C# Core provides `libe.Colorf` with the same
RGBA channel order and operations.

```cpp
const libe::Colorf tint(2.0f, 0.5f, 0.25f); // Opaque, linear-light HDR color.
const auto faded = tint.WithAlpha(0.5f);
const auto rgba = faded.ToArray(); // Interoperate with existing array-based APIs.
const auto linear = libe::Colorf::FromSrgb(libe::Colorf(0.5f, 0.5f, 0.5f));
```

- Public `R`, `G`, `B`, `A` channels hold linear-light RGB and straight
  (unpremultiplied) alpha. Construction, arithmetic and boundary conversion do
  not clamp, normalize, premultiply or implicitly change color spaces.
- Default construction is transparent black on both sides, including C#
  `default(Colorf)`. The RGB constructor defaults alpha to one. `Transparent()`,
  `Black()` and `White()` provide common values.
- Addition, subtraction, component multiplication and scalar multiplication
  affect all four channels. `Lerp` is unclamped; `WithAlpha` changes alpha only.
- `FromSrgb` explicitly decodes RGB; `ToSrgb` explicitly encodes it for an sRGB
  boundary. Both preserve alpha and use the piecewise sRGB transfer function.
  Negative channels use its linear segment; HDR channels remain unclamped.
  Do not encode again when a render target already performs sRGB encoding.
- Native Vector4 construction is explicit; `ToVector()` converts back.
  `ToArray()` provides four components for existing renderer APIs. C# offers
  Vector4f construction and `ToVector()` without allocating an array.
- The public CoreObject manual mapping supports value, const-reference input
  and value return in reflected methods. Native conversion explicitly packs
  RGBA into `NumericValue<4>`; the managed sequential wire layout is 16 bytes.
  Neither side assumes a future native SIMD layout matches managed storage.

Existing array/vector color APIs remain compatible and are not migrated by
adding this type. Packed byte colors, named palettes and color grading are
separate features.
