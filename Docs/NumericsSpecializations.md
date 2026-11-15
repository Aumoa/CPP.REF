# Float graphics-math specialization investigation

This page records the initial prototype investigation at commit `c7c3991`.
Those candidates were then promoted and improved in production. For the current
implementation, 2x target, memory-layout decision and final measured results,
see [NumericsOptimization.md](NumericsOptimization.md). The historical tables
below retain the old Generic baseline; the current packed CSV labels the live
API Production.

## Reproduction and validation

```powershell
./Scripts/BenchmarkNumerics.ps1 -Specializations -Count 16384 -Samples 11 -Seed 1729 -Disassemble
./Scripts/BenchmarkNumerics.ps1 -Specializations -Count 4096 -Samples 11 -Seed 2026
```

The normal benchmark mode remains available. Both modes build the same authored
C++ tool target through BuildTool. This mode reports one CSV row per operation,
dimension and backend: **Generic**, **Unrolled**, **SSE2**, **DirectXMath**.
`Unrolled` uses fixed C++ expressions for arithmetic/multiply and index-sequence
expansion for transpose. It may itself be auto-vectorized; it is not forced to
use scalar machine instructions. Tiny expansion/SIMD helpers are forced inline
in this MSVC experiment, while the timed batch entry functions stay noinline.

These experiments deliberately differ from the earlier padded-vector benchmark:

- Native Vector3/Matrix3x3 storage is exactly 12/36 bytes, and Vector4/Matrix4x4 is
  16/64 bytes. Matching SDK storage sizes are compile-time asserted. Both sides
  use native typed arrays with identical signed input values in [-4, 4].
- Input generation, conversions and allocations are outside timing. Scalar dot
  products write scalar float arrays; vector operations write packed vectors;
  matrix operations write packed matrices. Output packing is not added to the
  scalar dot workload. Each matrix operation handles one complete matrix.
- Each backend warms its input/output set and independently calibrates repeats
  for at least 20 ms per sample, capped at 2^20 repeats. Starting backend rotates
  between samples; median/min/max and repeat count are saved. Thread affinity
  is fixed to the first allowed logical CPU, as in the original comparison.
- All outputs are checked against an independent double-precision calculation,
  before timing and after every timed sample; checksums are consumed and printed.
  Checks, checksums, CSV output and setup are excluded from elapsed time.
  The tolerance is 1e-4 * max(1, abs(reference)). Compiler memory barriers separate
  repeated noinline calls. No performance threshold gates unit tests.
- A noinline guard-page probe places the last Vector3/Matrix3x3 immediately
  before PAGE_NOACCESS memory. Its runtime SIMD accesses and returned results
  are exercised separately from timing. All full-data checks and guard probes
  passed in both final runs.

The Vector4/Matrix4 arrays are not intentionally offset to force misalignment;
unaligned APIs are used, but actual heap bases can still be 16-byte aligned.
The measured workload is independent-element batch throughput, not single-call
dependency latency.

The default compiler/ISA/floating-point settings match the earlier benchmark:
MSVC Release `/O2`, `/fp:precise`, x64 SSE/SSE2 baseline, no AVX2 override,
no fast-math or LTCG. Results here should be compared within this mode, not
numerically mixed with the earlier padded-storage kernels.

## Final measurements

Local Intel Core i9-14900K, CPU mask 0x1, MSVC 19.52.37032/toolset 14.52.37025,
Windows SDK DirectXMath 3.20, 2026-11-15. Median ns per element for 16,384 elements,
11 samples, seed 1729; speedup compares the best experimental candidate to Generic:

| Operation and dimension | Generic ns | Unrolled ns | SSE2 ns | DirectXMath ns | Best candidate speedup |
| --- | ---: | ---: | ---: | ---: | --- |
| AddScale 3 | 1.421 | 0.550 | 0.745 | 0.587 | 2.58x Unrolled |
| Dot 3 | 0.456 | 0.429 | 0.630 | 0.630 | 1.06x Unrolled |
| Cross 3 | 0.779 | 0.760 | 0.807 | 0.869 | 1.02x Unrolled |
| MatrixVector 3 | 1.274 | 1.012 | 1.036 | 1.531 | 1.26x Unrolled |
| MatrixMultiply 3 | 6.883 | 5.056 | 4.778 | 4.081 | 1.44x SSE2 |
| Transpose 3 | 5.062 | 5.042 | 1.117 | 1.876 | 4.53x SSE2 |
| AddScale 4 | 4.368 | 0.460 | 0.507 | 0.515 | 9.50x Unrolled |
| Dot 4 | 0.606 | 0.615 | 0.578 | 0.471 | 1.05x SSE2 |
| MatrixVector 4 | 2.611 | 1.986 | 0.976 | 0.966 | 2.68x SSE2 |
| MatrixMultiply 4 | 12.350 | 9.083 | 3.632 | 3.120 | 3.40x SSE2 |
| Transpose 4 | 5.987 | 7.173 | 1.074 | 0.978 | 5.57x SSE2 |

Raw files under `Artifacts/Benchmarks/Numerics/`:

- `20261115-035824-319.csv` and `.asm.txt`: main measurement and disassembly.
- `20261115-035915-619.csv`: repeat with 4,096 elements and seed 2026.

The repeat supports the main opportunities: fixed expressions improve AddScale3
by 2.59x and AddScale4 by 9.70x; SSE2 improves 4x4 multiply by 3.97x, 4x4/vector
by 2.63x, 3x3 multiply by 1.51x, 3x3 transpose by 4.96x and 4x4 transpose by 6.92x.
Vector3 dot and cross still favor the generic/fixed-expression implementations;
Vector4 dot differences between our candidates are small and change with size.
This is one MSVC/x64 CPU experiment. Cache footprint, generated code, frequency
and contention affect the timings; it does not establish Linux/Clang/GCC,
ARM/NEON or graphics-frame performance.

