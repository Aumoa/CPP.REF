using System.Runtime.InteropServices;

namespace Libe;

[StructLayout(LayoutKind.Sequential, Pack = 4)]
public struct Vector2f : IEquatable<Vector2f>
{
    public float X;
    public float Y;

    public Vector2f(float scalar) : this(scalar, scalar)
    {
    }

    public Vector2f(float x, float y)
    {
        X = x;
        Y = y;
    }

    public float this[int index]
    {
        readonly get => index switch
        {
            0 => X,
            1 => Y,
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
                default:
                    throw new ArgumentOutOfRangeException(nameof(index));
            }
        }
    }

    public static Vector2f Zero() => default;

    public readonly float LengthSquared() => Dot(this, this);

    public readonly float Length() => (float)Math.Sqrt((double)X * X + (double)Y * Y);

    public readonly Vector2f Normalized()
    {
        var length = Length();
        if (!(length > 0) || !float.IsFinite(length))
        {
            throw new ArithmeticException("Cannot normalize a zero or non-finite vector.");
        }

        return this / length;
    }

    public static float Dot(Vector2f left, Vector2f right) =>
        left.X * right.X + left.Y * right.Y;

    public readonly bool NearlyEquals(Vector2f other, float epsilon = 1e-5f) =>
        MathF.Abs(X - other.X) <= epsilon && MathF.Abs(Y - other.Y) <= epsilon;

    public readonly bool Equals(Vector2f other) => X == other.X && Y == other.Y;

    public override readonly bool Equals(object? obj) => obj is Vector2f other && Equals(other);

    public override readonly int GetHashCode() => HashCode.Combine(X, Y);

    public static bool operator ==(Vector2f left, Vector2f right) => left.Equals(right);

    public static bool operator !=(Vector2f left, Vector2f right) => !left.Equals(right);

    public static Vector2f operator -(Vector2f value) => new(-value.X, -value.Y);

    public static Vector2f operator +(Vector2f left, Vector2f right) =>
        new(left.X + right.X, left.Y + right.Y);

    public static Vector2f operator -(Vector2f left, Vector2f right) =>
        new(left.X - right.X, left.Y - right.Y);

    public static Vector2f operator *(Vector2f left, Vector2f right) =>
        new(left.X * right.X, left.Y * right.Y);

    public static Vector2f operator *(Vector2f value, float scalar) =>
        new(value.X * scalar, value.Y * scalar);

    public static Vector2f operator *(float scalar, Vector2f value) => value * scalar;

    public static Vector2f operator /(Vector2f value, float scalar)
    {
        if (scalar == 0)
        {
            throw new DivideByZeroException("Cannot divide a vector by zero.");
        }

        return new(value.X / scalar, value.Y / scalar);
    }
}
