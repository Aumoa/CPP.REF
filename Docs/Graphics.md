# RHI triangle rendering and swapchain bootstrap

RenderCore owns one RhiDevice and one RhiSwapchain. Its module rules select D3d12Rhi on Windows and VulkanRhi on Linux. Engine provides the diagnostic geometry and per-frame scene values to RenderCore; RenderCore owns the shaders and translates frame data into RHI commands. The intended default for future non-Windows platforms is Vulkan; Android/macOS/iOS build and window backends are not implemented yet.

```text
EditorEngine -> Launch -> Engine -> Platform + selected OS backend
                           |
                           +-> Rhi + selected D3d12Rhi / VulkanRhi
```

Rhi exposes GraphicsApi, RhiDeviceInfo and RhiDevice through API-neutral headers. API types remain private to their backend. The common module implements device state queries, while exactly one backend supplies device and swapchain lifecycle/presentation symbols. Selection happens at link time with no per-call virtual dispatch or runtime API switch. The current rendering boundary supports an immutable position/color vertex buffer, compiled shaders, one graphics pipeline and one triangle-list draw per frame. Resource creation and command recording remain backend-private; a general resource/command API is future work.

Initialize creates a device and one graphics queue, rejects double initialization, and commits state only after success. Local RAII state releases partial initialization on exceptions. Shutdown is idempotent, and a device can be initialized again afterward. GetInfo requires an initialized device and reports the API, UTF-8 adapter name and software-device flag. Initialization, shutdown and access are main-thread operations, not a concurrent device service. These infrastructure objects use native RAII independently of the future managed Object/bindings lifetime model.

Engine opens its window, obtains a borrowed WindowSurface through PlatformApplication, then initializes RenderCore with the window surface and diagnostic vertices. RenderCore initializes the window-backed device and swapchain. WindowSurface contains a window-system tag, opaque native handles and the current drawable extent; no Win32/Xlib header is exposed in RHI contracts. Zero extent suspends presentation. Initialization failure releases the swapchain/device and closes the window. Explicit shutdown and reverse member destruction release swapchain GPU resources before the device, surface and window.

Headless RhiDevice.Initialize remains available for lifecycle tests and tools. A headless or uninitialized device cannot create a presentation swapchain. Window-backed Vulkan initialization enables surface/swapchain extensions and selects a graphics queue that can also present to that surface; separate graphics/present queue families are not implemented in this bootstrap.

## Backends and requirements

D3d12Rhi links Windows SDK d3d12.lib and dxgi.lib. It enables the D3D12 debug layer in Debug when installed, enumerates hardware adapters in DXGI high-performance order, and creates a feature-level 11_0 device and direct command queue. If no compatible hardware device can be created, it tries WARP and marks the adapter as software. Initialization failures retain HRESULT diagnostics. Feature level 11_0 is a bootstrap minimum, not a declaration of advanced rendering features.

VulkanRhi links the system Vulkan loader and needs modern Vulkan headers with portability-enumeration definitions, a Vulkan 1.1+ loader, and a Vulkan 1.1+ device with a graphics queue. On Ubuntu, install libvulkan-dev and an appropriate Vulkan driver, for example mesa-vulkan-drivers. No SDK path is committed. It prefers discrete GPUs, then integrated GPUs, other devices, and CPU devices. It creates an instance, selects a physical device/graphics queue family, and creates a logical device and queue. Linux presentation additionally requires VK_KHR_surface, VK_KHR_xlib_surface, VK_KHR_swapchain and color-attachment usage on swapchain images. Errors include the failing operation and VkResult. Validation layers may be enabled externally through VK_INSTANCE_LAYERS; this bootstrap does not install or require them.

When advertised, VulkanRhi enables VK_KHR_portability_enumeration and its instance flag, and enables a selected device's mandatory VK_KHR_portability_subset extension. This prepares enumeration/device creation for portability drivers such as MoltenVK; Apple still requires actual platform/toolchain/dependency integration. It is not evidence of macOS/iOS support. See the [Khronos portability extension contract](https://docs.vulkan.org/refpages/latest/refpages/source/VK_KHR_portability_enumeration.html). Direct3D device/queue setup follows the [Microsoft initialization flow](https://learn.microsoft.com/en-us/windows/win32/direct3d12/creating-a-basic-direct3d-12-component).

## Triangle data and RHI contract

Engine provides three RhiVertex values (float3 Position followed by float3 Color),
compiled vertex/pixel shader spans and a TransformF-derived row-major matrix.
The backends contain no triangle coordinates or product-specific shader source.
RhiGraphicsDesc spans are copied/consumed during InitializeGraphics and need not
outlive that call. The swapchain owns its immutable GPU buffer/pipeline resources;
the device and window must outlive the swapchain. Duplicate graphics initialization,
invalid draw ranges and non-finite draw matrices are rejected. Shutdown resets
both presentation and graphics state and permits reinitialization.

