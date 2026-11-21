using System.Runtime.InteropServices;

namespace libe;

/// <summary>Row-major matrix for row vectors; a * b applies a, then b.</summary>
[StructLayout(LayoutKind.Sequential, Pack = 4)]
public struct Matrix4x4f : IEquatable<Matrix4x4f>
{
    public Vector4f Row0;
    public Vector4f Row1;
    public Vector4f Row2;
    public Vector4f Row3;

    public Matrix4x4f(Vector4f row0, Vector4f row1, Vector4f row2, Vector4f row3)
    {
        Row0 = row0;
        Row1 = row1;
        Row2 = row2;
        Row3 = row3;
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
                case 3:
                    Row3 = vector;
                    break;
                default:
                    throw new ArgumentOutOfRangeException(nameof(row));
            }
        }
    }

    public readonly Vector4f GetRow(int row) => row switch
    {
        0 => Row0,
        1 => Row1,
        2 => Row2,
        3 => Row3,
        _ => throw new ArgumentOutOfRangeException(nameof(row)),
    };

    public static Matrix4x4f Identity()
    {
        var result = new Matrix4x4f();
        for (var index = 0; index < 4; ++index)
        {
            result[index, index] = 1;
        }

        return result;
    }

    public readonly Vector4f TransformVector(Vector4f vector) =>
        new(vector[0] * Row0[0] + vector[1] * Row1[0] + vector[2] * Row2[0] + vector[3] * Row3[0],
            vector[0] * Row0[1] + vector[1] * Row1[1] + vector[2] * Row2[1] + vector[3] * Row3[1],
            vector[0] * Row0[2] + vector[1] * Row1[2] + vector[2] * Row2[2] + vector[3] * Row3[2],
            vector[0] * Row0[3] + vector[1] * Row1[3] + vector[2] * Row2[3] + vector[3] * Row3[3]);

    public static Matrix4x4f operator *(Matrix4x4f left, Matrix4x4f right) =>
        new(
            right.TransformVector(left.Row0), right.TransformVector(left.Row1),
            right.TransformVector(left.Row2), right.TransformVector(left.Row3));

    public readonly Matrix4x4f Transposed()
    {
        var result = new Matrix4x4f();
        for (var row = 0; row < 4; ++row)
        {
            for (var column = 0; column < 4; ++column)
            {
                result[column, row] = this[row, column];
            }
        }

        return result;
    }

    public readonly Matrix4x4f Inverse()
    {
        Span<double> work = stackalloc double[16];
        Span<double> inverse = stackalloc double[16];
        for (var row = 0; row < 4; ++row)
        {
            for (var column = 0; column < 4; ++column)
            {
                work[row * 4 + column] = this[row, column];
            }
        }

        MatrixOperations.Invert(work, inverse, 4);
        var result = new Matrix4x4f();
        for (var row = 0; row < 4; ++row)
        {
            for (var column = 0; column < 4; ++column)
            {
                result[row, column] = MatrixOperations.CheckedFloat(inverse[row * 4 + column]);
            }
        }

        return result;
    }

    public static Matrix4x4f AffineTransformation(Vector3f position, Vector3f scale, Quaternionf rotation)
    {
        var unit = rotation.Normalized();
        var x = unit.Imaginary.X;
        var y = unit.Imaginary.Y;
        var z = unit.Imaginary.Z;
        var w = unit.W;
        var xx = 2 * x * x;
        var yy = 2 * y * y;
        var zz = 2 * z * z;
        var xy = 2 * x * y;
        var xz = 2 * x * z;
        var yz = 2 * y * z;
        var wx = 2 * w * x;
        var wy = 2 * w * y;
        var wz = 2 * w * z;
        return new(
            new Vector4f((1 - yy - zz) * scale.X, (xy + wz) * scale.X, (xz - wy) * scale.X, 0),
            new Vector4f((xy - wz) * scale.Y, (1 - xx - zz) * scale.Y, (yz + wx) * scale.Y, 0),
            new Vector4f((xz + wy) * scale.Z, (yz - wx) * scale.Z, (1 - xx - yy) * scale.Z, 0),
            new Vector4f(position.X, position.Y, position.Z, 1));
    }

    public readonly Vector3f TransformPoint(Vector3f point)
    {
        var result = TransformVector(new Vector4f(point.X, point.Y, point.Z, 1));
        return new(result.X, result.Y, result.Z);
    }

    public readonly Vector3f TransformDirection(Vector3f direction)
    {
        var result = TransformVector(new Vector4f(direction.X, direction.Y, direction.Z, 0));
        return new(result.X, result.Y, result.Z);
    }

    public readonly bool NearlyEquals(Matrix4x4f other, float epsilon = 1e-5f) =>
        Row0.NearlyEquals(other.Row0, epsilon) &&
        Row1.NearlyEquals(other.Row1, epsilon) &&
        Row2.NearlyEquals(other.Row2, epsilon) &&
        Row3.NearlyEquals(other.Row3, epsilon);

    public readonly bool Equals(Matrix4x4f other) =>
        Row0 == other.Row0 &&
        Row1 == other.Row1 &&
        Row2 == other.Row2 &&
        Row3 == other.Row3;

    public override readonly bool Equals(object? obj) => obj is Matrix4x4f other && Equals(other);

    public override readonly int GetHashCode() => HashCode.Combine(Row0, Row1, Row2, Row3);

    public static bool operator ==(Matrix4x4f left, Matrix4x4f right) => left.Equals(right);

    public static bool operator !=(Matrix4x4f left, Matrix4x4f right) => !left.Equals(right);
}
