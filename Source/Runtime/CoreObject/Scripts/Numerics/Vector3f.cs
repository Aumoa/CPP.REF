using System.Runtime.InteropServices;

namespace Libe;

[StructLayout(LayoutKind.Sequential, Pack = 4)]
public struct Vector3f : IEquatable<Vector3f>
{
    public float X;
    public float Y;
    public float Z;

    public Vector3f(float scalar) : this(scalar, scalar, scalar)
    {
    }

    public Vector3f(float x, float y, float z)
    {
        X = x;
        Y = y;
        Z = z;
    }

    public float this[int index]
    {
        readonly get => index switch
        {
            0 => X,
            1 => Y,
            2 => Z,
            _ => throw new ArgumentOutOfRangeException(nameof(index)),
        };
        set
        {
            switch (index)
            {
                case 0:
                    X = value;
                    break;
                case 1:
                    Y = value;
                    break;
                case 2:
                    Z = value;
                    break;
                default:
                    throw new ArgumentOutOfRangeException(nameof(index));
            }
        }
    }

    public static Vector3f Zero() => default;

    public readonly float LengthSquared() => Dot(this, this);

    public readonly float Length() => (float)Math.Sqrt((double)X * X + (double)Y * Y + (double)Z * Z);

    public readonly Vector3f Normalized()
    {
        var length = Length();
        if (!(length > 0) || !float.IsFinite(length))
        {
            throw new ArithmeticException("Cannot normalize a zero or non-finite vector.");
        }

        return this / length;
    }

    public static float Dot(Vector3f left, Vector3f right) =>
        left.X * right.X + left.Y * right.Y + left.Z * right.Z;

    public static Vector3f Cross(Vector3f left, Vector3f right) => new(
        left.Y * right.Z - left.Z * right.Y,
        left.Z * right.X - left.X * right.Z,
        left.X * right.Y - left.Y * right.X);

    public readonly bool NearlyEquals(Vector3f other, float epsilon = 1e-5f) =>
        MathF.Abs(X - other.X) <= epsilon && MathF.Abs(Y - other.Y) <= epsilon && MathF.Abs(Z - other.Z) <= epsilon;

    public readonly bool Equals(Vector3f other) => X == other.X && Y == other.Y && Z == other.Z;

    public override readonly bool Equals(object? obj) => obj is Vector3f other && Equals(other);

    public override readonly int GetHashCode() => HashCode.Combine(X, Y, Z);

    public static bool operator ==(Vector3f left, Vector3f right) => left.Equals(right);

    public static bool operator !=(Vector3f left, Vector3f right) => !left.Equals(right);

    public static Vector3f operator -(Vector3f value) => new(-value.X, -value.Y, -value.Z);

    public static Vector3f operator +(Vector3f left, Vector3f right) =>
        new(left.X + right.X, left.Y + right.Y, left.Z + right.Z);

    public static Vector3f operator -(Vector3f left, Vector3f right) =>
        new(left.X - right.X, left.Y - right.Y, left.Z - right.Z);

    public static Vector3f operator *(Vector3f left, Vector3f right) =>
        new(left.X * right.X, left.Y * right.Y, left.Z * right.Z);

    public static Vector3f operator *(Vector3f value, float scalar) =>
        new(value.X * scalar, value.Y * scalar, value.Z * scalar);

    public static Vector3f operator *(float scalar, Vector3f value) => value * scalar;

    public static Vector3f operator /(Vector3f value, float scalar)
    {
        if (scalar == 0)
        {
            throw new DivideByZeroException("Cannot divide a vector by zero.");
        }

        return new(value.X / scalar, value.Y / scalar, value.Z / scalar);
    }
}
