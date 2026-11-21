# Windows frame-throughput investigation

On 2026-11-21, the roughly 32 FPS reported after commit `7c9aa67` was reproduced on Windows with the 1280x720 black-clear/triangle/TextBlock-FPS scene. The selected hardware adapter was NVIDIA GeForce RTX 5060 Ti, not WARP. Removing the engine sleep eliminated the 32 FPS behavior without changing the shaders or drawing algorithm.

## Measurements

Each condition ran for about nine seconds in a visible window. Temporary CPU steady-clock instrumentation and D3D12 timestamp queries were used in both configurations. Debug retained the D3D12 validation layer. The first two approximately one-second reports were discarded; remaining reports were weighted by frame count. Numbers are application frame/presentation-call throughput, not physical display scanout rates.

| Condition | Configuration | Frame interval | Throughput |
| --- | --- | ---: | ---: |
| Existing 60 FPS sleep + Present(1,0) | Debug | 30.904 ms | 32.4 FPS |
| Remove engine sleep, retain Present(1,0) | Debug | 4.181 ms | 239.2 FPS |
| Present(0,0), without tearing flags | Debug | 4.175 ms | 239.5 FPS |
| Present(0,ALLOW_TEARING), matching creation/resize flags | Debug | 0.239 ms | 4,191.4 FPS |
| Same VSync-off settings | Release | 0.163 ms | 6,124.7 FPS |

A second capped run separately timed the sleep: steady samples spent approximately 30.4-30.5 ms inside sleep_until, while preceding active work was approximately 0.6 ms. A requested 16.67 ms frame deadline therefore did not produce a 16.67 ms frame. This establishes the added sleep as the dominant cause of the observed 32 FPS. OS sleep timing can overshoot with clock/scheduler granularity; the exact system timer resolution was not independently queried, and no system timer-resolution changes were made. See [Microsoft Sleep timing remarks](https://learn.microsoft.com/en-us/windows/win32/api/synchapi/nf-synchapi-sleep).

GPU timestamp queries bracketed clear/triangle work and the subsequent textured UI draws. Queries were resolved to a readback buffer and read only after the existing frame fence completed. Durations were converted with the graphics queue's timestamp frequency. With the capped original settings, clear/triangle averaged 0.009 ms and FPS UI 0.065 ms. Final VSync-off measurements were 0.006/0.040 ms in Debug and 0.006/0.051 ms in Release. These tiny-scene measurements establish that glyph/triangle rendering did not consume the missing approximately 30 ms; they are not general font-performance or complex-scene benchmarks. Numeric text can differ between conditions.

CPU timings also explain why a fence wait must not be reported as GPU rendering time. With only sleep removed, Present itself averaged 0.063 ms but the following WaitIdle occupied 3.877 ms, despite only about 0.076 ms of measured GPU draw work. With matching tearing flags those times became 0.078/0.047 ms in Debug. This isolates presentation-related queue waiting from actual drawing. The bootstrap still serializes each frame's allocator and resource lifetime with a fence; multi-frame CPU/GPU overlap remains future work.

## Final behavior and reproduction

Engine no longer sleeps or imposes a 60 FPS ceiling. Windows probes DXGI_FEATURE_PRESENT_ALLOW_TEARING. When supported, swapchain creation and ResizeBuffers both use DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING and Present uses sync interval zero plus DXGI_PRESENT_ALLOW_TEARING. Unsupported/failed feature queries retain zero flags and sync interval zero; compositor/driver limits can remain. This follows [Microsoft's windowed VSync-off contract](https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/variable-refresh-rate-displays). Tearing is now permitted on supported Windows displays. The engine uses windowed flip-discard presentation and does not enter exclusive fullscreen.

Minimized/zero-extent windows still wait for OS events; simulation and FPS timing reset on resume. CPU-use assertions now measure this suspended state, because uncapped visible rendering may legitimately use a full CPU core. At the time of this Windows investigation Vulkan still used FIFO and Metal still enabled layer display synchronization. A subsequent non-performance audit changed Vulkan to supported IMMEDIATE/MAILBOX/FIFO preference and Metal to displaySyncEnabled=NO; see Graphics.md. The Windows measurements above are unchanged.

To validate the final scene:

```powershell
./Scripts/BuildEditor.ps1 -Platform Windows -Configuration Debug -SmokeTest
./Scripts/BuildEditor.ps1 -Platform Windows -Configuration Release -SmokeTest
./Scripts/BuildEditor.ps1 -Platform Linux -Configuration Debug -SmokeTest
```

For a manual throughput check, use the same command with -Run instead of -SmokeTest, wait for startup/cache warmup, and read the FPS overlay at 1280x720. Throughput depends on GPU, driver, compositor, configuration and foreground activity. A fresh instrumented comparison can start from baseline 7c9aa67, vary only the sleep and DXGI settings above, and place GPU queries before clear, before the first textured draw, and after the final present-state barrier. [D3D12 timestamp semantics](https://learn.microsoft.com/en-us/windows/win32/direct3d12/timing) describe frequency conversion.

The temporary profiler was removed before final builds. Per-run logs, the instrumentation patch, source snapshots and the local nine-second launcher remain ignored beneath Artifacts/FpsInvestigation; no profiling/test switch was added to production entry points. The table includes profiler overhead and should not be treated as an exact maximum for the uninstrumented executable.

Final validation passed on 2026-11-21: uninstrumented Windows Debug/Release D3D12 and WSL Linux Debug software Vulkan visible-window smoke tests checked the black clear, transformed triangle, numeric FPS, three resizes, minimize/unmap CPU wait, restore, camera movement and normal close. The Windows debug layer reported no errors. Editing projects were regenerated. A subsequent macOS arm64 run passed the current scene in Debug/Release with Metal validation, plus native TextBlock/FontFace checks; it did not reproduce the Windows timing measurements. Unsupported-tearing hardware was not available for runtime validation of the Windows fallback branch.
