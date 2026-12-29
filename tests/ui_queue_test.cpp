/*
 * Copyright (C) Nemirtingas
 * This file is part of the overlay ui project
 *
 * The overlay ui project is free software; you can redistribute it
 * and/or modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 3 of the License, or (at your option) any later version.
 *
 * The overlay ui project is distributed in the hope that it will be
 * useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with the overlay ui project; if not, see
 * <http://www.gnu.org/licenses/>.
 */

#include <OverlayUi/Log.h>
#include <OverlayUi/UiQueue.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace OverlayUi;
using namespace std::chrono_literals;

namespace
{

std::atomic<int> g_Failures{0};

#define CHECK(condition)                                                                          \
    do                                                                                            \
    {                                                                                             \
        if (!(condition))                                                                         \
        {                                                                                         \
            std::fprintf(stderr, "  CHECK failed: %s (%s:%d)\n", #condition, __FILE__, __LINE__); \
            ++g_Failures;                                                                         \
        }                                                                                         \
    } while (0)

// One-shot event.
class Event_t
{
  public:
    void Set()
    {
        {
            std::lock_guard<std::mutex> lock(_Mutex);
            _IsSet = true;
        }
        _Condition.notify_all();
    }

    bool Wait(std::chrono::milliseconds timeout = 20s)
    {
        std::unique_lock<std::mutex> lock(_Mutex);
        return _Condition.wait_for(lock, timeout, [this]() { return _IsSet; });
    }

    bool IsSet()
    {
        std::lock_guard<std::mutex> lock(_Mutex);
        return _IsSet;
    }

  private:
    std::mutex _Mutex;
    std::condition_variable _Condition;
    bool _IsSet = false;
};

// Pumps the queue from the calling thread until the predicate is true.
template <typename Predicate>
bool PumpUntil(UiQueue_t &queue, Predicate predicate, std::chrono::milliseconds timeout = 20s)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!predicate())
    {
        if (std::chrono::steady_clock::now() > deadline)
            return false;

        queue.RunPending(1ms);
        if (!predicate())
            std::this_thread::sleep_for(1ms);
    }
    return true;
}

// Counts the live copies of itself: lets a test see when the captures of a handler are destroyed.
std::atomic<int> g_LiveTrackers{0};

class Tracker_t
{
  public:
    Tracker_t() { ++g_LiveTrackers; }
    Tracker_t(const Tracker_t &) { ++g_LiveTrackers; }
    ~Tracker_t() { --g_LiveTrackers; }
    Tracker_t &operator=(const Tracker_t &) = default;
};

void LogToString(LogLevel_e level, const char *message, void *userData)
{
    if (level == LogLevel_e::Error)
    {
        auto *messages = static_cast<std::vector<std::string> *>(userData);
        messages->push_back(message);
    }
}

// Error callback that records the messages (userData is a std::vector<std::string>).
void RecordError(const char *message, void *userData)
{
    static_cast<std::vector<std::string> *>(userData)->push_back(message);
}

// What happened to a family of tasks: lets a test check that Run() was called at most once and Destroy() exactly once.
struct TaskCounters_t
{
    std::atomic<int> Runs{0};
    std::atomic<int> Destroys{0};
};

// A task implemented the way a host does it: allocated with new, released by Destroy().
class CountingTask_t final : public IUiTask_t
{
  public:
    explicit CountingTask_t(TaskCounters_t &counters, std::function<void()> body = std::function<void()>())
        : _Counters(counters)
        , _Body(std::move(body))
    {
    }

    void Run() override
    {
        ++_Counters.Runs;
        if (_Body)
            _Body();
    }

    void Destroy() override
    {
        ++_Counters.Destroys;
        delete this;
    }

  private:
    ~CountingTask_t() = default;

    TaskCounters_t &_Counters;
    std::function<void()> _Body;
};

// ----- Ordering and throughput ---------------------------------------------------------------------------------------------------------

void FifoSingleSender()
{
    UiQueue_t queue;
    std::vector<int> order;

    for (int i = 0; i < 100; ++i)
        queue.Post([&order, i]() { order.push_back(i); });

    CHECK(order.empty()); // Post never runs the handler inline.
    CHECK(queue.RunPending(10s) == 100);
    CHECK(order.size() == 100);
    for (int i = 0; i < static_cast<int>(order.size()); ++i)
        CHECK(order[i] == i);
}

void ManySendersRunExactlyOnce()
{
    constexpr int kThreads   = 8;
    constexpr int kPerThread = 10000;
    constexpr int kTotal     = kThreads * kPerThread;
    const auto mainThread    = std::this_thread::get_id();

    UiQueue_t queue;
    std::vector<int> next(kThreads, 0); // Only touched by the handlers, which all run on this thread.
    std::vector<unsigned char> seen(kTotal, 0);
    int executed        = 0;
    int orderViolations = 0;
    int wrongThread     = 0;
    int duplicates      = 0;

    Event_t start;
    std::vector<std::thread> producers;
    for (int t = 0; t < kThreads; ++t)
    {
        producers.emplace_back(
            [&, t]()
            {
                start.Wait();
                for (int i = 0; i < kPerThread; ++i)
                {
                    queue.Post(
                        [&, t, i]()
                        {
                            if (std::this_thread::get_id() != mainThread || !queue.IsInUiThread())
                                ++wrongThread;
                            if (next[t] != i)
                                ++orderViolations;
                            next[t] = i + 1;
                            if (seen[t * kPerThread + i]++ != 0)
                                ++duplicates;
                            ++executed;
                        });
                }
            });
    }

    start.Set();
    const auto deadline = std::chrono::steady_clock::now() + 60s;
    while (executed < kTotal && std::chrono::steady_clock::now() < deadline)
        queue.RunPending(2ms);

    for (auto &producer : producers)
        producer.join();

    // The producers are done: whatever is left is served now.
    while (queue.RunPending(10s) != 0)
    {
    }

    CHECK(executed == kTotal);
    CHECK(orderViolations == 0);
    CHECK(wrongThread == 0);
    CHECK(duplicates == 0);
    for (int t = 0; t < kThreads; ++t)
        CHECK(next[t] == kPerThread);
    CHECK(queue.RunPending(1ms) == 0);
}

void RepostingHandlerCannotHoldThePump()
{
    UiQueue_t queue;
    int spins         = 0;
    bool markerRan    = false;
    bool keepSpinning = true;

    std::function<void()> spin;
    spin = [&]()
    {
        ++spins;
        if (keepSpinning)
            queue.Post(spin);
    };

    // Even with no budget at all, a pump runs exactly one handler: the spinner reposts itself behind the marker, so the marker is served by the next pump.
    queue.Post(spin);
    queue.Post([&]() { markerRan = true; });
    CHECK(queue.RunPending(0us) == 1);
    CHECK(spins == 1);
    CHECK(!markerRan);
    CHECK(queue.RunPending(0us) == 1);
    CHECK(markerRan);
    CHECK(spins == 1);

    // With a budget the pump comes back although the queue never becomes empty.
    const auto before = std::chrono::steady_clock::now();
    const size_t n    = queue.RunPending(2ms);
    CHECK(n >= 1);
    CHECK(std::chrono::steady_clock::now() - before < 10s);
    CHECK(static_cast<size_t>(spins) == 1 + n);

    keepSpinning = false;
    while (queue.RunPending(1s) != 0)
    {
    }
}

void PumpingThreadMayChange()
{
    // The pumping thread keeps running (it does not block) after its pump while another thread pumps: the render thread, the fallback pump and
    // Stop() take turns in a real host. Whoever holds the execution lock serves the whole queue, whichever thread served it before.
    UiQueue_t queue;
    int executed = 0;
    std::atomic<bool> firstPumped{false};
    std::atomic<bool> finish{false};

    queue.Post([&]() { ++executed; });
    std::thread first(
        [&]()
        {
            queue.RunPending(1s);
            firstPumped = true;
            while (!finish.load())
                std::this_thread::yield();
        });
    while (!firstPumped.load())
        std::this_thread::yield();
    CHECK(executed == 1);

    for (int round = 0; round < 3; ++round)
    {
        queue.Post([&]() { ++executed; });
        CHECK(queue.RunPending(1s) == 1);
        CHECK(queue.RunPendingIfIdle(0ms) == 0);
    }
    CHECK(executed == 4);

    finish = true;
    first.join();
}