## What is worth specializing

| Priority | Candidate | Reason and constraint |
| --- | --- | --- |
| First | float3/float4 component arithmetic | Fixed expressions eliminate small loops and can already produce packed instructions. Use this simple path before adding architecture-specific complexity everywhere. |
| First | float4x4 multiply and matrix/vector | Broadcast each left coefficient, multiply whole right rows and accumulate in registers. SSE2 approached SDK throughput without changing storage. |
| First | 3x3/4x4 transpose | Shuffle/unpack operations improved throughput. Index-sequence expansion alone did not reliably help. |
| Next | float3x3 multiply | Benefit is real but smaller; 12-byte rows require carefully planned loads/stores and unused lanes. |
| Keep simple initially | float3 dot/cross; float4 dot | No consistent win for our intrinsic candidates. Dot requires horizontal reduction and a scalar result; existing compiler output is already competitive. |
| Separate investigation | Normalize, quaternion rotation, inverse | Their validity/accuracy contracts and algorithm choices must be measured separately from arithmetic specialization. |

The SSE2 4x4 multiply keeps right-hand rows in registers, broadcasts left-hand
scalars and uses `_mm_mul_ps`/`_mm_add_ps`. Matrix/vector follows the same row-vector
linear-combination model. Transpose uses `_MM_TRANSPOSE4_PS`; the 3x3 path pads
register lanes and stores only XYZ. These techniques match the broad SIMD design
visible in [DirectXMath's primary matrix source](https://github.com/microsoft/DirectXMath/blob/main/Inc/DirectXMathMatrix.inl).

There were informative regressions during exploration: generic index-sequence
expansion left calls/temporary stack traffic in MSVC; forcing the small helpers
inline substantially improved the 4x4 intrinsic path. Explicit arithmetic
expressions worked better than some lambda-expanded forms. A single generalized
3-lane load/store helper also regressed transpose, so the final transpose uses a
different lane arrangement from multiply. These observations are reasons to
inspect generated code and measure each operation, not to force inline the
entire math library. The batch functions remain noinline to preserve timing.

### Packed storage and safe access

A standalone Vector3 cannot be read with a 16-byte load: its object is 12 bytes.
The candidate reads XY through an 8-byte memcpy and Z through a scalar load,
then assembles the register. No vector-type pointer punning is used.

Matrix3x3 multiply can use 16-byte object-representation copies for its first two
rows, because the extra lane belongs to the same complete 36-byte matrix. Its
last row is read as 12 bytes. The extra lanes cannot influence the stored XYZ
results. Result rows are stored in increasing order with overlapping in-object
copies; later rows replace the temporary overlapping lane and the last row writes
only 12 bytes. This relies on the asserted packed, trivially copyable layout and
private output storage; it must not be generalized to arbitrary row pointers or
in-place writes over inputs. Each multiply candidate returns an independent value.

The SDK 3x3 comparison loads XMFLOAT3X3 into a four-row XMMATRIX, calculates and
stores the relevant 3x3 result; that expansion has real costs.
[XMLoadFloat3x3 documents its padding](https://learn.microsoft.com/en-us/windows/win32/api/directxmath/nf-directxmath-xmloadfloat3x3).
A temporary four-lane computation type is useful without forcing all stored
Vector3 values to become 16 bytes or all Matrix3x3 values to become 64 bytes.

## Recommended production shape

1. Keep the public templates and storage API. Put measured float3/float4 and
   square float-matrix operations behind internal operation helpers; avoid
   duplicating the entire public class in every specialization.
2. Keep a generic implementation for arbitrary dimensions/scalars and constant
   evaluation. `if consteval` can select the portable path; runtime float paths
   can use fixed expressions or a selected ISA backend. Verify constexpr use,
   layout, self-aliasing and finite/non-finite semantics before adoption.
3. Select intrinsics by target compiler/architecture features, not the host OS:
   SSE2 for the current x64 baseline and separately implemented/validated NEON
   for ARM64. DirectXMath itself has [SSE/AVX/NEON backends](https://learn.microsoft.com/en-us/windows/win32/dxmath/directxmath-portal).
   Arm's [primary optimization guide](https://documentation-service.arm.com/static/67a384f0e80ab6345cace1af)
   describes four-float Neon register operations. No ARM path was tested here.
4. Treat AVX2/FMA, reciprocal estimates and fast-math as separate opt-in decisions.
   They can change CPU requirements or floating-point results. Intrinsics listed
   in [Microsoft's x64 reference](https://learn.microsoft.com/en-us/cpp/intrinsics/x64-amd64-intrinsics-list)
   have specific ISA requirements; a wider ISA is not an automatic improvement
   for one small stored vector. Batched SoA/AoSoA point/vector processing is a
   more promising separate experiment for wider registers.
5. Preserve robust normalization and exception behavior. Add explicit unit-vector
   or unit-quaternion operations only with clear preconditions. Code inspection
   also found redundant normalization in affine construction: it normalizes a
   quaternion and then calls normalizing rotation for each basis axis. Sharing a
   verified unit-rotation helper could remove repeated work without exposing an
   unchecked default API. This opportunity was not timed in this mode.
6. Investigate affine/rigid inverse, normal-matrix construction, quaternion product,
   cached TRS-to-matrix conversion and bulk transforms as distinct workloads.
   An orthonormal inverse can use transpose, but general scaled/sheared matrices
   cannot. Cofactor 3x3/4x4 inverse paths need conditioning/error-policy tests
   before replacing the generic pivoting algorithm. None of these additional
   cases has a measured speedup in this report.
