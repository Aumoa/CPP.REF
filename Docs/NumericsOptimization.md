# Numerics benchmarks and graphics math optimization

The requested stop condition was met for every measured workload on the tested
Windows x64 machine: **all median libe/DirectXMath time ratios were below 2.0**
in both final data sets. The largest ratio was 1.87 for rotating a unit input:
libe still normalizes it automatically, while that DirectXMath case trusts it.
With both sides normalizing, the rotation ratio was 0.99-1.02. No physical-limit
claim was needed to stop this optimization pass.

## Report maintenance and tracked files

This is the single current report for benchmark usage, methodology, production
results and optimization decisions. The tables below describe the measured
implementation, not the initial unoptimized baseline. Previous measurements and
prototype reports remain available in Git history.

Track the benchmark source, module/target definitions, execution script and this
summary report. Keep per-run CSVs, assembly dumps, binaries and other generated
outputs under ignored `Artifacts/`; they are local evidence, not required inputs
to reproduce the benchmark. When updating results, record the date, environment,
commands, scope and validation together, and replace superseded result tables.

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

Run from PowerShell 7 on Windows with the .NET SDK for BuildTool bootstrap,
Visual Studio C++ tools and Windows SDK. The script builds the authored
`NumericsBenchmark` target through BuildTool in Release. DirectXMath is the
header-only CPU library supplied by the SDK; no GPU or Direct3D device is needed,
and production Numerics has no DirectXMath dependency.

```powershell
./Scripts/BenchmarkNumerics.ps1 -Count 16384 -Samples 11 -Seed 1729
./Scripts/BenchmarkNumerics.ps1 -Extended -Count 16384 -Samples 11 -Seed 1729
./Scripts/BenchmarkNumerics.ps1 -Specializations -Count 16384 -Samples 11 -Seed 1729 -Disassemble
# Repeat the three modes with -Count 4096 -Seed 2026.
```

The default mode compares the original API workloads; `-Extended` adds lengths,
float4 normalization, quaternion product, affine construction and inverse/
determinant. `-Specializations` compares production, fixed-expression, explicit
SSE2 and DirectXMath kernels with packed storage. `-Extended` and
`-Specializations` are mutually exclusive. `-Samples` must be odd (3-101).

CSV output and optional `-Disassemble` dumps are saved under
`Artifacts/Benchmarks/Numerics/`. CSV lines beginning with `#` contain metadata,
validation and checksum output. Actual compiler arguments are recorded in
`Artifacts/Projects/NumericsBenchmark/Windows/x64/Release/compile_commands.json`.
The script preserves the root editing solution. To inspect the benchmark in
Visual Studio, generate target `NumericsBenchmark`; regenerate `EditorEngine`
to restore the editor solution.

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
sample. The mode-specific methods below describe the other kernel/storage
details. Larger active data sets and generated-code context explain
why the original and packed 4x4 multiply have different ns/op.

Exceptional inputs are deliberately **not** timed as equivalent to SDK fast math:
our robust norm and inverse fallback offer different validity/error/accuracy
behavior. Those paths have correctness checks, not a claim of a 2x speed bound.
ARM/NEON, double math, other CPUs/compilers and all possible dimensions are also
outside this measured performance claim. Preserving their generic implementation
is an extensibility contract, not evidence of identical performance.

## Original-mode method

- CPU-only, single thread, pinned to the first allowed logical processor to avoid
  moving between performance/efficiency cores during measurement. Pinning does
  not lock frequency, prevent preemption or isolate that core from other work.
- BuildTool Release: MSVC `/O2 /MD /DNDEBUG`, C++23, default `/fp:precise`, default
  x64 ISA, no LTCG, AVX2 override or fast-math. The executable reports the active
  DirectXMath ISA macros and SDK library version; SIMD-disabled builds are rejected.
- Fixed runtime seed; bounded, finite positive vector components in [0.25, 4],
  dense signed matrices in [-1.75, 2] and generated unit quaternions. Both backends
  get identical values, prepared outside timing in their native storage types.
- Each sample processes independent array elements, including loads/stores.
  Vector inputs/results use equal 16-byte records, including Vector3 cases
  (construct a 3D value from xyz). Matrices use equal 64-byte records, unaligned
  load/store APIs on the DirectXMath side. No casts between unrelated storage types.
  This intentionally isolates arithmetic from 12-byte versus 16-byte packing;
  it is not a measurement of Actor memory bandwidth or register-resident chains.
- Each backend warms its data, then calibrates its own repeat count to at least
  20 ms per sample (with a safety cap). Collection alternates backend order and
  reports median, minimum, maximum ns per array element, and repeat counts.
  One matrix operation means a whole 4x4 multiply, not one scalar product.
- Batch kernels are noinline, and compile-time memory barriers separate repeats.
  Every result component is checked before timing at abs/relative tolerance 1e-4;
  full output checksums are consumed and printed after timed samples. Setup,
  allocation, correctness checks, checksums and CSV output are outside timing.
  No speed threshold is used as a unit-test assertion.

