using System.Runtime.InteropServices;

namespace Libe;

/// <summary>A value transform applying scale, then rotation, then translation.</summary>
[StructLayout(LayoutKind.Sequential, Pack = 4)]
public struct Transformf : IEquatable<Transformf>
{
    public Vector3f Position;
    public Quaternionf Rotation;
    public Vector3f Scale;

    public Transformf() : this(default, Quaternionf.Identity(), new Vector3f(1))
    {
    }

    public Transformf(Vector3f position, Quaternionf rotation, Vector3f scale)
    {
        Position = position;
        Rotation = rotation;
        Scale = scale;
    }

    public static Transformf Identity() => new();

    public readonly Matrix4x4f GetMatrix() => Matrix4x4f.AffineTransformation(Position, Scale, Rotation);

    public readonly Vector3f TransformPoint(Vector3f point) => TransformVector(point) + Position;

    public readonly Vector3f TransformVector(Vector3f vector) => Rotation.RotateVector(vector * Scale);

    public readonly Vector3f InverseTransformPoint(Vector3f point) => InverseTransformVector(point - Position);

    public readonly Vector3f InverseTransformVector(Vector3f vector)
    {
        for (var index = 0; index < 3; ++index)
        {
            if (Scale[index] == 0 || !float.IsFinite(Scale[index]))
            {
                throw new ArithmeticException("Cannot invert a zero or non-finite transform scale.");
            }
        }

        var result = Rotation.Conjugate().RotateVector(vector);
        return new(result.X / Scale.X, result.Y / Scale.Y, result.Z / Scale.Z);
    }

    public readonly bool Equals(Transformf other) => Position == other.Position && Rotation == other.Rotation && Scale == other.Scale;

    public override readonly bool Equals(object? obj) => obj is Transformf other && Equals(other);

    public override readonly int GetHashCode() => HashCode.Combine(Position, Rotation, Scale);

    public static bool operator ==(Transformf left, Transformf right) => left.Equals(right);

    public static bool operator !=(Transformf left, Transformf right) => !left.Equals(right);
}
