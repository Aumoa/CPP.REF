# Networking

- Keep socket ownership explicit and independent of Launch, Engine, scene state and game admission policy. See [UDP networking](../../../Docs/Networking.md) for the session lifecycle.
- Keep network byte order, header size, packet validation and payload limits consistent. Change the wire marker for incompatible framing changes. Reserve `ProtocolVersion` for the consuming application.
- Bound work and storage for untrusted traffic. Before extending a peer's lifetime or raising an event, check the sender, connection attempt, ID and allowed phase. Duplicate handshake messages must not repeat admission or connection events.
- Exercise packet loss and stale traffic through the loopback relay in `UdpSessionTests.cpp`. Advance session time with `Tick(now)` and use wall time only to bound waits for the OS. Run the shared `NativeRuntimeTests.DebugRuntimeContracts` probe.
