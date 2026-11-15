# Production graphics math optimization

The requested stop condition was met for every measured workload on the tested
Windows x64 machine: **all median libe/DirectXMath time ratios were below 2.0**
in both final data sets. The largest ratio was 1.87 for rotating a unit input:
libe still normalizes it automatically, while that DirectXMath case trusts it.
With both sides normalizing, the rotation ratio was 0.99-1.02. No physical-limit
claim was needed to stop this optimization pass.

## Constraints and implementation

Preserve arbitrary floating-point scalars/dimensions, constexpr expressions and
straightforward game code. Specialization is allowed. Alignment/layout changes
are acceptable when normal C++ usage handles them naturally; caller-managed
packing/alignment protocols are outside the usability budget. These constraints
and the 2x target are recorded in AGENTS.md.

Production changes:

- Fixed expressions for returning and compound Vector3/4 arithmetic. Existing
  generic dimension/scalar templates remain the API; there are no duplicated
  public class specializations or required SIMD types at call sites.
- Internal target-feature-selected SSE2 paths for runtime float3x3/4x4 products,
  matrix/vector transforms, transposes, determinants and inverses. Scalar,
  double, arbitrary-size, rectangular and constexpr paths remain available.
- Normal-sized float3/4 normalization uses checked sqrt/dot/divide SIMD, with
  hypot fallback for underflow/overflow. Length has a checked sqrt/dot fast path.
  Zero/non-finite normalization still throws. No fast-math, flush-to-zero,
  reciprocal estimates or global AVX requirement was enabled. Floating-point
  rounding can differ by a few ulps; bitwise identity is not promised.
- Affine/TRS matrix construction normalizes rotation once and builds coefficients
  directly. Inverse transform no longer normalizes the quaternion twice.
- Fixed-size inverse uses shared 2x2 minors/cofactors and transposed adjugate rows.
  A max-entry condition proxy (limit 1024) and finite-output checks route sensitive,
  overflow/underflow or singular candidates through the existing pivoted inverse.
  The proxy is a heuristic, not a proof of a specified residual for every matrix.
  Singular/non-finite inputs keep their domain-error behavior.
- Fixed-size determinant uses cofactor arithmetic. Non-finite results trigger
  input validation so NaN/infinity input still throws; finite-input overflow
  follows ordinary floating-point behavior as before.

ARM and unsupported ISA targets retain the portable implementation. No runtime
DirectXMath dependency was introduced. Performance was measured on Windows x64;
Linux compilers were validated for correctness, not timed against DirectXMath.

## Memory layout and usability

**Our layout does affect SIMD**, including register packing, load/store count,
cache footprint, return values and embedding in other objects. This pass retains
Vector3/4 and Matrix3x3/4x4 at **12/16/36/64 bytes**, with their existing natural
scalar alignment. No special allocator, new call-site conversion or alignment
bookkeeping is required. Stack, std::vector, new and embedded members continue to
work through ordinary C++ usage.

A float4 alignas(16) experiment did not solve the transpose bottleneck. Assembly
showed temporary zero stores and later individual-lane extraction instead. The
final transpose constructs rows from register representations via safe bit_cast
for 4x4; its packed 3x3 path stores only valid components. Common normalization
also exposed MSVC byte-copy/store-forwarding overhead for a temporary Vector3;
component-based loads/stores removed it. These fixes reached the target without
changing alignment or inflating all stored 3-component values to four lanes.

All vector accesses stay within their objects. Matrix3x3 may use overlapping
in-object row copies for its first two rows, with a 12-byte final row, in private
output storage. This is not permission to overread a standalone Vector3 or the
last row. Existing guard-page probes now exercise production normalization,
products, transpose, inverse and determinant at a protected boundary.

## Reproduction and measurement scope

```powershell
./Scripts/BenchmarkNumerics.ps1 -Count 16384 -Samples 11 -Seed 1729
./Scripts/BenchmarkNumerics.ps1 -Extended -Count 16384 -Samples 11 -Seed 1729
./Scripts/BenchmarkNumerics.ps1 -Specializations -Count 16384 -Samples 11 -Seed 1729 -Disassemble
# Repeat the three modes with -Count 4096 -Seed 2026.
```

2026-11-15, Intel Core i9-14900K, CPU affinity mask 0x1, MSVC 19.52.37032/toolset
14.52.37025, Windows SDK DirectXMath 3.20, x64 SSE/SSE2. BuildTool Release `/O2`,
`/fp:precise`, no LTCG or fast-math. Setup/conversion/allocation/checksum are outside
timing; backend order alternates/rotates, repeat counts are calibrated and
median/min/max are recorded. Each median has 11 samples. These are independent
array-element batch throughput measurements, including loads/stores, not game
frame measurements or latency guarantees for every call.

The original and extended modes use finite bounded inputs and validate every
output against DirectXMath before timing. Extended inverse/determinant inputs
are copies of the dense random matrices with +8 on their diagonal, so they are
well-conditioned; 3x3 uses the upper-left block. SDK 3x3 operations load packed
XMFLOAT3X3 into XMMATRIX and store the relevant 3x3 result. Affine construction
normalizes on both sides. The packed mode additionally uses signed inputs,
scalar dot-result arrays and independent double references checked after every
sample. See NumericsBenchmark.md and NumericsSpecializations.md for the other
kernel/storage details. Larger active data sets and generated-code context explain
why the original and packed 4x4 multiply have different ns/op.