void ResumesAfterTheQueueRanDry()
{
    UiQueue_t queue;
    int executed = 0;

    CHECK(queue.RunPending(1ms) == 0); // Nothing to do.
    for (int round = 0; round < 3; ++round)
    {
        queue.Post([&]() { ++executed; });
        CHECK(queue.RunPending(1ms) == 1);
        CHECK(queue.RunPending(1ms) == 0);
    }
    CHECK(executed == 3);

    // Same with a timer outstanding.
    bool timerRan       = false;
    TimerHandle_t timer = queue.PostDelayed(10s, [&]() { timerRan = true; });
    CHECK(queue.RunPending(1ms) == 0);
    queue.Post([&]() { ++executed; });
    CHECK(queue.RunPending(1ms) == 1);
    CHECK(executed == 4);
    CHECK(timer.Cancel());
    CHECK(!timerRan);
}

// ----- Timers ----------------------------------------------------------------------------------------------------------------------

void TimersRunOnlyWhenDueAndPumped()
{
    UiQueue_t queue;
    const auto start = std::chrono::steady_clock::now();

    bool ran = false;
    std::chrono::steady_clock::time_point ranAt;
    bool inQueue = false;
    queue.PostDelayed(
        40ms,
        [&]()
        {
            ran     = true;
            ranAt   = std::chrono::steady_clock::now();
            inQueue = queue.IsInUiThread();
        });

    // The deadline alone does nothing: without a pump the handler does not run.
    std::this_thread::sleep_for(100ms);
    CHECK(!ran);
    CHECK(PumpUntil(queue, [&]() { return ran; }));
    CHECK(ranAt - start >= 40ms);
    CHECK(inQueue);

    // Timers come out in deadline order.
    std::vector<int> order;
    queue.PostDelayed(60ms, [&]() { order.push_back(2); });
    queue.PostDelayed(20ms, [&]() { order.push_back(1); });
    CHECK(PumpUntil(queue, [&]() { return order.size() == 2; }));
    CHECK(order.size() == 2 && order[0] == 1 && order[1] == 2);

    // A negative delay is due immediately.
    bool immediate = false;
    queue.PostDelayed(-5ms, [&]() { immediate = true; });
    CHECK(PumpUntil(queue, [&]() { return immediate; }));
}

void TimersCancel()
{
    UiQueue_t queue;
    bool ran = false;

    // Cancelled before the deadline.
    TimerHandle_t pending = queue.PostDelayed(10s, [&]() { ran = true; });
    CHECK(pending.Cancel());
    CHECK(!pending.Cancel());
    queue.RunPending(1ms);
    CHECK(!ran);

    // Cancelled from another thread.
    TimerHandle_t other = queue.PostDelayed(10s, [&]() { ran = true; });
    bool cancelled      = false;
    std::thread([&]() { cancelled = other.Cancel(); }).join();
    CHECK(cancelled);
    CHECK(!ran);

    // Cancelled after the deadline but before any pump ran it: it must not run.
    TimerHandle_t expired = queue.PostDelayed(1ms, [&]() { ran = true; });
    std::this_thread::sleep_for(50ms);
    CHECK(expired.Cancel());
    for (int i = 0; i < 20; ++i)
    {
        queue.RunPending(1ms);
        std::this_thread::sleep_for(1ms);
    }
    CHECK(!ran);

    // Cancelling a timer that already ran does nothing.
    int runs           = 0;
    TimerHandle_t done = queue.PostDelayed(1ms, [&]() { ++runs; });
    CHECK(PumpUntil(queue, [&]() { return runs == 1; }));
    CHECK(!done.Cancel());
    CHECK(runs == 1);

    // An empty handle is harmless.
    CHECK(!TimerHandle_t().Cancel());
}

void TimerHandleOutlivesQueue()
{
    TimerHandle_t handle;
    {
        UiQueue_t queue;
        handle = queue.PostDelayed(10s, []() {});
    }
    CHECK(!handle.Cancel());
}

// ----- Invoke ----------------------------------------------------------------------------------------------------------------------

void InvokeInlineFromTheQueue()
{
    UiQueue_t queue;
    std::optional<int> value;
    bool voidResult = false;
    int voidRuns    = 0;
    std::optional<std::string> text;
    std::optional<std::unique_ptr<int>> moveOnly;

    // A zero timeout proves that nothing is posted nor waited for.
    queue.Post(
        [&]()
        {
            value      = queue.Invoke([]() { return 42; }, 0ms);
            voidResult = queue.Invoke([&]() { ++voidRuns; }, 0ms);
            text       = queue.Invoke([]() { return std::string("hello"); }, 0ms);
            moveOnly   = queue.Invoke([]() { return std::make_unique<int>(7); }, 0ms);
        });
    CHECK(queue.RunPending(1s) == 1);
    CHECK(value.has_value() && *value == 42);
    CHECK(voidResult && voidRuns == 1);
    CHECK(text.has_value() && *text == "hello");
    CHECK(moveOnly.has_value() && *moveOnly != nullptr && **moveOnly == 7);

    // Also inside a frame.
    {
        auto frame = queue.EnterFrame();
        auto r     = queue.Invoke([]() { return 5; }, 0ms);
        CHECK(r.has_value() && *r == 5);
    }
}

void InvokeFromAnotherThread()
{
    UiQueue_t queue;
    const auto mainThread = std::this_thread::get_id();

    std::optional<int> value;
    bool voidResult      = false;
    int voidRuns         = 0;
    bool ranInMainThread = false;
    std::atomic<bool> done{false};

    std::thread caller(
        [&]()
        {
            value = queue.Invoke(
                [&]()
                {
                    ranInMainThread = std::this_thread::get_id() == mainThread && queue.IsInUiThread();
                    return 7;
                },
                20s);
            voidResult = queue.Invoke([&]() { ++voidRuns; }, 20s);
            done       = true;
        });

    CHECK(PumpUntil(queue, [&]() { return done.load(); }));
    caller.join();
    CHECK(value.has_value() && *value == 7);
    CHECK(ranInMainThread);
    CHECK(voidResult && voidRuns == 1);
}

void InvokeTimeout()
{
    UiQueue_t queue;
    bool ran = false;

    // Nobody pumps: the call gives up and returns an empty result.
    const auto before = std::chrono::steady_clock::now();
    auto r            = queue.Invoke(
        [&]()
        {
            ran = true;
            return 1;
        },
        50ms);
    CHECK(!r.has_value());
    CHECK(std::chrono::steady_clock::now() - before >= 45ms);
    bool voidResult = queue.Invoke([&]() { ran = true; }, 10ms);
    CHECK(!voidResult);

    // The abandoned requests are skipped, so they cannot touch the caller's state later.
    while (queue.RunPending(1s) != 0)
    {
    }
    CHECK(!ran);
}

void InvokeTimeoutWhileRunning()
{
    UiQueue_t queue;
    Event_t started;
    Event_t release;
    std::atomic<bool> finished{false};
    std::atomic<bool> invokeReturned{false};
    bool hadResult = true;

    std::thread caller(
        [&]()
        {
            auto r = queue.Invoke(
                [&]()
                {
                    started.Set();
                    release.Wait();
                    finished = true;
                    return 1;
                },
                100ms);
            hadResult      = r.has_value();
            invokeReturned = true;
            release.Set(); // The callable is still running and ends after Invoke has returned: its result is dropped.
        });

    CHECK(PumpUntil(queue, [&]() { return invokeReturned.load() && finished.load(); }));
    caller.join();
    CHECK(started.IsSet());
    CHECK(!hadResult);
}

