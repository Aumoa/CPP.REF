# NVIDIA PhysX SDK

CPU sources and headers from NVIDIA PhysX SDK 5.9.1, tag
[`110.3-omni-and-physx-5.9.1`](https://github.com/NVIDIA-Omniverse/PhysX/tree/110.3-omni-and-physx-5.9.1/physx)
(`4f5f477`). See [LICENSE.md](LICENSE.md) for the Apache 2.0 license.
The GitHub source tarball SHA-256 is
`7e58606bf7caeca900a43e2dd4b90337d258b0bddfd9af0a7365f79967905837`.

The checked-in source lists come from the upstream CPU-only static CMake
configuration for Windows and Linux. They include the core simulation libraries
and their dependencies with CUDA, PVD and OmniPVD disabled. The upstream
PhysXCooking entry points expose the existing triangle mesh cooker to Physics. macOS uses the Unix
source list and the SDK's Apple platform branches. BuildTool compiles the listed
sources directly with each target's regular compiler. `SDK/include/PxConfig.h`
is the local counterpart of the upstream generated header. Compile definitions
are in the ThirdParty rules.

The Apple Silicon build selects the SDK's scalar math path. The vendored
changes restrict MXCSR operations to Intel Macs, disambiguate the temporary
allocator's integer overload, and add a distinct arm64 macOS binary platform
tag. libeEngine uses its own scene serialization format.
