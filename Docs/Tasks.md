# Native Tasks

Core provides eager, shared `Task<T>` values for work that may finish later.
`TaskScheduler` runs callables on a fixed set of worker threads.
`TaskCompletionSource<T>` supplies the same task interface for work completed
by an external event.

```cpp
#include "Threading/Tasks/TaskScheduler.h"

libe::Task<int> CountItems(libe::TaskScheduler& scheduler, int first, int second)
{
    const auto left = scheduler.Run([first]
    {
        return first * 2;
    });
    const auto right = scheduler.Run([second]
    {
        return second * 2;
    });

    const auto leftCount = co_await left;
    co_return leftCount + (co_await right);
}
```

- Coroutines begin on the calling thread. An already completed task continues
  on the awaiting thread. A task that suspends resumes on the completing
  thread. There is no implicit owner-thread dispatch. Return to the owning
  thread before accessing Scene, Actor, Widget, or managed bindings.
- Handles share one outcome. `T` is void or a copyable value. Independent
  observers may read results concurrently, so the value's copy operation must
  support concurrent reads. A suspended coroutine remains alive until its
  dependency completes, even if the caller releases its task handle. Values
  captured by reference must outlive their use. Other coroutine types that
  await a Task must keep their frame alive until it resumes and handle their
  own unhandled exceptions without letting them unwind through the scheduler.
- `Wait` waits for a terminal state. `GetResult` also returns a copy of the
  value, propagates the original error, or throws `TaskCanceledException`.
  Compose dependent work with `co_await` in a Task coroutine. Blocking
  a worker or a running continuation on unfinished work can deadlock the
  scheduler or its continuation queue.
- `TaskCompletionSource<T>` is a move-only producer. Multiple threads can
  compete to complete a live producer. The first successful publication wins.
  Result constructors used by the producer must not reenter the same task.
  Destroying a pending producer cancels its task. Producers and scheduled
  callables can signal cancellation explicitly. A `CancellationTokenSource`
  shares a cancellation request with copies of its token.
  `ThrowIfCancellationRequested()` lets an operation acknowledge it at a
  safe point. Cancellation does not abort a running callable or remove it
  from the work queue.
- Own the scheduler on a thread separate from its workers and keep it alive
  while callers submit work. Destruction drains already queued callables and
  joins their workers. A coroutine suspended on a separate event can outlive
  the scheduler, so manage that event and the coroutine's captures separately.

## C# bindings

HeaderTool exposes `Task<>` as `System.Threading.Tasks.Task` and wraps
supported value and Object results in `Task<T>`. A single by-value
`libe::CancellationToken` parameter maps to `System.Threading.CancellationToken`.
The trailing native default `= {}` maps to `= default`. These signatures
are supported on nonvirtual `LIBEFUNCTION()` instance methods.

```cpp
LIBEFUNCTION()
libe::Task<libe::SharedRef<SceneInstance>> LoadSceneAsync(
    libe::SharedPtr<Scene> scene, libe::CancellationToken cancellationToken = {});
```

```csharp
Task<SceneInstance> LoadSceneAsync(Scene? scene, CancellationToken cancellationToken = default);
```

An already completed task is read during the call without installing a native
completion observer. Immediate success uses `Task.FromResult`. Delayed
completion signals the [binding session](Bindings.md), which reads results
during owner-thread `NativeObjectRuntime.Collect()`. Multiple signals
coalesce. Hosts must keep pumping the session while operations are pending.
A blocking wait on that thread can prevent the CLR task from completing.
Work on a foreign thread may only produce thread-safe values and signal readiness.
Native code that owns or returns engine Objects must honor their owner-thread
lifetime rules, including when those objects live in coroutine captures.
A native method must retain any values it needs after the synchronous call.

The bridge reuses existing value converters, Object leases, and error tokens.
The CLR token callback only requests native cancellation. The CLR task
transitions to canceled when the native task acknowledges it, or when the
binding session closes while the task is pending. Shutdown unregisters CLR
callbacks and releases native binding leases. The native operation can
continue until it observes cancellation or finishes. A host that unloads
native code must keep it loaded until those operations drain.

CLR task continuations run asynchronously. C# code must still arrange to
resume on the binding owner thread before accessing engine Objects. Native
calls to async C# implementations remain future work.
