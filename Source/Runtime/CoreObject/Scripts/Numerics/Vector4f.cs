using System.Runtime.InteropServices;

namespace Libe;

[StructLayout(LayoutKind.Sequential, Pack = 4)]
public struct Vector4f : IEquatable<Vector4f>
{
    public float X;
    public float Y;
    public float Z;
    public float W;

    public Vector4f(float scalar) : this(scalar, scalar, scalar, scalar)
    {
    }

    public Vector4f(float x, float y, float z, float w)
    {
        X = x;
        Y = y;
        Z = z;
        W = w;
    }

    public float this[int index]
    {
        readonly get => index switch
        {
            0 => X,
            1 => Y,
            2 => Z,
            3 => W,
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
                case 3:
                    W = value;
                    break;
                default:
                    throw new ArgumentOutOfRangeException(nameof(index));
            }
        }
    }

    public static Vector4f Zero() => default;

    public readonly float LengthSquared() => Dot(this, this);

    public readonly float Length() => (float)Math.Sqrt((double)X * X + (double)Y * Y + (double)Z * Z + (double)W * W);

    public readonly Vector4f Normalized()
    {
        var length = Length();
        if (!(length > 0) || !float.IsFinite(length))
        {
            throw new ArithmeticException("Cannot normalize a zero or non-finite vector.");
        }

        return this / length;
    }

    public static float Dot(Vector4f left, Vector4f right) =>
        left.X * right.X + left.Y * right.Y + left.Z * right.Z + left.W * right.W;

    public readonly bool NearlyEquals(Vector4f other, float epsilon = 1e-5f) =>
        MathF.Abs(X - other.X) <= epsilon &&
        MathF.Abs(Y - other.Y) <= epsilon &&
        MathF.Abs(Z - other.Z) <= epsilon &&
        MathF.Abs(W - other.W) <= epsilon;

    public readonly bool Equals(Vector4f other) => X == other.X && Y == other.Y && Z == other.Z && W == other.W;

    public override readonly bool Equals(object? obj) => obj is Vector4f other && Equals(other);

    public override readonly int GetHashCode() => HashCode.Combine(X, Y, Z, W);

    public static bool operator ==(Vector4f left, Vector4f right) => left.Equals(right);

    public static bool operator !=(Vector4f left, Vector4f right) => !left.Equals(right);

    public static Vector4f operator -(Vector4f value) => new(-value.X, -value.Y, -value.Z, -value.W);

    public static Vector4f operator +(Vector4f left, Vector4f right) =>
        new(left.X + right.X, left.Y + right.Y, left.Z + right.Z, left.W + right.W);

    public static Vector4f operator -(Vector4f left, Vector4f right) =>
        new(left.X - right.X, left.Y - right.Y, left.Z - right.Z, left.W - right.W);

    public static Vector4f operator *(Vector4f left, Vector4f right) =>
        new(left.X * right.X, left.Y * right.Y, left.Z * right.Z, left.W * right.W);

    public static Vector4f operator *(Vector4f value, float scalar) =>
        new(value.X * scalar, value.Y * scalar, value.Z * scalar, value.W * scalar);

    public static Vector4f operator *(float scalar, Vector4f value) => value * scalar;

    public static Vector4f operator /(Vector4f value, float scalar)
    {
        if (scalar == 0)
        {
            throw new DivideByZeroException("Cannot divide a vector by zero.");
        }

        return new(value.X / scalar, value.Y / scalar, value.Z / scalar, value.W / scalar);
    }
}
