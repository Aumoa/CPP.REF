# Movement and debug camera

`MovementComponent` is a reusable Component that applies a world-space
translation to its owning Actor. It requires a live attachment and changes the
Actor transform directly. Collision, physics, velocity, gravity and movement
replication are not implemented.

`DebugCameraMovementComponent` builds on it for the current bootstrap camera.
The Engine attaches it to the Actor that owns the existing CameraComponent and
feeds it the window keyboard state before Scene ticks. Controls are:

- W / S: forward / backward along the camera's local -Z / +Z.
- A / D: left / right along local X.
- Q / E: down / up along local Y.
- Arrow keys: yaw around world Y and pitch around local X.

Movement is 2 units per second and turning is 90 degrees per second. Diagonal
movement is normalized. Pitch is limited relative to the component's initial
orientation. The movement is not collision-aware and there is no mouse-look yet.
The component enables its Tick while nonzero input is present and disables it
when input stops, allowing the editor to return to the existing event wait.

The camera receives a routed `KeyboardState` derived from platform events.
GUI input capture can suppress camera input, and focus loss clears held keys.
See [Input.md](Input.md) for event, text and mouse support and current limits.
Input and Scene processing remain main-thread-only.

`MovementTests.cpp` checks movement units, diagonal normalization, yaw, idle
state, and detached use. EditorSmokeTest also sends a movement key to the actual
window, checks that presented pixels change, releases it, and verifies idle
waiting. Run `Scripts/BuildEditor.ps1 -Platform Windows -SmokeTest` or use
`-Platform Linux` for the corresponding graphical probe.
