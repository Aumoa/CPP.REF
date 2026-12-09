# Movement

`MovementComponent` is a reusable Component that applies a world-space
translation to its owning Actor. It requires a live attachment and changes the
Actor position through `Actor::TranslateWorld()`. The displacement is in world
space even when the Actor has rotated or scaled ancestors. A non-invertible
parent chain rejects the move without changing the Actor. Collision, physics,
velocity, gravity and movement replication are not implemented.