void InvokeExceptionIsRouted()
{
    UiQueue_t queue;
    std::vector<std::string> errors;
    queue.SetErrorCallback(&RecordError, &errors);

    // From another thread.
    std::atomic<bool> done{false};
    bool hadResult = true;
    std::thread caller(
        [&]()
        {
            auto r    = queue.Invoke([]() -> int { throw std::runtime_error("remote"); }, 20s);
            hadResult = r.has_value();
            done      = true;
        });
    CHECK(PumpUntil(queue, [&]() { return done.load(); }));
    caller.join();
    CHECK(!hadResult);
    CHECK(errors.size() == 1 && errors[0] == "remote");

    // From inside the queue.
    bool inlineHadResult = true;
    queue.Post([&]() { inlineHadResult = queue.Invoke([]() -> bool { throw std::runtime_error("inline"); }, 0ms).has_value(); });
    CHECK(queue.RunPending(1s) == 1);
    CHECK(!inlineHadResult);
    CHECK(errors.size() == 2 && errors[1] == "inline");
}

// ----- Exceptions ------------------------------------------------------------------------------------------------------------------

void ExceptionsGoToTheErrorHandler()
{
    UiQueue_t queue;
    std::vector<std::string> errors;
    int ran = 0;

    queue.SetErrorCallback(&RecordError, &errors);

    queue.Post([&]() { ++ran; });
    queue.Post([]() { throw std::runtime_error("boom"); });
    queue.Post([]() { throw 5; });
    queue.Post([&]() { ++ran; });

    size_t n = 0;
    try
    {
        n = queue.RunPending(1s);
    }
    catch (...)
    {
        CHECK(false); // Nothing may reach the caller of RunPending.
    }
    CHECK(n == 4);
    CHECK(ran == 2);
    CHECK(errors.size() == 2 && errors[0] == "boom" && errors[1] == "unknown exception");

    // A failing error callback does not break the queue either.
    queue.SetErrorCallback([](const char *, void *) { throw std::logic_error("callback failure"); }, nullptr);
    queue.Post([]() { throw std::runtime_error("again"); });
    queue.Post([&]() { ++ran; });
    CHECK(queue.RunPending(1s) == 2);
    CHECK(ran == 3);

    // A delayed task and a Dispatch inside the queue are routed the same way.
    errors.clear();
    queue.SetErrorCallback(&RecordError, &errors);
    queue.PostDelayed(1ms, []() { throw std::runtime_error("timer"); });
    CHECK(PumpUntil(queue, [&]() { return errors.size() == 1; }));
    queue.Post([&]() { queue.Dispatch([]() { throw std::runtime_error("dispatch"); }); });
    CHECK(queue.RunPending(1s) == 1);
    CHECK(errors.size() == 2 && errors[0] == "timer" && errors[1] == "dispatch");

    // ReportError delivers a message as if a task had failed, from any thread.
    queue.ReportError("direct");
    std::thread([&]() { queue.ReportError("from a thread"); }).join();
    CHECK(errors.size() == 4 && errors[2] == "direct" && errors[3] == "from a thread");
}

void ExceptionsAreLoggedWithoutErrorHandler()
{
    std::vector<std::string> messages;
    SetLogCallback(&LogToString, &messages);

    {
        UiQueue_t queue;
        queue.Post([]() { throw std::runtime_error("unhandled boom"); });
        queue.Post([]() { throw 1; });
        CHECK(queue.RunPending(1s) == 2);
    }
    SetLogCallback(nullptr, nullptr);

    CHECK(messages.size() == 2);
    CHECK(messages.size() >= 1 && messages[0].find("unhandled boom") != std::string::npos);
    CHECK(messages.size() >= 2 && messages[1].find("unknown exception") != std::string::npos);
}

// ----- Threads ---------------------------------------------------------------------------------------------------------------------

void IsInUiThreadFollowsTheExecutionLock()
{
    UiQueue_t queue;
    CHECK(!queue.IsInUiThread());

    bool inHandler       = false;
    bool otherThreadSees = true;
    queue.Post(
        [&]()
        {
            queue.AssertInUiThread();
            inHandler = queue.IsInUiThread();
            // Another thread is not in the queue while this one runs a handler.
            std::thread([&]() { otherThreadSees = queue.IsInUiThread(); }).join();
        });
    CHECK(queue.RunPending(1s) == 1);
    CHECK(inHandler);
    CHECK(!otherThreadSees);
    CHECK(!queue.IsInUiThread());

    {
        auto frame = queue.EnterFrame();
        queue.AssertInUiThread();
        CHECK(queue.IsInUiThread());
        bool other = true;
        std::thread([&]() { other = queue.IsInUiThread(); }).join();
        CHECK(!other);

        // A second frame on the same thread is allowed; the first release keeps the thread in the queue.
        {
            auto nested = queue.EnterFrame();
            CHECK(queue.IsInUiThread());
        }
        CHECK(queue.IsInUiThread());

        // Moving the scope keeps the lock, releasing the moved-from scope does nothing.
        FrameScope_t moved = std::move(frame);
        frame.Release();
        CHECK(queue.IsInUiThread());
        moved.Release();
        CHECK(!queue.IsInUiThread());
        moved.Release();
    }
    CHECK(!queue.IsInUiThread());

    // A pump running on another thread: handlers see the queue there, this thread does not.
    bool inPumpHandler = false;
    std::thread::id handlerThread;
    queue.Post(
        [&]()
        {
            inPumpHandler = queue.IsInUiThread();
            handlerThread = std::this_thread::get_id();
        });
    std::thread pumper([&]() { queue.RunPending(1s); });
    pumper.join();
    CHECK(inPumpHandler);
    CHECK(handlerThread != std::this_thread::get_id());
    CHECK(!queue.IsInUiThread());
}

void RunPendingUnderTheSameFrame()
{
    UiQueue_t queue;
    int executed = 0;
    bool inside  = false;

    auto frame = queue.EnterFrame();
    queue.Post(
        [&]()
        {
            ++executed;
            inside = queue.IsInUiThread();
        });
    CHECK(queue.RunPending(1s) == 1); // The lock is already ours: no deadlock.
    CHECK(executed == 1);
    CHECK(inside);
    CHECK(queue.IsInUiThread()); // Still in the frame after the pump.

    // Handlers posted by a handler during the frame are served by a later pump of the same frame.
    queue.Post([&]() { queue.Post([&]() { ++executed; }); });
    CHECK(queue.RunPending(0us) == 1);
    CHECK(queue.RunPending(1s) == 1);
    CHECK(executed == 2);
}

void DispatchRunsInlineInsideTheQueue()
{
    UiQueue_t queue;
    std::vector<std::string> log;

    // From outside the queue it behaves like Post.
    queue.Dispatch([&]() { log.push_back("outside"); });
    CHECK(log.empty());
    CHECK(queue.RunPending(1s) == 1);
    CHECK(log.size() == 1);
    log.clear();

    queue.Post(
        [&]()
        {
            log.push_back("begin");
            queue.Dispatch([&]() { log.push_back("dispatched"); });
            log.push_back("end");
        });
    queue.Post([&]() { log.push_back("next"); });
    CHECK(queue.RunPending(1s) == 2);
    CHECK((log == std::vector<std::string>{"begin", "dispatched", "end", "next"}));

    // Inside a frame.
    log.clear();
    {
        auto frame = queue.EnterFrame();
        queue.Dispatch([&]() { log.push_back("frame"); });
        CHECK(log.size() == 1);
    }

    // From another thread it is a Post.
    log.clear();
    std::thread([&]() { queue.Dispatch([&]() { log.push_back("thread"); }); }).join();
    CHECK(log.empty());
    CHECK(queue.RunPending(1s) == 1);
    CHECK(log.size() == 1);
}

void RunPendingIfIdleBackoff()
{
    UiQueue_t queue;
    int executed = 0;

    // No frame yet: the queue is idle.
    queue.Post([&]() { ++executed; });
    CHECK(queue.RunPendingIfIdle(250ms) == 1);
    CHECK(executed == 1);

    // While a frame is in progress on this thread, another thread neither runs anything nor waits for the lock.
    queue.Post([&]() { ++executed; });
    {
        auto frame     = queue.EnterFrame();
        size_t ranHere = 99;
        std::thread([&]() { ranHere = queue.RunPendingIfIdle(0ms); }).join(); // Would block forever if it waited for the lock.
        CHECK(ranHere == 0);
        CHECK(executed == 1);
    }

    // The frame just ended but it started less than idleFor ago: still nothing.
    CHECK(queue.RunPendingIfIdle(10s) == 0);
    CHECK(executed == 1);

    // Once idleFor has elapsed since the frame start, the fallback pump runs.
    std::this_thread::sleep_for(60ms);
    CHECK(queue.RunPendingIfIdle(30ms) == 1);
    CHECK(executed == 2);
}

