namespace libe;

internal static class MatrixOperations
{
    internal static float CheckedFloat(double value)
    {
        var result = (float)value;
        if (!float.IsFinite(result))
        {
            throw new ArithmeticException("Matrix operation produced or received a non-finite value.");
        }

        return result;
    }

    internal static void Invert(Span<double> work, Span<double> result, int size)
    {
        result.Clear();
        for (var index = 0; index < size; ++index)
        {
            result[index * size + index] = 1;
        }

        foreach (var value in work)
        {
            if (!double.IsFinite(value))
            {
                throw new ArithmeticException("Cannot invert a non-finite matrix.");
            }
        }

        for (var column = 0; column < size; ++column)
        {
            var pivot = column;
            for (var row = column + 1; row < size; ++row)
            {
                if (Math.Abs(work[row * size + column]) > Math.Abs(work[pivot * size + column]))
                {
                    pivot = row;
                }
            }

            if (work[pivot * size + column] == 0)
            {
                throw new ArithmeticException("Cannot invert a singular matrix.");
            }

            for (var entry = 0; entry < size; ++entry)
            {
                (work[column * size + entry], work[pivot * size + entry]) =
                    (work[pivot * size + entry], work[column * size + entry]);
                (result[column * size + entry], result[pivot * size + entry]) =
                    (result[pivot * size + entry], result[column * size + entry]);
            }

            var divisor = work[column * size + column];
            for (var entry = 0; entry < size; ++entry)
            {
                work[column * size + entry] /= divisor;
                result[column * size + entry] /= divisor;
            }

            for (var row = 0; row < size; ++row)
            {
                if (row == column)
                {
                    continue;
                }

                var factor = work[row * size + column];
                for (var entry = 0; entry < size; ++entry)
                {
                    work[row * size + entry] -= work[column * size + entry] * factor;
                    result[row * size + entry] -= result[column * size + entry] * factor;
                }
            }
        }
    }
}
