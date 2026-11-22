using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using libe;
using Xunit;
using Object = libe.Object;

namespace BuildTool.Tests;

public sealed class CoreScriptTests
{
    private sealed class TestObject : Object
    {
    }

    [Fact]
    public void ObjectProvidesReferenceIdentityAndAnExtensibleRoot()
    {
        var first = new TestObject();
        Object alias = first;
        var second = new TestObject();
        Assert.Same(first, alias);
        Assert.NotEqual(first, second);
        Assert.Equal(typeof(TestObject), alias.GetType());
        Assert.True(typeof(Object).IsAbstract);
        Assert.False(Object.Destroy(null));
        Assert.False(Object.Destroy(first));
        Assert.False(first.IsAlive);
        first.Dispose();
        first.Dispose();
        Assert.False(Object.Destroy(first));
    }

    private sealed class DisposalRecord
    {
        public int ExplicitCalls;
        public int FinalizerCalls;
        public int CleanupCount;
        public int FinalizerThread;
    }

    private sealed class DisposalProbe(DisposalRecord record) : Object
    {
        private bool m_isDisposed;

        protected override void Dispose(bool disposing)
        {
            if (disposing)
            {
                Interlocked.Increment(ref record.ExplicitCalls);
            }
            else
            {
                Interlocked.Increment(ref record.FinalizerCalls);
                Volatile.Write(ref record.FinalizerThread, Environment.CurrentManagedThreadId);
            }

            if (!m_isDisposed)
            {
                m_isDisposed = true;
                Interlocked.Increment(ref record.CleanupCount);
            }

            base.Dispose(disposing);
        }
    }

    [MethodImpl(MethodImplOptions.NoInlining)]
    private static WeakReference AbandonDisposalProbe(DisposalRecord record, bool dispose)
    {
        var value = new DisposalProbe(record);
        if (dispose)
        {
            value.Dispose();
            value.Dispose();
        }

        return new WeakReference(value);
    }

    [Theory]
    [InlineData(false)]
    [InlineData(true)]
    public void ObjectUsesVirtualDisposalAndSuppressesItsFinalizerAfterExplicitDispose(bool dispose)
    {
        var record = new DisposalRecord();
        var weak = AbandonDisposalProbe(record, dispose);
        GC.Collect();
        GC.WaitForPendingFinalizers();
        GC.Collect();

        Assert.False(weak.IsAlive);
        Assert.Equal(dispose ? 2 : 0, Volatile.Read(ref record.ExplicitCalls));
        Assert.Equal(dispose ? 0 : 1, Volatile.Read(ref record.FinalizerCalls));
        Assert.Equal(1, Volatile.Read(ref record.CleanupCount));
        if (!dispose)
        {
            Assert.NotEqual(Environment.CurrentManagedThreadId, Volatile.Read(ref record.FinalizerThread));
        }
    }

    [Fact]
    public void VectorsSupportArithmeticIndexingAndStableNorms()
    {
        var vector = new Vector3f(3, 4, 0);
        Assert.Equal(5, vector.Length());
        Assert.True(vector.Normalized().NearlyEquals(new Vector3f(0.6f, 0.8f, 0)));
        Assert.Equal(new Vector3f(0, 0, 1), Vector3f.Cross(new(1, 0, 0), new(0, 1, 0)));
        Assert.Equal(11, Vector2f.Dot(new(1, 2), new(3, 4)));
        Assert.Equal(new Vector4f(3), (new Vector4f(1) + new Vector4f(5)) / 2);
        vector[2] = 9;
        Assert.Equal(9, vector.Z);
        Assert.Throws<ArgumentOutOfRangeException>(() => vector[-1]);
        Assert.Throws<ArgumentOutOfRangeException>(() => vector[3] = 1);
        Assert.Throws<DivideByZeroException>(() => vector / 0);
        Assert.Throws<ArithmeticException>(() => Vector3f.Zero().Normalized());
        Assert.Throws<ArithmeticException>(() => new Vector2f(float.NaN, 1).Normalized());
        Assert.Throws<ArithmeticException>(() => new Vector4f(float.PositiveInfinity).Normalized());
        Assert.True(float.IsFinite(new Vector3f(1e30f, 0, 0).Length()));
        Assert.True(new Vector3f(1e-30f, 0, 0).Normalized().NearlyEquals(new(1, 0, 0)));
        Assert.True(new Vector3f(1e30f, 1e30f, 0).Normalized().NearlyEquals(new(MathF.Sqrt(0.5f), MathF.Sqrt(0.5f), 0)));
    }

    [Fact]
    public void QuaternionProductsApplyTheRightRotationFirst()
    {
        var x = Quaternionf.FromAxisAngle(new(1, 0, 0), 0.4f);
        var y = Quaternionf.FromAxisAngle(new(0, 1, 0), -0.7f);
        var point = new Vector3f(1, 2, 3);
        Assert.True((x * y).RotateVector(point).NearlyEquals(x.RotateVector(y.RotateVector(point))));
        var rotation = Quaternionf.FromAxisAngle(new(0, 0, 7), MathF.PI / 2);
        Assert.True(rotation.RotateVector(new(1, 0, 0)).NearlyEquals(new(0, 1, 0)));
        Assert.True(rotation.Inverse().RotateVector(rotation.RotateVector(point)).NearlyEquals(point));
        Assert.Equal(Quaternionf.Identity(), new Quaternionf());
        Assert.Throws<ArithmeticException>(() => default(Quaternionf).RotateVector(point));
        Assert.Throws<ArithmeticException>(() => Quaternionf.FromAxisAngle(default, 1));
        Assert.Throws<ArithmeticException>(() => Quaternionf.FromAxisAngle(new(1, 0, 0), float.NaN));
    }