// ----- Stop ------------------------------------------------------------------------------------------------------------------------

void StopDestroysPendingHandlersAndTimers()
{
    UiQueue_t queue;
    bool ran = false;

    auto postToken                  = std::make_shared<int>(0);
    auto timerToken                 = std::make_shared<int>(0);
    std::weak_ptr<int> postWatcher  = postToken;
    std::weak_ptr<int> timerWatcher = timerToken;

    queue.Post([&ran, postToken]() { ran = true; });
    TimerHandle_t timer = queue.PostDelayed(10s, [&ran, timerToken]() { ran = true; });
    postToken.reset();
    timerToken.reset();
    CHECK(!postWatcher.expired());
    CHECK(!timerWatcher.expired());

    queue.Stop();
    CHECK(queue.IsStopped());
    CHECK(postWatcher.expired());
    CHECK(timerWatcher.expired());
    CHECK(!ran);
    CHECK(!timer.Cancel());
    CHECK(queue.RunPending(1s) == 0);
    CHECK(queue.RunPendingIfIdle(0ms) == 0);

    queue.Stop(); // Harmless.
}

void NothingIsAcceptedAfterStop()
{
    UiQueue_t queue;
    queue.Stop();

    bool ran = false;
    {
        auto token                 = std::make_shared<int>(0);
        std::weak_ptr<int> watcher = token;
        queue.Post([&ran, token]() { ran = true; });
        token.reset();
        CHECK(watcher.expired()); // Destroyed, not queued.
    }
    {
        auto token                 = std::make_shared<int>(0);
        std::weak_ptr<int> watcher = token;
        TimerHandle_t timer        = queue.PostDelayed(1ms, [&ran, token]() { ran = true; });
        token.reset();
        CHECK(watcher.expired());
        CHECK(!timer.Cancel());
    }
    {
        auto token                 = std::make_shared<int>(0);
        std::weak_ptr<int> watcher = token;
        queue.Dispatch([&ran, token]() { ran = true; });
        token.reset();
        CHECK(watcher.expired());
    }

    // Invoke returns at once, whatever the timeout.
    const auto before = std::chrono::steady_clock::now();
    auto r            = queue.Invoke(
        [&]()
        {
            ran = true;
            return 1;
        },
        10s);
    bool v = queue.Invoke([&]() { ran = true; }, 10s);
    CHECK(!r.has_value());
    CHECK(!v);
    CHECK(std::chrono::steady_clock::now() - before < 5s);

    std::this_thread::sleep_for(20ms);
    CHECK(queue.RunPending(1s) == 0);
    CHECK(queue.RunPendingIfIdle(0ms) == 0);

    // A frame after Stop still holds the lock (IsInUiThread stays accurate) but runs nothing.
    {
        auto frame = queue.EnterFrame();
        CHECK(queue.IsInUiThread());
        CHECK(queue.RunPending(1s) == 0);
        queue.Dispatch([&]() { ran = true; }); // Inside the queue, but stopped: refused.
    }
    CHECK(!queue.IsInUiThread());
    CHECK(!ran);
}

void DestructorDestroysPendingHandlers()
{
    std::weak_ptr<int> watcher;
    bool ran = false;
    {
        UiQueue_t queue;
        auto token = std::make_shared<int>(0);
        watcher    = token;
        queue.Post([&ran, token]() { ran = true; });
        queue.PostDelayed(10s, [&ran, token]() { ran = true; });
    }
    CHECK(watcher.expired());
    CHECK(!ran);
}

void StopWaitsForTheFrame()
{
    UiQueue_t queue;
    std::atomic<bool> stopReturned{false};
    std::atomic<bool> frameEnded{false};
    bool frameEndedWhenStopReturned = false;
    Event_t aboutToStop;
    bool ran = false;

    auto token                 = std::make_shared<int>(0);
    std::weak_ptr<int> watcher = token;

    std::thread stopper;
    {
        auto frame = queue.EnterFrame();
        queue.Post([&ran, token]() { ran = true; });
        token.reset();

        stopper = std::thread(
            [&]()
            {
                aboutToStop.Set();
                queue.Stop();
                frameEndedWhenStopReturned = frameEnded.load();
                stopReturned               = true;
            });

        CHECK(aboutToStop.Wait());
        std::this_thread::sleep_for(100ms);
        CHECK(!stopReturned.load()); // The frame is still in progress.
        CHECK(!watcher.expired());

        // The frame owner keeps working normally meanwhile.
        queue.Dispatch([]() {});
        CHECK(queue.IsInUiThread());
        frameEnded = true;
    }

    stopper.join();
    CHECK(stopReturned.load());
    CHECK(frameEndedWhenStopReturned);
    CHECK(watcher.expired());
    CHECK(!ran);
}

void StopWaitsForTheRunningHandler()
{
    UiQueue_t queue;
    Event_t started;
    Event_t release;
    Event_t aboutToStop;
    std::atomic<bool> stopReturned{false};
    std::atomic<bool> handlerDone{false};
    bool handlerDoneWhenStopReturned = false;
    bool behindRan                   = false;

    auto token                 = std::make_shared<int>(0);
    std::weak_ptr<int> watcher = token;

    queue.Post(
        [&]()
        {
            started.Set();
            release.Wait();
            handlerDone = true;
        });
    queue.Post([&behindRan, token]() { behindRan = true; });
    token.reset();

    std::thread pumper([&]() { queue.RunPending(1s); });
    CHECK(started.Wait());

    std::thread stopper(
        [&]()
        {
            aboutToStop.Set();
            queue.Stop();
            handlerDoneWhenStopReturned = handlerDone.load();
            stopReturned                = true;
        });

    // The handler is released only once the stopper is about to call Stop(), plus a margin for it to get there: otherwise, on a loaded machine,
    // the pump could finish the handler and start the one behind it before Stop() was even called.
    CHECK(aboutToStop.Wait());
    std::this_thread::sleep_for(100ms);
    CHECK(!stopReturned.load());
    release.Set();

    stopper.join();
    pumper.join();
    CHECK(handlerDoneWhenStopReturned);
    CHECK(!behindRan); // Queued behind the running handler: destroyed, never executed.
    CHECK(watcher.expired());
}

void StopFromInsideAHandler()
{
    UiQueue_t queue;
    bool stoppedInside = false;
    bool stillInQueue  = false;
    bool postAccepted  = true;
    bool invokeResult  = true;
    bool behindRan     = false;
    bool afterRan      = false;

    auto behindToken                 = std::make_shared<int>(0);
    std::weak_ptr<int> behindWatcher = behindToken;
    std::weak_ptr<int> lateWatcher;

    queue.Post(
        [&]()
        {
            queue.Stop(); // Must not deadlock on the lock this very thread holds.
            stoppedInside = queue.IsStopped();
            stillInQueue  = queue.IsInUiThread();

            auto lateToken = std::make_shared<int>(0);
            lateWatcher    = lateToken;
            queue.Post([&afterRan, lateToken]() { afterRan = true; });
            lateToken.reset();
            postAccepted = !lateWatcher.expired();

            invokeResult = queue.Invoke([]() { return 1; }, 10s).has_value();
        });
    queue.Post([&behindRan, behindToken]() { behindRan = true; });
    behindToken.reset();

    CHECK(queue.RunPending(1s) == 1);
    CHECK(stoppedInside);
    CHECK(stillInQueue);
    CHECK(!postAccepted);
    CHECK(!invokeResult);
    CHECK(!behindRan);
    CHECK(behindWatcher.expired()); // Destroyed once the pump unwound.
    CHECK(!afterRan);
    CHECK(queue.RunPending(1s) == 0);
}

