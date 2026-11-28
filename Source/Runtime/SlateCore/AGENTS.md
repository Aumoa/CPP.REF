# SlateCore

- Keep SlateCore independent of Engine. Widget and authored widget subclasses follow the CoreObject reflection contract. Create widgets with `MakeShared`. Panels strongly own ordered children through `SharedPtr`. `GetChild` and `GetParent` are borrowed views, and callers can retain live children with `AsRef`.
- `AddChild` takes and returns a `SharedRef<Widget>` for a detached live child. `RemoveChild` detaches it alive for reparenting. `ClearChildren`, parent destruction and direct `Object.Destroy` invalidate retained children and detach them before physical deletion.
- Keep destruction bookkeeping sealed in Widget and Panel. Reject cycles and mutations during cleanup. Pin Panels through reentrant destruction. Keep widget trees on their owning UI thread and unchanged during layout. Legacy stack parents are test-only compatibility cases. See the [SlateCore contract](../../../Docs/SlateCore.md) for lifetime and layout details.
