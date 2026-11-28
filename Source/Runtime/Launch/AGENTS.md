# Launch

- Keep the reusable entry points, common loop and exception boundary independent of product and Editor modules. Select entry sources through `BuildContext.Platform` and `BuildContext.OutputKind`. Keep whole-archive linking for Launch so the static archive retains its entry points. Target entry-module ownership stays with the product. See the [platform bootstrap contract](../../../Docs/PlatformBootstrap.md).
- Read the [bindings contract](../../../Docs/Bindings.md) before changing managed startup or shutdown. Preserve the order of generated managed entry, Script startup and native loop. Collect queued leases on the owner thread and close the binding session before Engine shutdown.