void StopFromInsideAFrame()
{
    UiQueue_t queue;
    bool ran                   = false;
    auto token                 = std::make_shared<int>(0);
    std::weak_ptr<int> watcher = token;

    {
        auto frame = queue.EnterFrame();
        queue.Post([&ran, token]() { ran = true; });
        token.reset();
        queue.Stop(); // No pump in progress: the pending handlers are destroyed right away.
        CHECK(watcher.expired());
        CHECK(queue.IsInUiThread());
    }
    CHECK(!ran);
}

void StopFromACaptureDestructor()
{
    // A handler capture that touches the queue while it is being destroyed by Stop must not deadlock nor recurse forever.
    struct Reentrant_t
    {
        explicit Reentrant_t(UiQueue_t &q)
            : Queue(q)
        {
        }
        ~Reentrant_t()
        {
            Queue.Post([]() {});
            Queue.PostDelayed(1ms, []() {});
            Queue.Stop();
        }
        UiQueue_t &Queue;
    };

    UiQueue_t queue;
    queue.Post([guard = std::make_shared<Reentrant_t>(queue)]() {});
    queue.PostDelayed(10s, [guard = std::make_shared<Reentrant_t>(queue)]() {});
    queue.Stop();
    CHECK(queue.IsStopped());
}

void StopWhileProducersPost()
{
    UiQueue_t queue;
    std::atomic<int> ranAfterStop{0};
    std::atomic<bool> go{true};

    std::vector<std::thread> producers;
    for (int t = 0; t < 4; ++t)
    {
        producers.emplace_back(
            [&]()
            {
                while (!queue.IsStopped())
                {
                    Tracker_t tracker;
                    queue.Post(
                        [&, tracker]()
                        {
                            if (queue.IsStopped())
                                ++ranAfterStop;
                        });
                    queue.PostDelayed(
                        5ms,
                        [&, tracker]()
                        {
                            if (queue.IsStopped())
                                ++ranAfterStop;
                        });
                    queue.Dispatch(
                        [&, tracker]()
                        {
                            if (queue.IsStopped())
                                ++ranAfterStop;
                        });
                    std::this_thread::sleep_for(200us);
                }
                // One more round once stopped: refused and destroyed on the spot.
                Tracker_t tracker;
                queue.Post([tracker]() {});
                queue.PostDelayed(1ms, [tracker]() {});
            });
    }

    std::thread pumper(
        [&]()
        {
            while (go.load())
                queue.RunPending(1ms);
        });

    std::this_thread::sleep_for(50ms);
    queue.Stop();
    go = false;
    for (auto &producer : producers)
        producer.join();
    pumper.join();

    // Everything a producer posted was either run before Stop or destroyed: no capture survives in the queue.
    CHECK(g_LiveTrackers.load() == 0);
    CHECK(ranAfterStop.load() == 0);
}

// ----- Task ownership --------------------------------------------------------------------------------------------------------------

void DestroyedOncePerPath()
{
    // Executed: Run once, then Destroy once, from a pump.
    {
        UiQueue_t queue;
        TaskCounters_t counters;
        CHECK(queue.Post(new CountingTask_t(counters)));
        CHECK(counters.Runs == 0 && counters.Destroys == 0);
        CHECK(queue.RunPending(1s) == 1);
        CHECK(counters.Runs == 1 && counters.Destroys == 1);
        CHECK(queue.RunPending(1s) == 0);
        CHECK(counters.Runs == 1 && counters.Destroys == 1);
    }

    // Dispatch: inline from the queue, deferred from outside.
    {
        UiQueue_t queue;
        TaskCounters_t inlineCounters, outsideCounters;
        CHECK(queue.Dispatch(new CountingTask_t(outsideCounters)));
        CHECK(outsideCounters.Runs == 0);
        queue.Post(
            [&]()
            {
                CHECK(queue.Dispatch(new CountingTask_t(inlineCounters)));
                CHECK(inlineCounters.Runs == 1 && inlineCounters.Destroys == 1); // Inline, destroyed at once.
            });
        CHECK(queue.RunPending(1s) == 2);
        CHECK(outsideCounters.Runs == 1 && outsideCounters.Destroys == 1);
        CHECK(inlineCounters.Runs == 1 && inlineCounters.Destroys == 1);
    }

    // Timer: executed.
    {
        UiQueue_t queue;
        TaskCounters_t counters;
        TimerHandle_t timer = queue.PostDelayed(1, new CountingTask_t(counters));
        CHECK(PumpUntil(queue, [&]() { return counters.Destroys == 1; }));
        CHECK(counters.Runs == 1);
        CHECK(!timer.Cancel());
    }

    // Timer: cancelled, destroyed by the next pump without running.
    {
        UiQueue_t queue;
        TaskCounters_t counters;
        TimerHandle_t timer = queue.PostDelayed(10000, new CountingTask_t(counters));
        CHECK(timer.Cancel());
        CHECK(counters.Destroys == 0); // Cancel() may be called by any thread: it does not run destructors.
        CHECK(queue.RunPending(1s) == 0);
        CHECK(counters.Runs == 0 && counters.Destroys == 1);
        CHECK(!timer.Cancel());
    }

    // Timer: cancelled, then Stop() before any pump.
    {
        UiQueue_t queue;
        TaskCounters_t counters;
        TimerHandle_t timer = queue.PostDelayed(10000, new CountingTask_t(counters));
        CHECK(timer.Cancel());
        queue.Stop();
        CHECK(counters.Runs == 0 && counters.Destroys == 1);
    }

    // Destroyed by Stop: pending posts and pending timers.
    {
        UiQueue_t queue;
        TaskCounters_t posted, timed;
        queue.Post(new CountingTask_t(posted));
        queue.PostDelayed(10000, new CountingTask_t(timed));
        queue.Stop();
        CHECK(posted.Runs == 0 && posted.Destroys == 1);
        CHECK(timed.Runs == 0 && timed.Destroys == 1);
        queue.Stop();
        CHECK(posted.Destroys == 1 && timed.Destroys == 1);
    }

    // Destroyed by the destructor of the queue.
    {
        TaskCounters_t posted, timed;
        {
            UiQueue_t queue;
            queue.Post(new CountingTask_t(posted));
            queue.PostDelayed(10000, new CountingTask_t(timed));
        }
        CHECK(posted.Runs == 0 && posted.Destroys == 1);
        CHECK(timed.Runs == 0 && timed.Destroys == 1);
    }

    // Refused after Stop: destroyed before the call returns.
    {
        UiQueue_t queue;
        queue.Stop();
        TaskCounters_t post, dispatch, delayed, invoke;
        CHECK(!queue.Post(new CountingTask_t(post)));
        CHECK(!queue.Dispatch(new CountingTask_t(dispatch)));
        TimerHandle_t timer = queue.PostDelayed(1, new CountingTask_t(delayed));
        CHECK(!timer.Cancel());
        CHECK(!queue.Invoke(new CountingTask_t(invoke), 10000));
        for (TaskCounters_t *counters : {&post, &dispatch, &delayed, &invoke})
            CHECK(counters->Runs == 0 && counters->Destroys == 1);

        // A null task is refused and there is nothing to destroy.
        CHECK(!queue.Post(static_cast<IUiTask_t *>(nullptr)));
        CHECK(!queue.PostDelayed(1, static_cast<IUiTask_t *>(nullptr)).Cancel());
    }
    {
        UiQueue_t queue;
        CHECK(!queue.Post(static_cast<IUiTask_t *>(nullptr)));
        CHECK(!queue.Dispatch(static_cast<IUiTask_t *>(nullptr)));
        CHECK(!queue.Invoke(static_cast<IUiTask_t *>(nullptr), 1));
    }

    // Dispatch from inside the queue after Stop(): refused.
    {
        UiQueue_t queue;
        TaskCounters_t counters;
        bool accepted = true;
        queue.Post(
            [&]()
            {
                queue.Stop();
                accepted = queue.Dispatch(new CountingTask_t(counters));
            });
        CHECK(queue.RunPending(1s) == 1);
        CHECK(!accepted);
        CHECK(counters.Runs == 0 && counters.Destroys == 1);
    }

    // A task that throws: reported to the callback, then destroyed once.
    {
        UiQueue_t queue;
        std::vector<std::string> errors;
        queue.SetErrorCallback(&RecordError, &errors);
        TaskCounters_t counters;
        queue.Post(new CountingTask_t(counters, []() { throw std::runtime_error("raw task"); }));
        CHECK(queue.RunPending(1s) == 1);
        CHECK(counters.Runs == 1 && counters.Destroys == 1);
        CHECK(errors.size() == 1 && errors[0] == "raw task");
    }
}