This is deliberately a narrow bootstrap contract: one position/color layout,
triangle-list topology, no culling/depth/blending, one pipeline and one draw per
frame. It does not establish a final mesh, material or render-command abstraction.
The buffer is in D3D12 upload memory or coherent host-visible Vulkan memory.
The 64-byte row-major LocalToClip value is passed through D3D12 root constants
or Vulkan vertex-stage push constants. Engine combines its model transform with
Camera's View/Projection through a RenderView snapshot. The model Transform now
comes from the diagnostic Actor owned by Engine's Scene, resolved by ActorHandle.
The view comes from a separately selected Actor and CameraComponent handle. Its viewport supplies
both dynamic viewport and scissor; the whole target is cleared. See
[Camera.md](Camera.md) for coordinates, projection and snapshot contracts.
There is no continuously animated scene or depth buffer yet.

## Shader build

Authored HLSL lives in `Assets/Shaders/Triangle.hlsl`. Engine.Module.cs declares
ShaderDefinition entries (module-relative Source, EntryPoint, Profile, Name).
BuildTool accepts vertex/pixel Shader Model 6.0 profiles in this bootstrap and
compiles the selected modules' shaders before native translation units. Rules
still describe data only; they do not execute DXC. Generation shows the authored
shader once under the owning module's Shaders filter and includes the same
configuration-specific generated-header directory used for native compilation.

Install DXC for the build host; `LIBE_DXC` can name its executable explicitly.
Otherwise BuildTool searches PATH, then Windows SDK x64 bins on Windows. Linux
needs a DXC distribution built with SPIR-V support. DXC is required only when the
selected module closure declares shaders. Runtime execution needs no compiler or
source asset path: generated byte arrays are compiled into the executable.

Windows produces DXIL (`vs_6_0`/`ps_6_0`); Linux produces Vulkan 1.1 SPIR-V with
`-fvk-invert-y` on the vertex shader. This makes the same common NDC coordinates
appear with the same screen orientation under positive-height viewports. Both
use row-major matrix declarations and full-precision 32-bit shader values. The
vertex constant buffer maps to a Vulkan push-constant block under `__spirv__`.
D3D12 rendering now requires Shader Model 6.0 support in addition to the existing
device feature-level minimum.

Outputs and generated headers stay under
`Artifacts/Obj/<Target>/<Platform>/<Architecture>/<Configuration>/<Module>/Shaders/`.
They are ignored by Git. BuildTool tracks compiler-reported HLSL includes,
input/output content, source-directory membership, compiler identity and flags. DXC dependency lines preserve unescaped spaces and path characters through a dedicated parser.
DXC compilation and `-MD` dependency collection are separate calls because the
installed compilers' dependency mode does not emit object code. Shader actions
run with bounded parallelism and share the native `[N/M]` progress counter;
pending shader producers invalidate their module's native consumers and downstream
archive/link tasks before execution. Failed/cancelled shader work has no reusable
cache state. The existing output-partition lock serializes build/clean operations.

Debug uses `-Od`, Release `-O3`. Windows Debug embeds DXIL debug information;
SPIR-V Debug omits DXIL container/debug flags for compatibility with the installed
Linux DXC. The shader API has no permutations, reflection, include-directory
configuration, compute stages or separate runtime asset packaging yet.

## Presentation and synchronization

RhiSwapchain.DrawAndPresent takes an extent, RGBA clear color and RhiDrawCommand. ClearAndPresent remains available for a clear-only frame. The engine submits a diagnostic blue frame at widths >=1000 and cyan below 1000. The color change ensures that a resize test observes fresh output rather than an old image stretched by the compositor. This path contains real command submission, not a window background brush. It does not stand in for a future scene renderer or render graph.

D3d12Rhi creates a two-buffer RGBA8 flip-discard DXGI swapchain, an RTV heap, one direct command allocator/list, and a fence/event. It transitions PRESENT -> RENDER_TARGET, clears the current backbuffer, binds the graphics pipeline/vertex buffer and records DrawInstanced when requested, then transitions back to PRESENT and calls Present(1, 0). Fence waits serialize the one reusable command list and protect ResizeBuffers and teardown; this favors a simple correctness baseline over frames in flight. Device status and HRESULT failures are reported. GPU fence waits have a ten-second timeout. Minimized zero extents do not submit or resize.