Exceptional inputs are deliberately **not** timed as equivalent to SDK fast math:
our robust norm and inverse fallback offer different validity/error/accuracy
behavior. Those paths have correctness checks, not a claim of a 2x speed bound.
ARM/NEON, double math, other CPUs/compilers and all possible dimensions are also
outside this measured performance claim. Preserving their generic implementation
is an extensibility contract, not evidence of identical performance.

## Original API comparison

Median ns/op, 16,384 elements; the final column shows the ratio range across both input sizes.

| Operation | libe ns | DirectXMath ns | libe / DirectXMath range |
| --- | ---: | ---: | ---: |
| AddScale3 | 0.673 | 0.618 | 1.09-1.15 |
| AddScale4 | 0.558 | 0.570 | 0.98-1.00 |
| AddScale4 unrolled diagnostic | 0.567 | 0.566 | 0.97-1.00 |
| Dot3 | 0.790 | 0.871 | 0.91-0.92 |
| Normalize3 API | 1.368 | 1.339 | 1.02-1.13 |
| Normalize3 sqrt-dot diagnostic | 1.646 | 1.201 | 1.33-1.37 |
| Rotate unit input | 5.285 | 2.824 | 1.85-1.87 |
| Rotate normalize both | 5.306 | 5.186 | 0.99-1.02 |
| Matrix4 vector4 | 0.982 | 0.955 | 1.01-1.03 |
| Matrix4 multiply | 4.375 | 2.904 | 1.43-1.51 |

## Extended API comparison

Median ns/op, 16,384 elements; the final column shows the ratio range across both input sizes.

| Operation | libe ns | DirectXMath ns | libe / DirectXMath range |
| --- | ---: | ---: | ---: |
| Normalize4 API | 1.057 | 1.294 | 0.80-0.82 |
| Length3 | 1.090 | 0.675 | 1.61-1.63 |
| Length4 | 1.051 | 0.681 | 1.54-1.55 |
| Quaternion multiply | 2.011 | 1.107 | 1.79-1.82 |
| Affine matrix normalized both | 9.446 | 8.365 | 1.12-1.13 |
| Matrix3 determinant | 1.510 | 2.495 | 0.60-0.65 |
| Matrix4 determinant | 2.454 | 1.854 | 1.28-1.32 |
| Matrix3 inverse | 6.942 | 8.258 | 0.82-0.84 |
| Matrix4 inverse | 9.723 | 7.762 | 1.25-1.25 |

## Packed storage comparison

Median ns/op, 16,384 elements; the final column shows the ratio range across both input sizes.

| Operation | libe ns | DirectXMath ns | libe / DirectXMath range |
| --- | ---: | ---: | ---: |
| AddScale 3 | 0.517 | 0.570 | 0.91-0.94 |
| Dot 3 | 0.414 | 0.587 | 0.69-0.71 |
| Cross 3 | 0.720 | 0.784 | 0.92-0.92 |
| MatrixVector 3 | 0.901 | 1.441 | 0.63-0.63 |
| MatrixMultiply 3 | 4.418 | 3.912 | 1.13-1.20 |
| Transpose 3 | 1.178 | 1.742 | 0.68-0.68 |
| AddScale 4 | 0.423 | 0.469 | 0.90-0.92 |
| Dot 4 | 0.634 | 0.457 | 1.23-1.39 |
| MatrixVector 4 | 1.023 | 0.887 | 1.15-1.15 |
| MatrixMultiply 4 | 3.154 | 2.912 | 1.02-1.08 |
| Transpose 4 | 1.158 | 1.036 | 0.93-1.12 |

## Validation

- 45 C# xUnit tests passed. Native spatial probes run in both MSVC Debug and Release.
- Randomized float3/4/seven-dimensional math and independent double matrix
  references; constexpr arithmetic/multiply/transpose; rectangular matrices;
  compound/self assignment and naturally embedded matrices.
- Zero, NaN, infinity, subnormal and large normalization; singular/duplicate-row
  inverse; Hilbert residual; extreme-size inverse; NaN/infinity at every matrix
  position. A failed initial Hilbert residual led to the condition-proxy fallback
  before the final tests and timings.
- Linux Clang 20 and GCC 15: SIMD and consistently forced-scalar builds passed.
  `LIBE_NUMERICS_FORCE_SCALAR` is a validation build define and must be applied
  consistently to all translation units to avoid differing inline definitions.
- GCC AddressSanitizer + UndefinedBehaviorSanitizer passed. Clang sanitizer could
  not link because its runtime libraries were not installed; GCC supplied this
  validation instead. No sanitizer package installation was necessary.
- Production and prototype guard-page tests passed in the packed benchmark.
- Windows editor Release build and Linux Engine dependency-closure build passed;
  the Windows editing solution was regenerated. No new GUI claim is made here.

Raw final CSVs under Artifacts/Benchmarks/Numerics:

- `20261115-042748-162.csv`: original-16384.
- `20261115-042758-553.csv`: extended-16384.
- `20261115-042808-530.csv`: packed-16384.
- `20261115-042828-474.csv`: original-4096.
- `20261115-042838-900.csv`: extended-4096.
- `20261115-042848-600.csv`: packed-4096.

These final measurements meet the requested budget; further ABI/layout changes
or unchecked APIs are not justified by this pass. Future workloads can reopen
optimization with the same correctness/usability constraints.