Cases measure `a + b * 0.75`, dot product, normalization, quaternion vector rotation,
full homogeneous row-vector/matrix multiplication and dense 4x4 multiplication.
Two diagnostic cases intentionally bypass parts of the current abstraction:

- **AddScale4 unrolled diagnostic** spells out the four scalar expressions on
  the same Vector4 storage. It is a diagnostic kernel rather than a separate production API.
- **Normalize3 sqrt-dot diagnostic** uses `v / sqrt(dot(v,v))`, which lacks the
  production norm protection against extreme magnitudes.

**Normalize3 API** has different exceptional-input behavior: libe rejects zero or
non-finite normalization and uses a robust norm; DirectXMath's normal normalize
returns zero for zero length and NaNs for infinite length. Both rotation cases
use unit inputs: libe always normalizes in `RotateVector`; DirectXMath either
trusts unit input or calls `XMQuaternionNormalize` in **normalize both**. Even in
that case the norm algorithms/error policies differ outside these benign inputs.
The diagnostic rows prevent interpreting every speed difference as SIMD alone.

## Packed-mode method

- CSV backend labels are **Production**, **Unrolled**, **SSE2** and
  **DirectXMath**. Production calls the current public API; Unrolled uses fixed
  C++ expressions and may itself be auto-vectorized. It is not a forced scalar
  baseline. Prototype timings do not substitute for the production tables below.
- Vector3/4 and Matrix3x3/4x4 use matching native/SDK storage sizes of
  12/16/36/64 bytes, checked at compile time. Signed inputs are in [-4, 4].
  Dot products write scalar float arrays; vector/matrix results retain their
  packed types. Each matrix operation handles a complete matrix.
- Every backend independently warms and calibrates for at least 20 ms per sample,
  capped at 2^20 repeats. Starting backend rotates between samples. Setup,
  conversions, allocation, validation and checksums are outside timing.
- Independent double-precision references validate all outputs before timing and
  after every timed sample at tolerance `1e-4 * max(1, abs(reference))`.
  Compiler barriers separate repeated noinline batch calls. No timing threshold
  is a unit-test assertion.
- Separate noinline guard-page probes put Vector3/Matrix3x3 immediately before
  inaccessible memory and exercise runtime accesses and returned results.
- Unaligned APIs are used, but heap bases may naturally be 16-byte aligned;
  these arrays are not deliberately offset to force misalignment. The benchmark
  measures independent-element throughput, not dependency-chain latency.

## Retained investigation findings

The initial generic implementation sometimes left short scalar loops and
avoidable temporary traffic in MSVC output. Fixed expressions removed those
costs for common vector sizes. Broadcast/multiply/add and shuffle operations
helped matrix products and transposes; dot/cross candidates did not show a
consistent intrinsic advantage. These findings informed the production choices
above; the superseded timing tables are retained only in Git history.

Small-helper inlining and load/store arrangement mattered as much as choosing
intrinsics. Source-level unrolling alone did not reliably remove calls or stack
traffic. Inspect assembly and measure each workload before adopting a candidate.
Wider ISA requirements, reciprocal estimates and fast-math remain separate
policy choices; no ARM performance conclusion follows from these x64 results.

The SDK 3x3 path expands packed XMFLOAT3X3 into XMMATRIX and stores the relevant
3x3 result. That conversion cost is part of this comparison; internal four-lane
registers do not require padding every stored Vector3 or Matrix3x3.
See [XMLoadFloat3x3 storage behavior](https://learn.microsoft.com/en-us/windows/win32/api/directxmath/nf-directxmath-xmloadfloat3x3).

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

Local evidence for the recorded measurements (untracked files under
`Artifacts/Benchmarks/Numerics/`; a fresh checkout regenerates new filenames):

- `20261115-042748-162.csv`: original-16384.
- `20261115-042758-553.csv`: extended-16384.
- `20261115-042808-530.csv`: packed-16384.
- `20261115-042828-474.csv`: original-4096.
- `20261115-042838-900.csv`: extended-4096.
- `20261115-042848-600.csv`: packed-4096.

These final measurements meet the requested budget; further ABI/layout changes
or unchecked APIs are not justified by this pass. Future workloads can reopen
optimization with the same correctness/usability constraints.

## Primary references

- [DirectXMath conventions and baseline instruction requirements](https://learn.microsoft.com/en-us/windows/win32/dxmath/pg-xnamath-getting-started)
- [Optimizing DirectXMath, aligned and unaligned storage](https://learn.microsoft.com/en-us/windows/win32/dxmath/pg-xnamath-optimizing)
- [XMVector3Normalize behavior and robust normalization example](https://learn.microsoft.com/en-us/windows/win32/api/directxmath/nf-directxmath-xmvector3normalize)
- [DirectXMath source and supported intrinsic backends](https://github.com/microsoft/DirectXMath)
