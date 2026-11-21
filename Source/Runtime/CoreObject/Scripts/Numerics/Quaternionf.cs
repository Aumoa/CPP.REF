using System.Runtime.InteropServices;

namespace Libe;

/// <summary>Hamilton quaternion; left * right applies right, then left.</summary>
[StructLayout(LayoutKind.Sequential, Pack = 4)]
public struct Quaternionf : IEquatable<Quaternionf>
{
    public Vector3f Imaginary;
    public float W;

    public Quaternionf() : this(0, 0, 0, 1)
    {
    }

    public Quaternionf(float x, float y, float z, float w) : this(new Vector3f(x, y, z), w)
    {
    }

    public Quaternionf(Vector3f imaginary, float w)
    {
        Imaginary = imaginary;
        W = w;
    }

    public static Quaternionf Identity() => new();

    public readonly Quaternionf Conjugate() => new(-Imaginary, W);

    public readonly Quaternionf Normalized()
    {
        var components = new Vector4f(Imaginary.X, Imaginary.Y, Imaginary.Z, W).Normalized();
        return new(components.X, components.Y, components.Z, components.W);
    }

    public readonly Quaternionf Inverse()
    {
        var length = new Vector4f(Imaginary.X, Imaginary.Y, Imaginary.Z, W).Length();
        if (!(length > 0) || !float.IsFinite(length))
        {
            throw new ArithmeticException("Cannot invert a zero or non-finite quaternion.");
        }

        return new((-Imaginary / length) / length, (W / length) / length);
    }

    public readonly Vector3f RotateVector(Vector3f vector)
    {
        var rotation = Normalized();
        var twiceCross = 2 * Vector3f.Cross(rotation.Imaginary, vector);
        return vector + rotation.W * twiceCross + Vector3f.Cross(rotation.Imaginary, twiceCross);
    }

    public static Quaternionf FromAxisAngle(Vector3f axis, float angleRadians)
    {
        if (!float.IsFinite(angleRadians))
        {
            throw new ArithmeticException("Rotation angle must be finite.");
        }

        var normal = axis.Normalized();
        var halfAngle = angleRadians / 2;
        return new(normal * MathF.Sin(halfAngle), MathF.Cos(halfAngle));
    }

    public static Quaternionf operator *(Quaternionf left, Quaternionf right) => new(
        right.Imaginary * left.W + left.Imaginary * right.W + Vector3f.Cross(left.Imaginary, right.Imaginary),
        left.W * right.W - Vector3f.Dot(left.Imaginary, right.Imaginary));

    public readonly bool Equals(Quaternionf other) => Imaginary == other.Imaginary && W == other.W;

    public override readonly bool Equals(object? obj) => obj is Quaternionf other && Equals(other);

    public override readonly int GetHashCode() => HashCode.Combine(Imaginary, W);

    public static bool operator ==(Quaternionf left, Quaternionf right) => left.Equals(right);

    public static bool operator !=(Quaternionf left, Quaternionf right) => !left.Equals(right);
}