VulkanRhi creates an Xlib surface during device selection, then a FIFO swapchain, command pool/buffer, acquire semaphore, submission fence, and one present-wait semaphore per swapchain image. It uses a Vulkan 1.1 render pass with a clear load operation, image views/framebuffers and vkCmdDraw when requested. Explicit transitions enter/leave COLOR_ATTACHMENT_OPTIMAL; the acquire wait and first transition both use COLOR_ATTACHMENT_OUTPUT. Framebuffers, views, render pass and the format-compatible pipeline are recreated together. Graphics and presentation use the same validated queue family. Per-image present semaphores are reused through reacquisition, not merely through the submission fence. Supported surface extent, format, image count, alpha mode and usage are queried. Resize, VK_ERROR_OUT_OF_DATE_KHR and VK_SUBOPTIMAL_KHR trigger recreation; zero extents defer it. Device-idle waits protect recreation/teardown. Surface/device loss is an explicit failure; recovery is future work.

The static editor is event-driven: it draws initially and after exposure, resize or restore, then waits for OS events. Pending events return immediately from WaitForEvents so resize/expose events cannot be consumed just before an indefinite wait. There is no continuously running simulation/render scheduler yet. Win32 background erasure is suppressed so GDI cannot paint over the swapchain.

## Validation and current limits

Scripts/BuildEditor.ps1 -Platform Windows|Linux -SmokeTest runs the real editor and reads displayed client-area pixels. Windows captures the composited desktop with the test window temporarily topmost; Linux reads the mapped X11 drawable. The probe checks five background locations, three barycentric RGB samples and the interpolated triangle center using an independent camera-projection reference, resizes three times across the diagnostic-color threshold, checks output after every resize, minimizes/restores on Windows or unmaps/remaps on X11, checks idle CPU and protocol-driven close/exit, and saves actual RGB PNG captures. This requires a visible desktop/WSLg session. Captures go to Artifacts/Tests/EditorSmokeTest/<Platform>/<Configuration>/. The optional second EditorSmokeTest argument overrides that capture directory.

C# ShaderBuildTests verify no-op builds, HLSL include content changes even with preserved timestamps, deleted generated headers, invalid output names and compiler failure/recovery. C# RhiTests verify platform graphs and compile/run a native host lifecycle probe, including rejection of swapchains on headless/uninitialized devices. The host graphics test has Category=Graphics and requires a compatible device/software driver. Use dotnet test with --filter Category=Graphics to run it alone, or --filter Category!=Graphics when explicitly validating only non-graphics tests. A skipped category is not a graphics pass.

For Vulkan synchronization validation after a Linux Debug script build, run inside WSL from the project root:

```sh
VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation \
VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT \
./Artifacts/Bin/Tools/EditorSmokeTest/Linux/x64/Debug/EditorSmokeTest \
  ./Artifacts/Bin/EditorEngine/Linux/x64/Debug/libe.EditorEngine/libe.EditorEngine \
  ./Artifacts/Tests/EditorSmokeTest/Linux/Validation
```

The validation layer must be installed. In Windows Debug, the available D3D12 debug layer is enabled and its info queue is checked for error/corruption messages after GPU completion. The probe drains both stdout and stderr and fails on validation errors/VUID diagnostics, in addition to pixel/process failures. The loader/layer must actually be available; an ordinary smoke pass is not proof that validation layers ran. WSL currently uses Mesa llvmpipe (CPU Vulkan), so these results establish presentation correctness rather than hardware acceleration/performance.

Validated on 2026-11-15:

- Windows x64 MSVC: Debug and Release visible triangle/background pixels, three
  resizes, suspend/restore, idle wait and clean close. Debug confirmed the D3D12
  debug layer was enabled; no error/corruption messages were reported.
- WSLg/Linux x64: Clang 20 Debug and GCC 15 Release passed the same window probes
  on Mesa llvmpipe. Vulkan validation plus synchronization validation passed;
  the loader log confirmed Khronos validation insertion. Generated Release
  vertex/pixel SPIR-V also passed `spirv-val --target-env vulkan1.1`.
- All 49 C# tests passed. Shader integration tests include a project root with
  spaces/non-ASCII characters and an include filename containing a space.
- Unchanged Windows and Linux Release builds reported zero pending tasks.

Windows and WSL/Linux are the implemented desktop paths. The available Mac SSH host was reachable, but the engine still lacks macOS platform/toolchain backends and MoltenVK was not found in the checked Homebrew locations; no Mac presentation pass is claimed. Mobile testing was outside scope.

Scene ownership, mesh/material systems, indexed draws, textures/descriptors, generalized resources/command APIs, render graphs, depth, blending, multiple windows, HDR, frame pipelining, device-loss recovery and native Apple/mobile integration remain future work. The current Vulkan path requires color-attachment swapchain images and one queue family supporting both graphics and present. Upload/host-visible vertex buffers are a bootstrap choice, not a large-mesh streaming design.

References: [Direct3D 12 swapchains](https://learn.microsoft.com/en-us/windows/win32/direct3d12/swap-chains), [Khronos present semaphore lifetime](https://docs.vulkan.org/guide/latest/swapchain_semaphore_reuse.html).