void InvokeRawTask()
{
    const auto mainThread = std::this_thread::get_id();

    // Inline from the queue: no wait (zero timeout), destroyed once.
    {
        UiQueue_t queue;
        TaskCounters_t counters;
        bool result = false;
        queue.Post([&]() { result = queue.Invoke(new CountingTask_t(counters), 0); });
        CHECK(queue.RunPending(1s) == 1);
        CHECK(result);
        CHECK(counters.Runs == 1 && counters.Destroys == 1);
    }

    // From another thread, served by a pump.
    {
        UiQueue_t queue;
        TaskCounters_t counters;
        bool ranInMainThread = false;
        bool result          = false;
        std::atomic<bool> done{false};
        std::thread caller(
            [&]()
            {
                result = queue.Invoke(new CountingTask_t(counters, [&]() { ranInMainThread = std::this_thread::get_id() == mainThread; }), 20000);
                done   = true;
            });
        CHECK(PumpUntil(queue, [&]() { return done.load(); }));
        caller.join();
        CHECK(result && ranInMainThread);
        CHECK(counters.Runs == 1 && counters.Destroys == 1);
    }

    // Timeout: cancelled before it started, destroyed (not run) when the queue reaches it.
    {
        UiQueue_t queue;
        TaskCounters_t counters;
        const auto before = std::chrono::steady_clock::now();
        CHECK(!queue.Invoke(new CountingTask_t(counters), 50));
        CHECK(std::chrono::steady_clock::now() - before >= 45ms);
        CHECK(counters.Runs == 0);
        while (queue.RunPending(1s) != 0)
        {
        }
        CHECK(counters.Runs == 0 && counters.Destroys == 1);
    }

    // Stop() releases a caller that waits.
    {
        UiQueue_t queue;
        TaskCounters_t counters;
        bool result = true;
        std::atomic<bool> done{false};
        std::thread caller(
            [&]()
            {
                result = queue.Invoke(new CountingTask_t(counters), 20000);
                done   = true;
            });
        std::this_thread::sleep_for(50ms);
        CHECK(!done.load());
        queue.Stop();
        caller.join();
        CHECK(!result);
        CHECK(counters.Runs == 0 && counters.Destroys == 1);
    }

    // A task that throws: reported, the caller sees a failure.
    {
        UiQueue_t queue;
        std::vector<std::string> errors;
        queue.SetErrorCallback(&RecordError, &errors);
        TaskCounters_t counters;
        bool result = true;
        std::atomic<bool> done{false};
        std::thread caller(
            [&]()
            {
                result = queue.Invoke(new CountingTask_t(counters, []() { throw std::runtime_error("invoked"); }), 20000);
                done   = true;
            });
        CHECK(PumpUntil(queue, [&]() { return done.load(); }));
        caller.join();
        CHECK(!result);
        CHECK(counters.Runs == 1 && counters.Destroys == 1);
        CHECK(errors.size() == 1 && errors[0] == "invoked");
    }
}

void StopDestroysConcurrentlyCancelledTimers()
{
    // A Cancel() that removes a timer just before Stop() must not leave its task alive: when Stop() returns, every task was destroyed.
    constexpr int kRounds = 300;
    constexpr int kTimers = 8;

    for (int round = 0; round < kRounds; ++round)
    {
        UiQueue_t queue;
        TaskCounters_t counters;
        std::vector<TimerHandle_t> timers;
        for (int i = 0; i < kTimers; ++i)
            timers.push_back(queue.PostDelayed(10000, new CountingTask_t(counters)));

        Event_t go;
        std::atomic<int> cancelled{0};
        std::thread canceller(
            [&]()
            {
                go.Wait();
                for (auto &timer : timers)
                    if (timer.Cancel())
                        ++cancelled;
            });

        go.Set();
        queue.Stop();
        CHECK(counters.Destroys == kTimers); // Before the canceller is even joined.
        canceller.join();
        CHECK(counters.Runs == 0);
        CHECK(counters.Destroys == kTimers);
        CHECK(cancelled.load() <= kTimers);
    }
}

void TimersDoNotStarvePosts()
{
    UiQueue_t queue;
    int ticks      = 0;
    bool markerRan = false;

    std::function<void()> tick;
    tick = [&]()
    {
        ++ticks;
        queue.PostDelayed(0u, tick); // Always due again immediately.
    };
    queue.PostDelayed(0u, tick);
    queue.Post([&]() { markerRan = true; });

    // Served in the order in which they became ready: the marker comes before the timer that reposted itself.
    for (int pump = 0; pump < 4 && !markerRan; ++pump)
        CHECK(queue.RunPending(0us) == 1);
    CHECK(markerRan);
    CHECK(ticks >= 1 && ticks <= 2);

    queue.Stop();
}

void TimerHandleCopiesShareTheTimer()
{
    UiQueue_t queue;
    int runs = 0;

    TimerHandle_t original = queue.PostDelayed(10s, [&]() { ++runs; });
    TimerHandle_t copy     = original;
    TimerHandle_t assigned;
    assigned = original;
    TimerHandle_t moved(std::move(copy));
    CHECK(!copy.Cancel()); // Moved from: empty.

    CHECK(assigned.Cancel());
    CHECK(!original.Cancel());
    CHECK(!moved.Cancel());

    // Copy assignment over a live handle releases the previous timer without cancelling it.
    TimerHandle_t keep  = queue.PostDelayed(1ms, [&]() { ++runs; });
    TimerHandle_t other = queue.PostDelayed(10s, [&]() { ++runs; });
    other               = keep;
    CHECK(PumpUntil(queue, [&]() { return runs == 1; }));
    CHECK(!other.Cancel()); // The shared timer already ran.

    // Handles that outlive the stopped queue.
    TimerHandle_t late = queue.PostDelayed(10s, [&]() { ++runs; });
    queue.Stop();
    CHECK(!late.Cancel());
    CHECK(runs == 1);
}

void IntegerAndChronoOverloads()
{
    UiQueue_t queue;
    int executed = 0;

    // Integer forms: microseconds for the budget, milliseconds for everything else.
    queue.Post([&]() { ++executed; });
    CHECK(queue.RunPending(1000000u) == 1);
    queue.PostDelayed(1, [&]() { ++executed; });
    std::this_thread::sleep_for(20ms);
    CHECK(queue.RunPending(1000000) == 1);
    CHECK(queue.RunPendingIfIdle(0) == 0);
    CHECK(executed == 2);
    auto value = queue.Invoke([]() { return 3; }, 5);
    CHECK(!value.has_value());        // Nobody pumps.
    while (queue.RunPending(1s) != 0) // The abandoned request is skipped.
    {
    }
    queue.Post([&]() { executed += 10; });
    CHECK(queue.RunPendingIfIdle(250ms) == 1);

    // Every kind of duration is accepted.
    CHECK(queue.RunPending(std::chrono::duration<double>(0.5)) == 0);
    CHECK(queue.RunPendingIfIdle(std::chrono::seconds(0)) == 0);
    TimerHandle_t never = queue.PostDelayed(std::chrono::hours::max(), [&]() { ++executed; }); // Clamped, no overflow.
    CHECK(never.Cancel());
    CHECK(executed == 12);

    // Conversions: rounded up, negative is zero, a huge value saturates.
    constexpr uint32_t kMax = (std::numeric_limits<uint32_t>::max)();
    CHECK(Details::ClampDuration<std::chrono::milliseconds>(-5ms) == 0);
    CHECK(Details::ClampDuration<std::chrono::milliseconds>(0ms) == 0);
    CHECK(Details::ClampDuration<std::chrono::milliseconds>(1us) == 1);
    CHECK(Details::ClampDuration<std::chrono::milliseconds>(1500us) == 2);
    CHECK(Details::ClampDuration<std::chrono::milliseconds>(40ms) == 40);
    CHECK(Details::ClampDuration<std::chrono::milliseconds>(std::chrono::nanoseconds(40000000)) == 40);
    CHECK(Details::ClampDuration<std::chrono::microseconds>(2s) == 2000000);
    CHECK(Details::ClampDuration<std::chrono::milliseconds>(std::chrono::duration<double>(0.25)) == 250);
    CHECK(Details::ClampDuration<std::chrono::milliseconds>(std::chrono::hours::max()) == kMax);
    CHECK(Details::ClampDuration<std::chrono::milliseconds>(std::chrono::seconds::max()) == kMax);
    CHECK(Details::ClampDuration<std::chrono::microseconds>(std::chrono::duration<double>(1e30)) == kMax);
}

