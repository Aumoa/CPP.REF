# .NET native hosting headers

Unmodified `nethost.h`, `hostfxr.h` and `coreclr_delegates.h` from .NET 11.0.0 (`Microsoft.NETCore.App.Host.win-x64`, installed SDK host pack).
Source: https://github.com/dotnet/runtime/tree/v11.0.0/src/native/corehost
License: MIT; see LICENSE and the upstream header notices.

BuildTool copies the matching installed host pack's nethost shared library into the executable output. Hostfxr and Microsoft.NETCore.App remain installed-runtime dependencies; runtime binaries and caches are not vendored here. No NuGet restore or SDK command is used for target builds.