    [Fact]
    public void TransformAndMatrixAgreeOnNonuniformScaleRotationAndTranslation()
    {
        var transform = new Transformf(new(4, 5, 6), Quaternionf.FromAxisAngle(new(0, 1, 0), 0.7f), new(2, 3, -4));
        var matrix = transform.GetMatrix();
        var point = new Vector3f(2, -3, 7);
        Assert.True(matrix.TransformPoint(point).NearlyEquals(transform.TransformPoint(point)));
        Assert.True(matrix.TransformDirection(point).NearlyEquals(transform.TransformVector(point)));
        Assert.True(transform.InverseTransformPoint(transform.TransformPoint(point)).NearlyEquals(point));
        Assert.True(matrix.Inverse().TransformPoint(matrix.TransformPoint(point)).NearlyEquals(point));
        Assert.True((matrix * matrix.Inverse()).NearlyEquals(Matrix4x4f.Identity()));
        Assert.Equal(matrix, matrix.Transposed().Transposed());
        Assert.Equal(Matrix4x4f.Identity(), Transformf.Identity().GetMatrix());
        Assert.Equal(Transformf.Identity(), new Transformf());
        Assert.Throws<ArithmeticException>(() => default(Transformf).GetMatrix());
        transform.Scale.X = 0;
        Assert.Throws<ArithmeticException>(() => transform.InverseTransformPoint(point));
        transform.Scale.X = float.PositiveInfinity;
        Assert.Throws<ArithmeticException>(() => transform.InverseTransformPoint(point));
    }

    [Fact]
    public void MatrixProductsApplyTheLeftTransformFirst()
    {
        var translate = Matrix4x4f.AffineTransformation(new(3, 4, 5), new(1), Quaternionf.Identity());
        var scale = Matrix4x4f.AffineTransformation(default, new(2, 3, 4), Quaternionf.Identity());
        var point = new Vector3f(1, 2, 3);
        Assert.True((translate * scale).TransformPoint(point).NearlyEquals(scale.TransformPoint(translate.TransformPoint(point))));
        Assert.False((translate * scale).NearlyEquals(scale * translate));
    }

    [Fact]
    public void SmallAndRectangularMatricesHaveConsistentAlgebra()
    {
        var two = new Matrix2x2f(new(0, 2), new(1, 3));
        Assert.True((two * two.Inverse()).NearlyEquals(Matrix2x2f.Identity()));
        Assert.Equal(new Vector2f(1, 5), two.TransformVector(new(1, 1)));
        var rectangle = new Matrix3x2f(new(1, 2), new(3, 4), new(5, 6));
        Assert.Equal(new Vector2f(9, 12), rectangle.TransformVector(new(1)));
        Assert.Equal(rectangle, rectangle * Matrix2x2f.Identity());
        var three = new Matrix3x3f(new(0, 2, 3), new(1, 4, 5), new(6, 7, 9));
        Assert.True((three * three.Inverse()).NearlyEquals(Matrix3x3f.Identity()));
        Assert.Equal(three, three.Transposed().Transposed());
        Assert.Throws<ArithmeticException>(() => default(Matrix3x3f).Inverse());
        two[0, 0] = float.NaN;
        Assert.Throws<ArithmeticException>(() => two.Inverse());
        var outOfRange = Matrix2x2f.Identity();
        outOfRange[0, 0] = float.Epsilon;
        Assert.Throws<ArithmeticException>(() => outOfRange.Inverse());
        Assert.Throws<ArgumentOutOfRangeException>(() => rectangle[3, 0]);
        Assert.Throws<ArgumentOutOfRangeException>(() => rectangle[0, 2] = 1);
    }

    [Fact]
    public void ValuesHaveExplicitPackedLayoutWithoutManagedReferences()
    {
        Layout<Vector2f>(8);
        Layout<Vector3f>(12);
        Layout<Vector4f>(16);
        Layout<Quaternionf>(16);
        Layout<Transformf>(40);
        Layout<Matrix2x2f>(16);
        Layout<Matrix3x2f>(24);
        Layout<Matrix3x3f>(36);
        Layout<Matrix4x4f>(64);
        Assert.Equal(8, Marshal.OffsetOf<Vector3f>(nameof(Vector3f.Z)).ToInt32());
        Assert.Equal(12, Marshal.OffsetOf<Quaternionf>(nameof(Quaternionf.W)).ToInt32());
        Assert.Equal(28, Marshal.OffsetOf<Transformf>(nameof(Transformf.Scale)).ToInt32());
        Assert.Equal(48, Marshal.OffsetOf<Matrix4x4f>(nameof(Matrix4x4f.Row3)).ToInt32());
    }

    private static void Layout<T>(int size) where T : struct
    {
        Assert.False(RuntimeHelpers.IsReferenceOrContainsReferences<T>());
        Assert.Equal(size, Unsafe.SizeOf<T>());
        Assert.Equal(size, Marshal.SizeOf<T>());
    }
}
