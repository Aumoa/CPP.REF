using System.Runtime.InteropServices;

namespace Libe;

/// <summary>Row-major matrix for row vectors; a * b applies a, then b.</summary>
[StructLayout(LayoutKind.Sequential, Pack = 4)]
public struct Matrix2x2f : IEquatable<Matrix2x2f>
{
    public Vector2f Row0;
    public Vector2f Row1;

    public Matrix2x2f(Vector2f row0, Vector2f row1)
    {
        Row0 = row0;
        Row1 = row1;
    }

    public float this[int row, int column]
    {
        readonly get => GetRow(row)[column];
        set
        {
            var vector = GetRow(row);
            vector[column] = value;
            switch (row)
            {
                case 0:
                    Row0 = vector;
                    break;
                case 1:
                    Row1 = vector;
                    break;
                default:
                    throw new ArgumentOutOfRangeException(nameof(row));
            }
        }
    }

    public readonly Vector2f GetRow(int row) => row switch
    {
        0 => Row0,
        1 => Row1,
        _ => throw new ArgumentOutOfRangeException(nameof(row)),
    };

    public static Matrix2x2f Identity()
    {
        var result = new Matrix2x2f();
        for (var index = 0; index < 2; ++index)
        {
            result[index, index] = 1;
        }

        return result;
    }

    public readonly Vector2f TransformVector(Vector2f vector) =>
        new(vector[0] * Row0[0] + vector[1] * Row1[0],
            vector[0] * Row0[1] + vector[1] * Row1[1]);

    public static Matrix2x2f operator *(Matrix2x2f left, Matrix2x2f right) =>
        new(right.TransformVector(left.Row0), right.TransformVector(left.Row1));

    public readonly Matrix2x2f Transposed()
    {
        var result = new Matrix2x2f();
        for (var row = 0; row < 2; ++row)
        {
            for (var column = 0; column < 2; ++column)
            {
                result[column, row] = this[row, column];
            }
        }

        return result;
    }

    public readonly Matrix2x2f Inverse()
    {
        Span<double> work = stackalloc double[4];
        Span<double> inverse = stackalloc double[4];
        for (var row = 0; row < 2; ++row)
        {
            for (var column = 0; column < 2; ++column)
            {
                work[row * 2 + column] = this[row, column];
            }
        }

        MatrixOperations.Invert(work, inverse, 2);
        var result = new Matrix2x2f();
        for (var row = 0; row < 2; ++row)
        {
            for (var column = 0; column < 2; ++column)
            {
                result[row, column] = MatrixOperations.CheckedFloat(inverse[row * 2 + column]);
            }
        }

        return result;
    }

    public readonly bool NearlyEquals(Matrix2x2f other, float epsilon = 1e-5f) =>
        Row0.NearlyEquals(other.Row0, epsilon) && Row1.NearlyEquals(other.Row1, epsilon);

    public readonly bool Equals(Matrix2x2f other) => Row0 == other.Row0 && Row1 == other.Row1;

    public override readonly bool Equals(object? obj) => obj is Matrix2x2f other && Equals(other);

    public override readonly int GetHashCode() => HashCode.Combine(Row0, Row1);

    public static bool operator ==(Matrix2x2f left, Matrix2x2f right) => left.Equals(right);

    public static bool operator !=(Matrix2x2f left, Matrix2x2f right) => !left.Equals(right);
}
