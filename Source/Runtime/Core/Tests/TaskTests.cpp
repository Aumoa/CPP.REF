#include "Threading/Tasks/TaskScheduler.h"
#include <atomic>
#include <string_view>
#include <vector>

namespace
{
    using namespace libe;

    void Require(bool condition)
    {
        if (!condition)
        {
            throw std::runtime_error("Native task contract failed.");
        }
    }

    Task<int> Increment(Task<int> task)
    {
        co_return (co_await task) + 1;
    }

    Task<> Observe(Task<int> task, std::atomic<int>& sum)
    {
        sum.fetch_add(co_await task, std::memory_order_relaxed);
    }

    Task<> ObserveCancellation(Task<> task)
    {
        co_await task;
    }
}

int RunTaskTests()
{
    using namespace libe;

    TaskScheduler scheduler(2);
    auto worker = scheduler.Run([value = std::make_unique<int>(41)]
    {
        return *value;
    });
    Require(Increment(worker).GetResult() == 42 && worker.GetResult() == 41);

    TaskCompletionSource<int> source;
    auto chain = source.GetTask();
    for (int index = 0; index < 4096; ++index)
    {
        chain = Increment(chain);
    }
    std::atomic<int> sum = 0;
    auto observer = Observe(source.GetTask(), sum);
    Require(!chain.IsCompleted() && !observer.IsCompleted());

    auto first = scheduler.Run([&source]
    {
        return source.TrySetResult(3);
    });
    auto second = scheduler.Run([&source]
    {
        return source.TrySetResult(3);
    });
    Require(first.GetResult() != second.GetResult());
    observer.GetResult();
    Require(sum == 3 && chain.GetResult() == 4099);

    for (int index = 0; index < 128; ++index)
    {
        auto task = scheduler.Run([index]
        {
            return index;
        });
        Require(Increment(task).GetResult() == index + 1);
    }

    auto failed = Increment(scheduler.Run([]() -> int
    {
        throw std::logic_error("worker failure");
    }));
    failed.Wait();
    Require(failed.GetStatus() == TaskStatus::Faulted);
    try
    {
        failed.GetResult();
        Require(false);
    }
    catch (const std::logic_error& error)
    {
        Require(std::string_view(error.what()) == "worker failure");
    }

    auto canceled = []
    {
        TaskCompletionSource<> abandoned;
        return ObserveCancellation(abandoned.GetTask());
    }();
    Require(canceled.GetStatus() == TaskStatus::Canceled);
    try
    {
        canceled.GetResult();
        Require(false);
    }
    catch (const TaskCanceledException&)
    {
    }

    std::atomic<int> drained = 0;
    auto pending = [&drained]
    {
        TaskScheduler temporary(1);
        return temporary.Run([&drained]
        {
            ++drained;
        });
    }();
    Require(pending.GetStatus() == TaskStatus::Succeeded && drained == 1);
    return 0;
}

#if !defined(LIBE_TEST_SUITE)
int main()
{
    return RunTaskTests();
}
#endif