void QueueDestroyedFromItsOwnTask()
{
    // The queue is destroyed by one of its tasks; the pump, the pending tasks and the error report must survive it.
    std::vector<std::string> errors;
    auto queue = std::make_unique<UiQueue_t>();
    queue->SetErrorCallback(&RecordError, &errors);

    UiQueue_t *raw = queue.get();
    bool behindRan = false;
    bool afterRan  = false;
    TaskCounters_t pendingTask;
    {
        Tracker_t tracker;
        raw->Post(
            [&queue]()
            {
                queue.reset(); // Stop() is deferred until the pump unwinds.
                throw std::runtime_error("after the queue was destroyed");
            });
        raw->Post([&behindRan, tracker]() { behindRan = true; });
        raw->Post(new CountingTask_t(pendingTask));
        raw->PostDelayed(10s, [&afterRan, tracker]() { afterRan = true; });
    }

    CHECK(g_LiveTrackers.load() == 2);
    CHECK(raw->RunPending(1s) == 1);
    CHECK(queue == nullptr);
    CHECK(!behindRan && !afterRan);
    CHECK(g_LiveTrackers.load() == 0);
    CHECK(pendingTask.Runs == 0 && pendingTask.Destroys == 1);
    CHECK(errors.size() == 1 && errors[0] == "after the queue was destroyed");
}

void FrameOutlivesTheQueue()
{
    auto queue = std::make_unique<UiQueue_t>();
    TaskCounters_t counters;
    queue->Post(new CountingTask_t(counters));

    FrameScope_t frame = queue->EnterFrame();
    queue.reset(); // Same thread, recursive lock: no deadlock. The frame keeps the implementation alive.
    CHECK(counters.Runs == 0 && counters.Destroys == 1);
    frame.Release();
}

void ErrorCallbackFollowsTheLastSetting()
{
    UiQueue_t queue;
    std::vector<std::string> first, second;

    queue.SetErrorCallback(&RecordError, &first);
    queue.Post([]() { throw std::runtime_error("one"); });
    CHECK(queue.RunPending(1s) == 1);

    queue.SetErrorCallback(&RecordError, &second);
    queue.Post([]() { throw std::runtime_error("two"); });
    CHECK(queue.RunPending(1s) == 1);

    CHECK(first.size() == 1 && first[0] == "one");
    CHECK(second.size() == 1 && second[0] == "two");

    // Cleared: the message goes to the log instead.
    std::vector<std::string> logged;
    SetLogCallback(&LogToString, &logged);
    queue.SetErrorCallback(nullptr, &first);
    queue.Post([]() { throw std::runtime_error("three"); });
    CHECK(queue.RunPending(1s) == 1);
    SetLogCallback(nullptr, nullptr);
    CHECK(first.size() == 1 && second.size() == 1);
    CHECK(logged.size() == 1 && logged[0].find("three") != std::string::npos);
}

// ----- Thread marker --------------------------------------------------------------------------------------------------------------------

void InAnyUiQueueDuringAFrameAndATask()
{
    UiQueue_t queue;
    CHECK(!IsInAnyUiQueue());

    // A frame.
    {
        FrameScope_t frame = queue.EnterFrame();
        CHECK(IsInAnyUiQueue());
        CHECK(queue.IsInUiThread());
        frame.Release();
        CHECK(!IsInAnyUiQueue());
    }
    CHECK(!IsInAnyUiQueue());

    // A frame destroyed at the end of its scope.
    {
        FrameScope_t frame = queue.EnterFrame();
        CHECK(IsInAnyUiQueue());
    }
    CHECK(!IsInAnyUiQueue());

    // A posted task, run by a pump; the marker is back to false afterwards.
    bool inTask = false;
    queue.Post([&]() { inTask = IsInAnyUiQueue(); });
    CHECK(!IsInAnyUiQueue());
    CHECK(queue.RunPending(1s) == 1);
    CHECK(inTask);
    CHECK(!IsInAnyUiQueue());

    // A timer, run by a pump.
    bool inTimer = false;
    queue.PostDelayed(0u, [&]() { inTimer = IsInAnyUiQueue(); });
    CHECK(PumpUntil(queue, [&]() { return inTimer; }));
    CHECK(!IsInAnyUiQueue());

    // The fallback pump.
    bool inIdleTask = false;
    queue.Post([&]() { inIdleTask = IsInAnyUiQueue(); });
    CHECK(queue.RunPendingIfIdle(0) == 1);
    CHECK(inIdleTask);
    CHECK(!IsInAnyUiQueue());

    // Dispatch from a frame runs inline, in the queue, and the frame is still held afterwards.
    bool inDispatched = false;
    {
        FrameScope_t frame = queue.EnterFrame();
        CHECK(queue.Dispatch([&]() { inDispatched = IsInAnyUiQueue(); }));
        CHECK(inDispatched);
        CHECK(IsInAnyUiQueue());
    }
    CHECK(!IsInAnyUiQueue());

    // An inline Invoke from a task.
    std::optional<bool> invoked;
    queue.Post([&]() { invoked = queue.Invoke([]() { return IsInAnyUiQueue(); }, 1s); });
    CHECK(queue.RunPending(1s) == 1);
    CHECK(invoked.has_value() && *invoked);
    CHECK(!IsInAnyUiQueue());
}

void InAnyUiQueueIsPerThread()
{
    UiQueue_t queue;
    std::atomic<bool> otherThreadSawQueue{true};
    std::atomic<bool> pumpedThreadSawQueue{false};

    {
        FrameScope_t frame = queue.EnterFrame();
        CHECK(IsInAnyUiQueue());

        // Another thread does not hold the lock: it is not in the queue.
        std::thread other([&]() { otherThreadSawQueue = IsInAnyUiQueue(); });
        other.join();
    }
    CHECK(!otherThreadSawQueue.load());

    // A task run by the pump of another thread sees it.
    Event_t done;
    queue.Post(
        [&]()
        {
            pumpedThreadSawQueue = IsInAnyUiQueue();
            done.Set();
        });
    std::thread pump([&]() { PumpUntil(queue, [&]() { return done.IsSet(); }); });
    CHECK(done.Wait());
    pump.join();
    CHECK(pumpedThreadSawQueue.load());
    CHECK(!IsInAnyUiQueue());
}

void InAnyUiQueueNestedAndTwoQueues()
{
    UiQueue_t first, second;

    {
        FrameScope_t outer = first.EnterFrame();
        {
            FrameScope_t inner = second.EnterFrame();
            CHECK(IsInAnyUiQueue());
            CHECK(first.IsInUiThread() && second.IsInUiThread());

            // A pump inside a frame of the same queue: the lock is recursive, the marker counts levels.
            first.Post([]() {});
            CHECK(first.RunPending(1s) == 1);
            CHECK(IsInAnyUiQueue());
        }
        CHECK(IsInAnyUiQueue()); // The frame of the first queue is still held.
        CHECK(first.IsInUiThread() && !second.IsInUiThread());
    }
    CHECK(!IsInAnyUiQueue());

    // Frames released out of order: the marker is still exact.
    {
        FrameScope_t outer = first.EnterFrame();
        FrameScope_t inner = second.EnterFrame();
        outer.Release();
        CHECK(IsInAnyUiQueue());
        inner.Release();
        CHECK(!IsInAnyUiQueue());
    }

    // Deep nesting of the same queue, beyond what is stored per thread.
    {
        std::vector<FrameScope_t> frames;
        for (int i = 0; i < 40; ++i)
            frames.push_back(first.EnterFrame());
        CHECK(IsInAnyUiQueue());
        while (!frames.empty())
        {
            CHECK(IsInAnyUiQueue());
            frames.pop_back();
        }
    }
    CHECK(!IsInAnyUiQueue());
}

