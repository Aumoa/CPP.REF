# RHI device and swapchain bootstrap

Engine owns one RhiDevice and one RhiSwapchain. Module rules select D3d12Rhi on Windows and VulkanRhi on Linux. The intended default for future non-Windows platforms is Vulkan; Android/macOS/iOS build and window backends are not implemented yet.

```text
EditorEngine -> Launch -> Engine -> Platform + selected OS backend
                           |
                           +-> Rhi + selected D3d12Rhi / VulkanRhi
```

Rhi exposes GraphicsApi, RhiDeviceInfo and RhiDevice through API-neutral headers. API types remain private to their backend. The common module implements device state queries, while exactly one backend supplies device and swapchain lifecycle/presentation symbols. Selection happens at link time with no per-call virtual dispatch or runtime API switch. This is the initial device boundary; command lists, resources and render passes should be added alongside their real implementations instead of exposing placeholder methods now.

Initialize creates a device and one graphics queue, rejects double initialization, and commits state only after success. Local RAII state releases partial initialization on exceptions. Shutdown is idempotent, and a device can be initialized again afterward. GetInfo requires an initialized device and reports the API, UTF-8 adapter name and software-device flag. Initialization, shutdown and access are main-thread operations, not a concurrent device service. These infrastructure objects use native RAII independently of the future managed Object/bindings lifetime model.

Engine opens its window, obtains a borrowed WindowSurface through PlatformApplication, then initializes a window-backed device and swapchain. WindowSurface contains a window-system tag, opaque native handles and the current drawable extent; no Win32/Xlib header is exposed in RHI contracts. Zero extent suspends presentation. Initialization failure releases the swapchain/device and closes the window. Explicit shutdown and reverse member destruction release swapchain GPU resources before the device, surface and window.

Headless RhiDevice.Initialize remains available for lifecycle tests and tools. A headless or uninitialized device cannot create a presentation swapchain. Window-backed Vulkan initialization enables surface/swapchain extensions and selects a graphics queue that can also present to that surface; separate graphics/present queue families are not implemented in this bootstrap.

## Backends and requirements

D3d12Rhi links Windows SDK d3d12.lib and dxgi.lib. It enables the D3D12 debug layer in Debug when installed, enumerates hardware adapters in DXGI high-performance order, and creates a feature-level 11_0 device and direct command queue. If no compatible hardware device can be created, it tries WARP and marks the adapter as software. Initialization failures retain HRESULT diagnostics. Feature level 11_0 is a bootstrap minimum, not a declaration of advanced rendering features.

VulkanRhi links the system Vulkan loader and needs modern Vulkan headers with portability-enumeration definitions, a Vulkan 1.1+ loader, and a Vulkan 1.1+ device with a graphics queue. On Ubuntu, install libvulkan-dev and an appropriate Vulkan driver, for example mesa-vulkan-drivers. No SDK path is committed. It prefers discrete GPUs, then integrated GPUs, other devices, and CPU devices. It creates an instance, selects a physical device/graphics queue family, and creates a logical device and queue. Linux presentation additionally requires VK_KHR_surface, VK_KHR_xlib_surface, VK_KHR_swapchain and transfer-destination usage on swapchain images. Errors include the failing operation and VkResult. Validation layers may be enabled externally through VK_INSTANCE_LAYERS; this bootstrap does not install or require them.

When advertised, VulkanRhi enables VK_KHR_portability_enumeration and its instance flag, and enables a selected device's mandatory VK_KHR_portability_subset extension. This prepares enumeration/device creation for portability drivers such as MoltenVK; Apple still requires actual platform/toolchain/dependency integration. It is not evidence of macOS/iOS support. See the [Khronos portability extension contract](https://docs.vulkan.org/refpages/latest/refpages/source/VK_KHR_portability_enumeration.html). Direct3D device/queue setup follows the [Microsoft initialization flow](https://learn.microsoft.com/en-us/windows/win32/direct3d12/creating-a-basic-direct3d-12-component).

## Presentation and synchronization

RhiSwapchain.ClearAndPresent is the explicit clear/present bootstrap path, taking an extent and RGBA color. The engine submits a diagnostic blue frame at widths >=1000 and cyan below 1000. The color change ensures that a resize test observes fresh output rather than an old image stretched by the compositor. This path contains real command submission, not a window background brush. It does not stand in for a future scene renderer or render graph.

