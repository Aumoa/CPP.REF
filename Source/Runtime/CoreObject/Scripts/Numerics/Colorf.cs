using System.Runtime.InteropServices;

namespace libe;

/// <summary>Linear-light RGB with straight alpha. Values are not clamped.</summary>
[StructLayout(LayoutKind.Sequential, Pack = 4)]
public struct Colorf : IEquatable<Colorf>
{
    public float R;
    public float G;
    public float B;
    public float A;

    public Colorf(float red, float green, float blue, float alpha = 1)
    {
        R = red;
        G = green;
        B = blue;
        A = alpha;
    }

    public Colorf(Vector4f value) : this(value.X, value.Y, value.Z, value.W)
    {
    }

    public readonly Vector4f ToVector() => new(R, G, B, A);

    public readonly Colorf WithAlpha(float alpha) => new(R, G, B, alpha);

    public static Colorf Transparent() => default;

    public static Colorf Black() => new(0, 0, 0);

    public static Colorf White() => new(1, 1, 1);

    public readonly bool Equals(Colorf other) => R == other.R && G == other.G && B == other.B && A == other.A;

    public override readonly bool Equals(object? obj) => obj is Colorf other && Equals(other);

    public override readonly int GetHashCode() => HashCode.Combine(R, G, B, A);

    public static bool operator ==(Colorf left, Colorf right) => left.Equals(right);

    public static bool operator !=(Colorf left, Colorf right) => !left.Equals(right);

    public static Colorf operator +(Colorf left, Colorf right) =>
        new(left.R + right.R, left.G + right.G, left.B + right.B, left.A + right.A);

    public static Colorf operator -(Colorf left, Colorf right) =>
        new(left.R - right.R, left.G - right.G, left.B - right.B, left.A - right.A);

    public static Colorf operator *(Colorf left, Colorf right) =>
        new(left.R * right.R, left.G * right.G, left.B * right.B, left.A * right.A);

    // Arithmetic affects all four channels, including alpha.
    public static Colorf operator *(Colorf value, float scalar) =>
        new(value.R * scalar, value.G * scalar, value.B * scalar, value.A * scalar);

    public static Colorf operator *(float scalar, Colorf value) => value * scalar;

    /// <summary>Unclamped interpolation; values outside [0, 1] extrapolate.</summary>
    public static Colorf Lerp(Colorf from, Colorf to, float amount) => from + (to - from) * amount;

    /// <summary>Decode sRGB channels, preserving the linear alpha channel.</summary>
    public static Colorf FromSrgb(Colorf encoded) =>
        new(DecodeSrgb(encoded.R), DecodeSrgb(encoded.G), DecodeSrgb(encoded.B), encoded.A);

    /// <summary>Encode RGB for an sRGB boundary, preserving the linear alpha channel.</summary>
    public readonly Colorf ToSrgb() => new(EncodeSrgb(R), EncodeSrgb(G), EncodeSrgb(B), A);

    private static float DecodeSrgb(float value) => value <= 0.04045f
        ? value / 12.92f
        : MathF.Pow((value + 0.055f) / 1.055f, 2.4f);

    private static float EncodeSrgb(float value) => value <= 0.0031308f
        ? value * 12.92f
        : 1.055f * MathF.Pow(value, 1 / 2.4f) - 0.055f;
}
