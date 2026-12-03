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
  callables can signal cancellation explicitly. Cancellation does not abort
  a running callable or remove it from the work queue.
- Own the scheduler on a thread separate from its workers and keep it alive
  while callers submit work. Destruction drains already queued callables and
  joins their workers. A coroutine suspended on a separate event can outlive
  the scheduler, so manage that event and the coroutine's captures separately.

## C# binding design

Both task types can share an asynchronous operation across the ABI. A future
binding would transfer an opaque operation handle and wire-format values.
For a native return, a managed `TaskCompletionSource<T>` turns native
completion into a CLR task. For a managed return, a managed async helper
observes the CLR task and signals a native completion source. The bridge
would reuse the existing converters for each supported result type. It must
handle completion both before and after subscription without losing a
notification or completing twice.

The current [binding session](Bindings.md) requires owner-thread access.
Worker signals should enqueue completion for that thread. The session must
detach pending callbacks and release both owners on shutdown. Faults should
use the existing owned exception tokens where session lifetime allows,
with cancellation as a separate outcome. Cancellation requests, if exposed,
need an explicit cooperative contract. Managed completions should run CLR
continuations asynchronously so user code cannot reenter the callback stack.
Task signature generation and the ABI bridge are future work.
