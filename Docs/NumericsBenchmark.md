# Numerics versus DirectXMath

Run from PowerShell 7 on Windows with the Visual Studio C++ tools and Windows SDK:

```powershell
./Scripts/BenchmarkNumerics.ps1 -Count 16384 -Samples 11 -Seed 1729 -Disassemble
./Scripts/BenchmarkNumerics.ps1 -Count 4096 -Samples 11 -Seed 2026
```

The script bootstraps BuildTool, builds the authored `NumericsBenchmark` target
in Release and runs its C++ console tool. No Direct3D device, GPU, separate
DirectXMath download, MSBuild native build or additional package is required:
DirectXMath is the header-only CPU math library from the installed Windows SDK.
It is a benchmark-only dependency; engine Numerics remains portable.

CSV output and optional dumpbin assembly are saved beneath
`Artifacts/Benchmarks/Numerics/`. CSV lines starting with `#` contain metadata
and correctness/checksum output; filter those before using a CSV reader.
`compile_commands.json` under `Artifacts/Projects/NumericsBenchmark/Windows/x64/Release/`
records actual compiler arguments. To inspect this tool in Visual Studio,
generate target `NumericsBenchmark`; regenerate `EditorEngine` to restore the
normal editor solution. Building the benchmark script preserves the root solution.

For packed Vector3/4 and Matrix3x3/4x4 specialization experiments, run
`./Scripts/BenchmarkNumerics.ps1 -Specializations -Samples 11 -Disassemble`.
The four-backend method, measurements and recommendations are documented in
[NumericsSpecializations.md](NumericsSpecializations.md). These kernels have
different storage/output contracts from the original comparison below.

The current production implementation and final results are in
[NumericsOptimization.md](NumericsOptimization.md). Add `-Extended` for float4
normalization, lengths, quaternion product, affine matrix construction and
3x3/4x4 inverse/determinant. Inverse/determinant inputs have +8 on the diagonal;
affine generation normalizes both rotations. `-Extended` and `-Specializations`
select separate modes. The historical original measurements below precede these
production optimizations.

## Method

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
  the same Vector4 storage. It does not change the production Vector class.
- **Normalize3 sqrt-dot diagnostic** uses `v / sqrt(dot(v,v))`, which lacks the
  production hypot-based protection against extreme magnitudes.

**Normalize3 API** has different exceptional-input behavior: libe rejects zero or
non-finite normalization and uses a robust norm; DirectXMath's normal normalize
returns zero for zero length and NaNs for infinite length. Both rotation cases
use unit inputs: libe always normalizes in `RotateVector`; DirectXMath either
trusts unit input or calls `XMQuaternionNormalize` in **normalize both**. Even in
that case the norm algorithms/error policies differ outside these benign inputs.
The diagnostic rows prevent interpreting every speed difference as SIMD alone.

## Observed results

Measured locally on 2026-11-15, Intel Core i9-14900K, logical CPU mask 0x1,
MSVC 19.52.37032 (toolset 14.52.37025), Windows SDK DirectXMath 3.20,
SSE/SSE2 baseline. 16,384 elements, 11 samples, seed 1729:

| Case | libe ns/op | DirectXMath ns/op | libe / DirectXMath time |
| --- | ---: | ---: | ---: |
| AddScale3 | 1.724 | 0.622 | 2.77 |
| AddScale4 | 4.496 | 0.594 | 7.57 |
| AddScale4 unrolled diagnostic | 0.611 | 0.596 | 1.03 |
| Dot3 | 0.843 | 0.885 | 0.95 |
| Normalize3 API | 7.756 | 1.267 | 6.12 |
| Normalize3 sqrt-dot diagnostic | 2.279 | 1.288 | 1.77 |
| Rotate unit input | 19.165 | 3.006 | 6.38 |
| Rotate normalize both | 19.324 | 5.334 | 3.62 |
| Matrix4 vector4 | 2.123 | 1.014 | 2.09 |
| Matrix4 multiply | 11.977 | 3.091 | 3.88 |

The repeat with 4,096 elements, 11 samples, seed 2026 gave the same broad pattern:
AddScale4 7.41x, unrolled diagnostic 1.01x, normalization API 6.11x, matrix multiply
4.29x; dot product remained close (0.94x). Raw local files were
`20261115-034207-975.csv` and `20261115-034245-433.csv` under the artifact directory.
All component comparisons passed in both runs. These are empirical results for
one compiler/CPU and workload; the ranges in CSV show scheduler/frequency noise,
and no conclusion about Android, ARM, macOS, Linux or GPU performance follows.

The dimension template parameter is compile-time, not a runtime variable length.
The generated assembly explains a more specific problem in the current code:
MSVC retained a scalar multiplication loop in Vector4 scaling, while the unrolled
Vector4 diagnostic and DirectXMath used packed `mulps`/`addps`. Matrix multiply
also retained scalar `mulss`/`addss` work, versus DirectXMath's packed arithmetic.
The measured loop was present and output-producing; it was not optimized away.
The dot product's similar throughput shows that intrinsics are not uniformly
faster. Hypot and repeated normalization account for additional API costs.

A sensible next optimization is a measured float3/float4/4x4 SIMD or compile-time
unrolled path while preserving generic scalar and constexpr fallbacks. Unit
quaternion operations can be distinct explicit APIs if callers can maintain that
invariant. This benchmark does not silently remove robust math behavior or
change engine storage alignment/ABI.

## Primary references

- [DirectXMath conventions and baseline instruction requirements](https://learn.microsoft.com/en-us/windows/win32/dxmath/pg-xnamath-getting-started)
- [Optimizing DirectXMath, aligned and unaligned storage](https://learn.microsoft.com/en-us/windows/win32/dxmath/pg-xnamath-optimizing)
- [XMVector3Normalize behavior and robust normalization example](https://learn.microsoft.com/en-us/windows/win32/api/directxmath/nf-directxmath-xmvector3normalize)
- [DirectXMath source and supported intrinsic backends](https://github.com/microsoft/DirectXMath)