D3d12Rhi creates a two-buffer RGBA8 flip-discard DXGI swapchain, an RTV heap, one direct command allocator/list, and a fence/event. It transitions PRESENT -> RENDER_TARGET, clears the current backbuffer, transitions back to PRESENT, and calls Present(1, 0). Fence waits serialize the one reusable command list and protect ResizeBuffers and teardown; this favors a simple correctness baseline over frames in flight. Device status and HRESULT failures are reported. GPU fence waits have a ten-second timeout. Minimized zero extents do not submit or resize.

VulkanRhi creates an Xlib surface during device selection, then a FIFO swapchain, command pool/buffer, acquire semaphore, submission fence, and one present-wait semaphore per swapchain image. It uses a transfer clear with explicit image layout transitions and an acquire wait at the same TRANSFER stage as the first transition. Graphics and presentation use the same validated queue family. Per-image present semaphores are reused through reacquisition, not merely through the submission fence. Supported surface extent, format, image count, alpha mode and usage are queried. Resize, VK_ERROR_OUT_OF_DATE_KHR and VK_SUBOPTIMAL_KHR trigger recreation; zero extents defer it. Device-idle waits protect recreation/teardown. Surface/device loss is an explicit failure; recovery is future work.

The static editor is event-driven: it draws initially and after exposure, resize or restore, then waits for OS events. Pending events return immediately from WaitForEvents so resize/expose events cannot be consumed just before an indefinite wait. There is no continuously running simulation/render scheduler yet. Win32 background erasure is suppressed so GDI cannot paint over the swapchain.

## Validation and current limits

Scripts/BuildEditor.ps1 -Platform Windows|Linux -SmokeTest runs the real editor and reads displayed client-area pixels. Windows captures the composited desktop with the test window temporarily topmost; Linux reads the mapped X11 drawable. The probe checks the expected color at nine client locations, resizes three times across the diagnostic-color threshold, checks output after every resize, minimizes/restores on Windows or unmaps/remaps on X11, checks idle CPU and protocol-driven close/exit, and saves actual RGB PNG captures. This requires a visible desktop/WSLg session. Captures go to Artifacts/Tests/EditorSmokeTest/<Platform>/<Configuration>/. The optional second EditorSmokeTest argument overrides that capture directory.

C# RhiTests verify platform graphs and compile/run a native host lifecycle probe, including rejection of swapchains on headless/uninitialized devices. The host graphics test has Category=Graphics and requires a compatible device/software driver. Use dotnet test with --filter Category=Graphics to run it alone, or --filter Category!=Graphics when explicitly validating only non-graphics tests. A skipped category is not a graphics pass.

For Vulkan synchronization validation after a Linux Debug script build, run inside WSL from the project root:

```sh
VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation \
VK_LAYER_ENABLES=VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT \
./Artifacts/Bin/Tools/EditorSmokeTest/Linux/x64/Debug/EditorSmokeTest \
  ./Artifacts/Bin/EditorEngine/Linux/x64/Debug/libe.EditorEngine/libe.EditorEngine \
  ./Artifacts/Tests/EditorSmokeTest/Linux/Validation
```

The validation layer must be installed. The probe drains both stdout and stderr and fails on validation errors/VUID diagnostics, in addition to pixel/process failures. The loader/layer must actually be available; an ordinary smoke pass is not proof that validation layers ran. WSL currently uses Mesa llvmpipe (CPU Vulkan), so these results establish presentation correctness rather than hardware acceleration/performance.

Windows and WSL/Linux are the implemented desktop paths. The available Mac SSH host was reachable, but the engine still lacks macOS platform/toolchain backends and MoltenVK was not found in the checked Homebrew locations; no Mac presentation pass is claimed. Mobile testing was outside scope.

Scene geometry, shaders, render passes/graphs, generalized resources/command APIs, multiple windows, HDR, frame pipelining, device-loss recovery and native Apple/mobile integration remain future work. The current Vulkan presentation path requires transfer-destination swapchain images and one queue family supporting both graphics and present.

References: [Direct3D 12 swapchains](https://learn.microsoft.com/en-us/windows/win32/direct3d12/swap-chains), [Khronos present semaphore lifetime](https://docs.vulkan.org/guide/latest/swapchain_semaphore_reuse.html).
