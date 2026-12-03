# Core

- Core owns the portable value Archive, BasicArchive template, binary serializer, immutable archive schemas and memory backends. Keep schema construction independent of object values and preserve ordinal traversal validation in optimized configurations. Follow [serialization](../../../Docs/Serialization.md) for wire order, UTF-16 ownership, input limits and borrowed buffer lifetimes. Keep Object/reference graph handling out of Core.

- Keep Core independent of CoreObject and reflection. Core owns the immutable UTF-16 String facility. Read the [String contract](../../../Docs/String.md) before changing storage, conversions or formatting.
- Build Core from `Core.Module.cs` through the [Core target](../../../Targets/Core.Target.json). Keep the evaluated module rules authoritative for source membership.
- Keep Tasks independent of the engine loop and C# bindings. Follow the [task contract](../../../Docs/Tasks.md) for completion, worker lifetime, and thread affinity.
- Keep `String::Format` on vendored {fmt} 11.2.0, compiled from `format.cc`. Preserve UTF-16 formatting through its public headers and keep `FMT_HEADER_ONLY` disabled. See the [build contract](../../../Docs/AgentGuides/Build.md#thirdparty-dependencies) when changing the dependency.
