using System.Runtime.InteropServices;

namespace Libe;

/// <summary>Row-major matrix for row vectors; a * b applies a, then b.</summary>
[StructLayout(LayoutKind.Sequential, Pack = 4)]
public struct Matrix3x3f : IEquatable<Matrix3x3f>
{
    public Vector3f Row0;
    public Vector3f Row1;
    public Vector3f Row2;

    public Matrix3x3f(Vector3f row0, Vector3f row1, Vector3f row2)
    {
        Row0 = row0;
        Row1 = row1;
        Row2 = row2;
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
                case 2:
                    Row2 = vector;
                    break;
                default:
                    throw new ArgumentOutOfRangeException(nameof(row));
            }
        }
    }

    public readonly Vector3f GetRow(int row) => row switch
    {
        0 => Row0,
        1 => Row1,
        2 => Row2,
        _ => throw new ArgumentOutOfRangeException(nameof(row)),
    };

    public static Matrix3x3f Identity()
    {
        var result = new Matrix3x3f();
        for (var index = 0; index < 3; ++index)
        {
            result[index, index] = 1;
        }

        return result;
    }

    public readonly Vector3f TransformVector(Vector3f vector) =>
        new(vector[0] * Row0[0] + vector[1] * Row1[0] + vector[2] * Row2[0],
            vector[0] * Row0[1] + vector[1] * Row1[1] + vector[2] * Row2[1],
            vector[0] * Row0[2] + vector[1] * Row1[2] + vector[2] * Row2[2]);

    public static Matrix3x3f operator *(Matrix3x3f left, Matrix3x3f right) =>
        new(right.TransformVector(left.Row0), right.TransformVector(left.Row1), right.TransformVector(left.Row2));

    public readonly Matrix3x3f Transposed()
    {
        var result = new Matrix3x3f();
        for (var row = 0; row < 3; ++row)
        {
            for (var column = 0; column < 3; ++column)
            {
                result[column, row] = this[row, column];
            }
        }

        return result;
    }

    public readonly Matrix3x3f Inverse()
    {
        Span<double> work = stackalloc double[9];
        Span<double> inverse = stackalloc double[9];
        for (var row = 0; row < 3; ++row)
        {
            for (var column = 0; column < 3; ++column)
            {
                work[row * 3 + column] = this[row, column];
            }
        }

        MatrixOperations.Invert(work, inverse, 3);
        var result = new Matrix3x3f();
        for (var row = 0; row < 3; ++row)
        {
            for (var column = 0; column < 3; ++column)
            {
                result[row, column] = MatrixOperations.CheckedFloat(inverse[row * 3 + column]);
            }
        }

        return result;
    }

    public readonly bool NearlyEquals(Matrix3x3f other, float epsilon = 1e-5f) =>
        Row0.NearlyEquals(other.Row0, epsilon) && Row1.NearlyEquals(other.Row1, epsilon) && Row2.NearlyEquals(other.Row2, epsilon);

    public readonly bool Equals(Matrix3x3f other) => Row0 == other.Row0 && Row1 == other.Row1 && Row2 == other.Row2;

    public override readonly bool Equals(object? obj) => obj is Matrix3x3f other && Equals(other);

    public override readonly int GetHashCode() => HashCode.Combine(Row0, Row1, Row2);

    public static bool operator ==(Matrix3x3f left, Matrix3x3f right) => left.Equals(right);

    public static bool operator !=(Matrix3x3f left, Matrix3x3f right) => !left.Equals(right);
}