void InAnyUiQueueDuringStop()
{
    // The destructor of what a task captured runs in the queue: Stop() destroys the pending tasks under the execution lock.
    UiQueue_t queue;
    bool inDestructor = false;

    struct Probe_t
    {
        bool *Flag;
        explicit Probe_t(bool *flag)
            : Flag(flag)
        {
        }
        Probe_t(const Probe_t &other)
            : Flag(other.Flag)
        {
        }
        ~Probe_t() { *Flag = *Flag || IsInAnyUiQueue(); }
    };

    {
        Probe_t probe(&inDestructor);
        queue.PostDelayed(10s, [probe]() {});
    }
    // The local probe and the temporary copies were destroyed outside of any queue.
    CHECK(!inDestructor);
    queue.Stop();
    CHECK(inDestructor);
    CHECK(!IsInAnyUiQueue());
}

void ReportUiErrorGoesToTheCurrentQueue()
{
    UiQueue_t first, second;
    std::vector<std::string> firstErrors, secondErrors, logged;
    first.SetErrorCallback(&RecordError, &firstErrors);
    second.SetErrorCallback(&RecordError, &secondErrors);

    // In a task: reported to the queue of the task.
    first.Post([]() { ReportUiError("from a task"); });
    CHECK(first.RunPending(1s) == 1);
    CHECK(firstErrors.size() == 1 && firstErrors[0] == "from a task");
    CHECK(secondErrors.empty());

    // The most recent queue wins when the thread is in two.
    {
        FrameScope_t outer = first.EnterFrame();
        FrameScope_t inner = second.EnterFrame();
        ReportUiError("inner");
        inner.Release();
        ReportUiError("outer");
    }
    CHECK(firstErrors.size() == 2 && firstErrors[1] == "outer");
    CHECK(secondErrors.size() == 1 && secondErrors[0] == "inner");

    // The exception being handled.
    {
        FrameScope_t frame = first.EnterFrame();
        try
        {
            throw std::runtime_error("what()");
        }
        catch (...)
        {
            Details::ReportCurrentUiException();
        }
        try
        {
            throw 42;
        }
        catch (...)
        {
            Details::ReportCurrentUiException();
        }
    }
    CHECK(firstErrors.size() == 4 && firstErrors[2] == "what()" && firstErrors[3] == "unknown exception");

    // Outside of any queue: logged.
    SetLogCallback(&LogToString, &logged);
    ReportUiError("nowhere");
    SetLogCallback(nullptr, nullptr);
    CHECK(logged.size() == 1 && logged[0].find("nowhere") != std::string::npos);
    CHECK(firstErrors.size() == 4);
}

void InAnyUiQueueManyThreads()
{
    // Every thread takes and releases the lock many times: the markers of the threads do not mix.
    UiQueue_t queue;
    std::atomic<int> wrong{0};
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t)
    {
        threads.emplace_back(
            [&]()
            {
                for (int i = 0; i < 2000; ++i)
                {
                    if (IsInAnyUiQueue())
                        ++wrong;
                    {
                        FrameScope_t frame = queue.EnterFrame();
                        if (!IsInAnyUiQueue())
                            ++wrong;
                    }
                    if (IsInAnyUiQueue())
                        ++wrong;
                }
            });
    }
    for (std::thread &thread : threads)
        thread.join();
    CHECK(wrong.load() == 0);
}

struct TestCase_t
{
    const char *Name;
    void (*Function)();
};

#define TEST_CASE(name) {#name, &name}

const TestCase_t g_Tests[] = {
    TEST_CASE(FifoSingleSender),
    TEST_CASE(ManySendersRunExactlyOnce),
    TEST_CASE(RepostingHandlerCannotHoldThePump),
    TEST_CASE(PumpingThreadMayChange),
    TEST_CASE(ResumesAfterTheQueueRanDry),
    TEST_CASE(TimersRunOnlyWhenDueAndPumped),
    TEST_CASE(TimersCancel),
    TEST_CASE(TimerHandleOutlivesQueue),
    TEST_CASE(InvokeInlineFromTheQueue),
    TEST_CASE(InvokeFromAnotherThread),
    TEST_CASE(InvokeTimeout),
    TEST_CASE(InvokeTimeoutWhileRunning),
    TEST_CASE(InvokeExceptionIsRouted),
    TEST_CASE(ExceptionsGoToTheErrorHandler),
    TEST_CASE(ExceptionsAreLoggedWithoutErrorHandler),
    TEST_CASE(IsInUiThreadFollowsTheExecutionLock),
    TEST_CASE(RunPendingUnderTheSameFrame),
    TEST_CASE(DispatchRunsInlineInsideTheQueue),
    TEST_CASE(RunPendingIfIdleBackoff),
    TEST_CASE(StopDestroysPendingHandlersAndTimers),
    TEST_CASE(NothingIsAcceptedAfterStop),
    TEST_CASE(DestructorDestroysPendingHandlers),
    TEST_CASE(StopWaitsForTheFrame),
    TEST_CASE(StopWaitsForTheRunningHandler),
    TEST_CASE(StopFromInsideAHandler),
    TEST_CASE(StopFromInsideAFrame),
    TEST_CASE(StopFromACaptureDestructor),
    TEST_CASE(StopWhileProducersPost),
    TEST_CASE(DestroyedOncePerPath),
    TEST_CASE(InvokeRawTask),
    TEST_CASE(StopDestroysConcurrentlyCancelledTimers),
    TEST_CASE(TimersDoNotStarvePosts),
    TEST_CASE(TimerHandleCopiesShareTheTimer),
    TEST_CASE(IntegerAndChronoOverloads),
    TEST_CASE(QueueDestroyedFromItsOwnTask),
    TEST_CASE(FrameOutlivesTheQueue),
    TEST_CASE(ErrorCallbackFollowsTheLastSetting),
    TEST_CASE(InAnyUiQueueDuringAFrameAndATask),
    TEST_CASE(InAnyUiQueueIsPerThread),
    TEST_CASE(InAnyUiQueueNestedAndTwoQueues),
    TEST_CASE(InAnyUiQueueDuringStop),
    TEST_CASE(ReportUiErrorGoesToTheCurrentQueue),
    TEST_CASE(InAnyUiQueueManyThreads),
};

} // namespace

int main()
{
    // A deadlock would otherwise only be reported by the ctest timeout, without saying which test hung.
    static std::atomic<const char *> currentTest{""};
    std::thread(
        []()
        {
            std::this_thread::sleep_for(45s);
            std::fprintf(stderr, "ui_queue_test: watchdog expired in test %s\n", currentTest.load());
            std::fflush(stderr);
            std::_Exit(3);
        })
        .detach();

    for (const TestCase_t &test : g_Tests)
    {
        currentTest      = test.Name;
        const int before = g_Failures.load();
        const auto start = std::chrono::steady_clock::now();
        try
        {
            test.Function();
        }
        catch (const std::exception &e)
        {
            std::fprintf(stderr, "  unexpected exception: %s\n", e.what());
            ++g_Failures;
        }
        catch (...)
        {
            std::fprintf(stderr, "  unexpected exception\n");
            ++g_Failures;
        }

        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        std::printf("[%s] %s (%lld ms)\n", g_Failures.load() == before ? " ok " : "FAIL", test.Name, static_cast<long long>(ms));
        std::fflush(stdout);
    }

    std::printf("ui_queue_test: %d failed check(s)\n", g_Failures.load());
    return g_Failures.load() == 0 ? 0 : 1;
}
