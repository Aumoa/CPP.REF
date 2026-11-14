# RHI device bootstrap

Engine owns one RhiDevice. Module rules select D3d12Rhi on Windows and VulkanRhi on Linux. The intended default for future non-Windows platforms is Vulkan; Android/macOS/iOS build and window backends are not implemented yet.

```text
EditorEngine -> Launch -> Engine -> Platform + selected OS backend
                           |
                           +-> Rhi + selected D3d12Rhi / VulkanRhi
```

Rhi exposes GraphicsApi, RhiDeviceInfo and RhiDevice through API-neutral headers. API types remain private to their backend. The common module implements state queries, while exactly one backend supplies construction, initialization, destruction and shutdown symbols. Selection happens at link time with no per-call virtual dispatch or runtime API switch. This is the initial device boundary; command lists, resources and render passes should be added alongside their real implementations instead of exposing placeholder methods now.

Initialize creates a device and one graphics queue, rejects double initialization, and commits state only after success. Local RAII state releases partial initialization on exceptions. Shutdown is idempotent, and a device can be initialized again afterward. GetInfo requires an initialized device and reports the API, UTF-8 adapter name and software-device flag. Initialization, shutdown and access are main-thread operations, not a concurrent device service. These infrastructure objects use native RAII independently of the future managed Object/bindings lifetime model.

Engine opens its window, initializes graphics, and closes the window if initialization fails. Explicit shutdown destroys graphics before the window. Member destruction also releases graphics before platform resources when execution unwinds through Launch's exception boundary.

## Backends and requirements

D3d12Rhi links Windows SDK d3d12.lib and dxgi.lib. It enables the D3D12 debug layer in Debug when installed, enumerates hardware adapters in DXGI high-performance order, and creates a feature-level 11_0 device and direct command queue. If no compatible hardware device can be created, it tries WARP and marks the adapter as software. Initialization failures retain HRESULT diagnostics. Feature level 11_0 is a bootstrap minimum, not a declaration of advanced rendering features.

VulkanRhi links the system Vulkan loader and needs modern Vulkan headers with portability-enumeration definitions, a Vulkan 1.1+ loader, and a Vulkan 1.1+ device with a graphics queue. On Ubuntu, install libvulkan-dev and an appropriate Vulkan driver, for example mesa-vulkan-drivers. No SDK path is committed. It prefers discrete GPUs, then integrated GPUs, other devices, and CPU devices. It creates an instance, selects a physical device/graphics queue family, and creates a logical device and queue. Errors include the failing operation and VkResult. Validation layers may be enabled externally through VK_INSTANCE_LAYERS; this bootstrap does not install or require them.

When advertised, VulkanRhi enables VK_KHR_portability_enumeration and its instance flag, and enables a selected device's mandatory VK_KHR_portability_subset extension. This prepares enumeration/device creation for portability drivers such as MoltenVK; Apple still requires actual platform/toolchain/dependency integration. It is not evidence of macOS/iOS support. See the [Khronos portability extension contract](https://docs.vulkan.org/refpages/latest/refpages/source/VK_KHR_portability_enumeration.html). Direct3D device/queue setup follows the [Microsoft initialization flow](https://learn.microsoft.com/en-us/windows/win32/direct3d12/creating-a-basic-direct3d-12-component).

## Validation and current limits

Scripts/BuildEditor.ps1 -Platform Windows|Linux -SmokeTest runs the actual editor, including graphics initialization and orderly destruction, and validates its window. WSL currently exposes Mesa llvmpipe, a CPU Vulkan device; a passing WSL check establishes initialization correctness, not GPU acceleration or rendering performance.

C# RhiTests verify platform-specific dependency graphs and system libraries, then compile/run a native lifecycle probe using the host compiler. The probe checks adapter information, the selected API, duplicate-initialization rejection, repeated shutdown, reinitialization, and automatic destruction. The host graphics test has Category=Graphics and requires a compatible device/software driver. Use dotnet test with --filter Category=Graphics to run it alone, or --filter Category!=Graphics when explicitly validating only non-graphics tests. A skipped graphics category is not a graphics pass.

This bootstrap does not create a surface, swapchain, command allocator/list, fence, resources, shaders, or renderer. A graphics-capable queue does not establish presentation support; that must be checked when a surface is created. No commands are submitted, so teardown has no in-flight GPU work; add synchronization with the submission path. The empty window remains event-driven and does not spin a render loop. Device-loss recovery, runtime adapter/API overrides, Vulkan-on-Windows selection, and native Apple/mobile support remain future work.
