# Physics

- Keep the optional desktop backend and PhysX headers private to this module. Engine owns the running scene's simulation through `SceneSimulation`; never add a dependency from Engine to Physics.
- Advance runs on the scene owner thread. Keep engine callbacks outside the PhysX step and avoid reentering the scene's play or destruction lifecycle from the simulation backend.
- Keep reflected component fields as authored data. A running scene owns all PhysX actors and releases them before destroying the SDK scene. Reuse the reflected scene persistence and PIE cloning paths.
- Use the existing offscreen workspace test with `LIBE_TEST_PIE_PHYSICS=1` to validate Play, contact and Stop on desktop. The ordinary workspace test omits the Physics module so it can run without compiling the SDK.
- See [the runtime physics contract](../../../Docs/Physics.md).
