# NetworkObjects

- Keep identity scoped to a server registry. Never send a local Object address, referencer, or connection credential as an object identifier. See [network object identity](../../../Docs/Networking.md#network-object-identity-and-authority).
- Preserve weak, owner-thread bindings and immediate logical invalidation. Keep the reverse index valid only while the corresponding weak reference exists. See [Object lifetime](../../../Docs/ObjectLifetime.md).
- Use the session event sender for server authorization. Client ownership flags describe the local view only. Exercise reassignment, disconnect and destruction in the shared `NativeRuntimeTests.DebugRuntimeContracts` probe.
