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

#include <OverlayUi/UiQueue.h>

#include <OverlayUi/Log.h>

#include <atomic>
#include <cassert>
#include <deque>
#include <map>
#include <thread>
#include <vector>

namespace OverlayUi
{

namespace Details
{

namespace
{

using Clock_t = std::chrono::steady_clock;

constexpr std::chrono::milliseconds kIdlePumpBudget{50};
constexpr int64_t kNoFrame = (std::numeric_limits<int64_t>::min)();

int64_t NowTicks()
{
    return static_cast<int64_t>(Clock_t::now().time_since_epoch().count());
}

// Orders the timers by deadline, then by creation.
struct TimerKey_t
{
    Clock_t::time_point Deadline;
    uint64_t Id = 0;

    friend bool operator<(const TimerKey_t &left, const TimerKey_t &right) { return left.Deadline != right.Deadline ? left.Deadline < right.Deadline : left.Id < right.Id; }
};

} // namespace

// ----- Error channel ---------------------------------------------------------------------------------------------------------------

// Holds the error callback of a queue. Reference counted so that a task can report an error after the queue is gone.
class ErrorChannel_t
{
  public:
    void AddRef() { _Refs.fetch_add(1, std::memory_order_relaxed); }

    void Release()
    {
        if (_Refs.fetch_sub(1, std::memory_order_acq_rel) == 1)
            delete this;
    }

    void Set(UiQueueErrorCallback_t callback, void *userData)
    {
        std::lock_guard<std::mutex> lock(_Mutex);
        _Callback = callback;
        _UserData = callback == nullptr ? nullptr : userData;
    }

    void Report(const char *message)
    {
        UiQueueErrorCallback_t callback;
        void *userData;
        {
            std::lock_guard<std::mutex> lock(_Mutex);
            callback = _Callback;
            userData = _UserData;
        }

        if (message == nullptr)
            message = "";

        if (callback != nullptr)
        {
            try
            {
                callback(message, userData);
            }
            catch (...)
            {
                OVERLAYUI_ERROR("UiQueue: the error callback threw, the exception is dropped");
            }
            return;
        }

        OVERLAYUI_ERROR("UiQueue: unhandled exception in a task: %s", message);
    }

  private:
    ~ErrorChannel_t() = default;

    std::atomic<size_t> _Refs{1};
    std::mutex _Mutex;
    UiQueueErrorCallback_t _Callback = nullptr;
    void *_UserData                  = nullptr;
};

ErrorReporter_t::ErrorReporter_t(ErrorChannel_t *channel)
    : _Channel(channel)
{
}

ErrorReporter_t::ErrorReporter_t(const ErrorReporter_t &other)
    : _Channel(other._Channel)
{
    if (_Channel != nullptr)
        _Channel->AddRef();
}

ErrorReporter_t::ErrorReporter_t(ErrorReporter_t &&other) noexcept
    : _Channel(other._Channel)
{
    other._Channel = nullptr;
}

ErrorReporter_t &ErrorReporter_t::operator=(const ErrorReporter_t &other)
{
    if (this != &other)
    {
        ErrorChannel_t *channel = other._Channel;
        if (channel != nullptr)
            channel->AddRef();
        if (_Channel != nullptr)
            _Channel->Release();
        _Channel = channel;
    }
    return *this;
}

ErrorReporter_t &ErrorReporter_t::operator=(ErrorReporter_t &&other) noexcept
{
    if (this != &other)
    {
        if (_Channel != nullptr)
            _Channel->Release();
        _Channel       = other._Channel;
        other._Channel = nullptr;
    }
    return *this;
}

ErrorReporter_t::~ErrorReporter_t()
{
    if (_Channel != nullptr)
        _Channel->Release();
}

void ErrorReporter_t::Report(const char *message) const
{
    if (_Channel != nullptr)
        _Channel->Report(message);
}

// ----- Timers ----------------------------------------------------------------------------------------------------------------------

class UiQueueImpl_t;

// State of one delayed task, shared by the handles and by the queue. Reference counted.
class TimerState_t
{
  public:
    enum class Phase_e
    {
        Pending,   // Waiting for its deadline, in the timer map of the queue.
        Fired,     // Removed from the map to be executed (or destroyed because the queue is stopping).
        Cancelled, // Cancelled before it started; the task waits in the graveyard of the queue.
    };

    explicit TimerState_t(std::weak_ptr<UiQueueImpl_t> queue)
        : Queue(std::move(queue))
    {
    }

    void AddRef() { _Refs.fetch_add(1, std::memory_order_relaxed); }

    void Release()
    {
        if (_Refs.fetch_sub(1, std::memory_order_acq_rel) == 1)
            delete this;
    }

    // Written once, before the handle is published.
    const std::weak_ptr<UiQueueImpl_t> Queue;
    TimerKey_t Key;
    // Guarded by the mutex of the queue.
    Phase_e Phase = Phase_e::Pending;

  private:
    ~TimerState_t() = default;

    std::atomic<size_t> _Refs{1};
};

// ----- Threads ---------------------------------------------------------------------------------------------------------------------

namespace
{

// The execution locks held by the current thread, one entry per lock level (the lock is recursive), identified by the error channel of the queue.
// A thread holds a handful of them at most (a frame, a pump inside it, an inline task); the array is fixed so that taking the lock never allocates.
// Beyond its capacity, only the number of levels is kept.
struct HeldQueues_t
{
    static constexpr size_t kCapacity = 16;

    ErrorChannel_t *Channels[kCapacity] = {};
    size_t Stored                       = 0;
    size_t Overflow                     = 0;
};

thread_local HeldQueues_t t_HeldQueues;

void NoteLocked(ErrorChannel_t *channel)
{
    HeldQueues_t &held = t_HeldQueues;
    if (held.Stored < HeldQueues_t::kCapacity)
        held.Channels[held.Stored++] = channel;
    else
        ++held.Overflow;
}

void NoteUnlocked(ErrorChannel_t *channel)
{
    HeldQueues_t &held = t_HeldQueues;
    // Locks are normally released in reverse order, but a FrameScope_t may be released before a pump that was entered after it.
    for (size_t i = held.Stored; i > 0; --i)
    {
        if (held.Channels[i - 1] == channel)
        {
            for (size_t j = i; j < held.Stored; ++j)
                held.Channels[j - 1] = held.Channels[j];
            --held.Stored;
            return;
        }
    }

    if (held.Overflow > 0)
        --held.Overflow;
}

} // namespace

// ----- Queue implementation --------------------------------------------------------------------------------------------------------

class UiQueueImpl_t : public std::enable_shared_from_this<UiQueueImpl_t>
{
  public:
    UiQueueImpl_t()
        : _Errors(new ErrorChannel_t())
    {
    }

    ~UiQueueImpl_t()
    {
        // The owner calls Stop() before releasing the queue; this covers a queue that was never stopped.
        Stop();
        _Errors->Release();
    }

    UiQueueImpl_t(const UiQueueImpl_t &)            = delete;
    UiQueueImpl_t &operator=(const UiQueueImpl_t &) = delete;

    // ----- Execution lock ------------------------------------------------------------------------------------------------------------

    void LockExecution()
    {
        _ExecutionMutex.lock();
        _TakeOwnership();
    }

    bool TryLockExecution()
    {
        if (!_ExecutionMutex.try_lock())
            return false;

        _TakeOwnership();
        return true;
    }

    void UnlockExecution()
    {
        // Only the thread that holds the mutex gets here, so the depth needs no synchronization.
        NoteUnlocked(_Errors);
        if (--_LockDepth == 0)
            _Owner.store(std::thread::id(), std::memory_order_relaxed);

        _ExecutionMutex.unlock();
    }

    bool IsInUiThread() const
    {
        // Only a thread that holds the lock can have stored its own id.
        return _Owner.load(std::memory_order_relaxed) == std::this_thread::get_id();
    }

    void MarkFrameStart() { _LastFrameStart.store(NowTicks(), std::memory_order_relaxed); }

    bool IsFrameRecent(std::chrono::milliseconds idleFor) const
    {
        const int64_t last = _LastFrameStart.load(std::memory_order_relaxed);
        if (last == kNoFrame)
            return false;

        const auto elapsed = Clock_t::now().time_since_epoch() - Clock_t::duration(last);
        return elapsed < idleFor;
    }

    // True once Stop() has taken effect: it has returned or, from inside the queue, it was called. Post and friends refuse their work.
    bool IsStopped() const { return _Stopped.load(std::memory_order_acquire); }

    // True as soon as a Stop() has begun, possibly still waiting for the execution lock: no task may start from then on.
    bool IsStopRequested() const { return _StopRequested.load(std::memory_order_acquire); }

    // ----- Posting -------------------------------------------------------------------------------------------------------------------

    // Takes the ownership of the task and returns true, or returns false and leaves the task to the caller, when the queue is stopped.
    bool Post(IUiTask_t *task)
    {
        try
        {
            std::lock_guard<std::mutex> lock(_Mutex);
            if (IsStopped())
                return false;

            _Posted.push_back({task, Clock_t::now()});
            return true;
        }
        catch (...)
        {
            return false; // Out of memory.
        }
    }

    // Returns the state of the timer (one reference for the caller), or null when the queue is stopped (the task is then left to the caller).
    TimerState_t *PostDelayed(uint32_t delayMs, IUiTask_t *task)
    {
        TimerState_t *state = nullptr;
        try
        {
            state = new TimerState_t(weak_from_this());

            std::lock_guard<std::mutex> lock(_Mutex);
            if (!IsStopped())
            {
                state->Key = {Clock_t::now() + std::chrono::milliseconds(delayMs), _NextTimerId++};
                _Timers.emplace(state->Key, TimerEntry_t{task, state});
                state->AddRef(); // The reference of the timer map.
                return state;
            }
        }
        catch (...)
        {
            // Out of memory: nothing was queued.
        }

        if (state != nullptr)
            state->Release();
        return nullptr;
    }

    bool CancelTimer(TimerState_t &state)
    {
        {
            std::lock_guard<std::mutex> lock(_Mutex);
            // After Stop() every task was (or is about to be) destroyed by the queue.
            if (IsStopped() || state.Phase != TimerState_t::Phase_e::Pending)
                return false;

            auto it = _Timers.find(state.Key);
            if (it == _Timers.end())
                return false;

            // The task is not destroyed here (any thread may cancel): the next pump, or Stop(), destroys it under the execution lock.
            // Parking it in the graveyard before leaving the lock is what lets Stop() find it, however Cancel() and Stop() interleave.
            _Graveyard.push_back(it->second.Task);
            _Timers.erase(it);
            state.Phase = TimerState_t::Phase_e::Cancelled;
            state.Release(); // The reference of the timer map; the caller holds another one.
        }
        return true;
    }

    // ----- Pumps ---------------------------------------------------------------------------------------------------------------------

    size_t RunPending(Clock_t::duration budget)
    {
        if (IsStopRequested())
            return 0;

        LockExecution();
        const ExecutionGuard_t guard(*this);
        if (IsStopRequested())
            return 0;

        return Pump(budget);
    }

    size_t RunPendingIfIdle(std::chrono::milliseconds idleFor)
    {
        if (IsStopRequested() || IsFrameRecent(idleFor))
            return 0;

        if (!TryLockExecution())
            return 0;

        const ExecutionGuard_t guard(*this);
        // A frame may have started and ended between the first check and the lock.
        if (IsStopRequested() || IsFrameRecent(idleFor))
            return 0;

        return Pump(kIdlePumpBudget);
    }

    // Runs a task that is already in the queue (Dispatch, Invoke): the execution lock is held by the caller. Returns false when Run() threw.
    bool RunInline(IUiTask_t *task) { return RunTask(task); }

    // ----- Stop ----------------------------------------------------------------------------------------------------------------------

    void Stop()
    {
        // Tells the running pump (if any) to start nothing more: Stop then only waits for the task in progress, not for the rest of the pump.
        _StopRequested.store(true, std::memory_order_release);

        // Waits for the frame or task in progress; does not wait when this thread already holds the lock.
        LockExecution();
        const ExecutionGuard_t guard(*this);

        {
            // Once this section is over no Post or PostDelayed is in flight and later ones are refused; Cancel() finds nothing to cancel.
            std::lock_guard<std::mutex> lock(_Mutex);
            _Stopped.store(true, std::memory_order_release);
        }

        if (_PumpDepth > 0)
        {
            // Called by a task (or by the destructor of a task capture): the pump that is running destroys the pending tasks when it unwinds.
            _DrainRequested = true;
        }
        else
        {
            Drain();
        }
    }

    // ----- Errors --------------------------------------------------------------------------------------------------------------------

    // The returned pointer is borrowed from the queue; call AddRef() to keep it.
    ErrorChannel_t *Errors() const { return _Errors; }

  private:
    struct Posted_t
    {
        IUiTask_t *Task;
        Clock_t::time_point PostedAt;
    };

    struct TimerEntry_t
    {
        IUiTask_t *Task;
        TimerState_t *State; // Holds one reference.
    };

    // Everything the queue holds, taken out of it to be destroyed outside of the internal lock.
    struct Harvest_t
    {
        std::vector<IUiTask_t *> Tasks;
        std::vector<TimerState_t *> States;
    };

    // Releases the execution lock taken by LockExecution / TryLockExecution (and by EnterFrame) when leaving a scope.
    class ExecutionGuard_t
    {
      public:
        explicit ExecutionGuard_t(UiQueueImpl_t &queue)
            : _Queue(queue)
        {
        }

        ~ExecutionGuard_t() { _Queue.UnlockExecution(); }

        ExecutionGuard_t(const ExecutionGuard_t &)            = delete;
        ExecutionGuard_t &operator=(const ExecutionGuard_t &) = delete;

      private:
        UiQueueImpl_t &_Queue;
    };

    void _TakeOwnership()
    {
        NoteLocked(_Errors);
        if (_LockDepth++ == 0)
            _Owner.store(std::this_thread::get_id(), std::memory_order_relaxed);
    }

    // Takes the next task that is ready: the earliest of the first posted task and the first due timer (a posted task wins a tie).
    // The state of a timer that fires is returned in `firedTimer` (the caller releases it). Returns null when nothing is ready.
    IUiTask_t *_PopNext(TimerState_t *&firedTimer)
    {
        firedTimer = nullptr;

        std::lock_guard<std::mutex> lock(_Mutex);

        const auto now      = Clock_t::now();
        const bool timerDue = !_Timers.empty() && _Timers.begin()->first.Deadline <= now;

        if (timerDue && (_Posted.empty() || _Timers.begin()->first.Deadline < _Posted.front().PostedAt))
        {
            auto it           = _Timers.begin();
            IUiTask_t *task   = it->second.Task;
            firedTimer        = it->second.State;
            firedTimer->Phase = TimerState_t::Phase_e::Fired;
            _Timers.erase(it);
            return task;
        }

        if (!_Posted.empty())
        {
            IUiTask_t *task = _Posted.front().Task;
            _Posted.pop_front();
            return task;
        }

        return nullptr;
    }

    // Moves everything the queue holds into `harvest`.
    void _Harvest(Harvest_t &harvest)
    {
        std::lock_guard<std::mutex> lock(_Mutex);

        for (const Posted_t &posted : _Posted)
            harvest.Tasks.push_back(posted.Task);
        _Posted.clear();

        for (auto &entry : _Timers)
        {
            harvest.Tasks.push_back(entry.second.Task);
            harvest.States.push_back(entry.second.State);
        }
        _Timers.clear();

        harvest.Tasks.insert(harvest.Tasks.end(), _Graveyard.begin(), _Graveyard.end());
        _Graveyard.clear();
    }

    // Moves the tasks of the cancelled timers into `harvest`.
    void _HarvestGraveyard(Harvest_t &harvest)
    {
        std::lock_guard<std::mutex> lock(_Mutex);
        harvest.Tasks.swap(_Graveyard);
    }

    static void _Destroy(Harvest_t &harvest)
    {
        for (TimerState_t *state : harvest.States)
            state->Release();
        harvest.States.clear();

        // The destructors of the captures run here, with no internal lock held.
        for (IUiTask_t *task : harvest.Tasks)
            task->Destroy();
        harvest.Tasks.clear();
    }

    // Runs one task, then destroys it. The execution lock is held. Returns false when Run() threw.
    bool RunTask(IUiTask_t *task)
    {
        bool completed = true;
        try
        {
            task->Run();
        }
        catch (const std::exception &e)
        {
            completed = false;
            _Errors->Report(e.what());
        }
        catch (...)
        {
            completed = false;
            _Errors->Report("unknown exception");
        }

        // Destroy the captures now, while the lock is held.
        task->Destroy();
        return completed;
    }

    // Runs ready tasks until the budget is spent. The execution lock must be held.
    size_t Pump(Clock_t::duration budget)
    {
        const auto start             = Clock_t::now();
        const size_t executedAtStart = _Executed;

        ++_PumpDepth;

        {
            // Tasks of timers that were cancelled since the last pump.
            Harvest_t cancelled;
            _HarvestGraveyard(cancelled);
            _Destroy(cancelled);
        }

        while (!IsStopRequested() && !_DrainRequested)
        {
            TimerState_t *firedTimer = nullptr;
            IUiTask_t *task          = _PopNext(firedTimer);
            if (firedTimer != nullptr)
                firedTimer->Release();

            if (task == nullptr)
                break;

            if (IsStopRequested())
            {
                // A Stop() began while this pump was between two tasks: this one does not start.
                task->Destroy();
                break;
            }

            ++_Executed;
            RunTask(task);

            // At least one task runs per pump.
            if (Clock_t::now() - start >= budget)
                break;
        }

        --_PumpDepth;

        if (_PumpDepth == 0 && _DrainRequested)
            Drain();

        return _Executed - executedAtStart;
    }

    // Destroys every pending task without running it. The execution lock must be held and the queue stopped.
    void Drain()
    {
        // Tasks destroyed here may call Stop() again (through their captures): they only set the flag, and the loop picks it up.
        ++_PumpDepth;
        do
        {
            _DrainRequested = false;

            Harvest_t harvest;
            _Harvest(harvest);
            _Destroy(harvest);
        } while (_DrainRequested);
        --_PumpDepth;
    }

    ErrorChannel_t *const _Errors;

    std::recursive_mutex _ExecutionMutex;
    std::atomic<std::thread::id> _Owner{std::thread::id()};
    // The members below are only accessed by the thread that holds _ExecutionMutex.
    size_t _LockDepth    = 0;
    size_t _PumpDepth    = 0;
    size_t _Executed     = 0;
    bool _DrainRequested = false;

    std::atomic<int64_t> _LastFrameStart{kNoFrame};
    std::atomic<bool> _StopRequested{false};
    std::atomic<bool> _Stopped{false};

    // Guards what follows. Never held while a task runs or is destroyed. _Stopped only changes with it held, which makes "refuse after Stop" exact.
    std::mutex _Mutex;
    std::deque<Posted_t> _Posted;
    std::map<TimerKey_t, TimerEntry_t> _Timers;
    std::vector<IUiTask_t *> _Graveyard; // Tasks of cancelled timers, destroyed by the next pump or by Stop().
    uint64_t _NextTimerId = 1;
};

// Opaque holder shared by UiQueue_t and FrameScope_t: owns one reference of the implementation.
class UiQueueRef_t
{
  public:
    explicit UiQueueRef_t(std::shared_ptr<UiQueueImpl_t> impl)
        : Impl(std::move(impl))
    {
    }

    std::shared_ptr<UiQueueImpl_t> Impl;
};

namespace
{

// Task of UiQueue_t::Invoke(IUiTask_t*, uint32_t): wraps the caller's task and lets the caller wait for it.
class WaitedTask_t final : public IUiTask_t
{
  public:
    enum class Phase_e
    {
        Pending,
        Running,
        Finished,
        Dropped,
        Cancelled,
    };

    struct Sync_t
    {
        std::mutex Mutex;
        std::condition_variable Condition;
        Phase_e Phase = Phase_e::Pending;
    };

    WaitedTask_t(IUiTask_t *inner, std::shared_ptr<Sync_t> sync, ErrorReporter_t reporter)
        : _Inner(inner)
        , _Sync(std::move(sync))
        , _Reporter(std::move(reporter))
    {
    }

    void Run() override
    {
        {
            std::lock_guard<std::mutex> lock(_Sync->Mutex);
            if (_Sync->Phase != Phase_e::Pending)
                return; // The caller gave up.
            _Sync->Phase = Phase_e::Running;
        }

        Phase_e result = Phase_e::Finished;
        try
        {
            _Inner->Run();
        }
        catch (...)
        {
            result = Phase_e::Dropped;
            ReportCurrentException(_Reporter);
        }

        {
            std::lock_guard<std::mutex> lock(_Sync->Mutex);
            _Sync->Phase = result;
        }
        _Sync->Condition.notify_all();
    }

    void Destroy() override
    {
        {
            std::lock_guard<std::mutex> lock(_Sync->Mutex);
            if (_Sync->Phase == Phase_e::Pending)
                _Sync->Phase = Phase_e::Dropped;
        }
        _Sync->Condition.notify_all();

        _Inner->Destroy();
        delete this;
    }

  private:
    ~WaitedTask_t() = default;

    IUiTask_t *_Inner;
    std::shared_ptr<Sync_t> _Sync;
    ErrorReporter_t _Reporter;
};

} // namespace

} // namespace Details

// ----- TimerHandle_t ---------------------------------------------------------------------------------------------------------------

TimerHandle_t::TimerHandle_t() = default;

TimerHandle_t::TimerHandle_t(Details::TimerState_t *state)
    : _State(state)
{
}

TimerHandle_t::TimerHandle_t(const TimerHandle_t &other)
    : _State(other._State)
{
    if (_State != nullptr)
        _State->AddRef();
}

TimerHandle_t::TimerHandle_t(TimerHandle_t &&other) noexcept
    : _State(other._State)
{
    other._State = nullptr;
}

TimerHandle_t &TimerHandle_t::operator=(const TimerHandle_t &other)
{
    if (this != &other)
    {
        Details::TimerState_t *state = other._State;
        if (state != nullptr)
            state->AddRef();
        if (_State != nullptr)
            _State->Release();
        _State = state;
    }
    return *this;
}

TimerHandle_t &TimerHandle_t::operator=(TimerHandle_t &&other) noexcept
{
    if (this != &other)
    {
        if (_State != nullptr)
            _State->Release();
        _State       = other._State;
        other._State = nullptr;
    }
    return *this;
}

TimerHandle_t::~TimerHandle_t()
{
    if (_State != nullptr)
        _State->Release();
}

bool TimerHandle_t::Cancel() const
{
    if (_State == nullptr)
        return false;

    // The lock keeps the implementation alive for the duration of the call.
    auto queue = _State->Queue.lock();
    return queue != nullptr && queue->CancelTimer(*_State);
}

// ----- FrameScope_t ----------------------------------------------------------------------------------------------------------------

FrameScope_t::FrameScope_t() = default;

FrameScope_t::FrameScope_t(Details::UiQueueRef_t *queue)
    : _Queue(queue)
{
}

FrameScope_t::FrameScope_t(FrameScope_t &&other) noexcept
    : _Queue(other._Queue)
{
    other._Queue = nullptr;
}

FrameScope_t &FrameScope_t::operator=(FrameScope_t &&other) noexcept
{
    if (this != &other)
    {
        Release();
        _Queue       = other._Queue;
        other._Queue = nullptr;
    }
    return *this;
}

FrameScope_t::~FrameScope_t()
{
    Release();
}

void FrameScope_t::Release()
{
    if (_Queue != nullptr)
    {
        auto *queue = _Queue;
        _Queue      = nullptr;

        // Unlock first, then drop the reference: releasing the last reference to the queue must not happen while the lock is held.
        queue->Impl->UnlockExecution();
        delete queue;
    }
}

// ----- UiQueue_t -------------------------------------------------------------------------------------------------------------------

UiQueue_t::UiQueue_t()
    : _Queue(new Details::UiQueueRef_t(std::make_shared<Details::UiQueueImpl_t>()))
{
}

UiQueue_t::~UiQueue_t()
{
    // This object stays usable while Stop() runs, because the destructor of what a pending task captured may still call it.
    // The local reference keeps the implementation alive until Stop() has returned.
    std::shared_ptr<Details::UiQueueImpl_t> impl = _Queue->Impl;
    impl->Stop();
    delete _Queue;
    _Queue = nullptr;
}

bool UiQueue_t::Post(IUiTask_t *task)
{
    if (task == nullptr)
        return false;

    if (_Queue->Impl->Post(task))
        return true;

    task->Destroy();
    return false;
}

bool UiQueue_t::Dispatch(IUiTask_t *task)
{
    if (task == nullptr)
        return false;

    if (IsStopped())
    {
        task->Destroy();
        return false;
    }

    if (!IsInUiThread())
        return Post(task);

    // The task may destroy the queue: do not touch `this` afterwards.
    std::shared_ptr<Details::UiQueueImpl_t> impl = _Queue->Impl;
    impl->RunInline(task);
    return true;
}

TimerHandle_t UiQueue_t::PostDelayed(uint32_t delayMs, IUiTask_t *task)
{
    if (task == nullptr)
        return TimerHandle_t();

    Details::TimerState_t *state = _Queue->Impl->PostDelayed(delayMs, task);
    if (state == nullptr)
    {
        task->Destroy(); // Stopped.
        return TimerHandle_t();
    }

    return TimerHandle_t(state);
}

bool UiQueue_t::Invoke(IUiTask_t *task, uint32_t timeoutMs)
{
    if (task == nullptr)
        return false;

    if (IsStopped())
    {
        task->Destroy();
        return false;
    }

    std::shared_ptr<Details::UiQueueImpl_t> impl = _Queue->Impl;

    if (IsInUiThread())
        return impl->RunInline(task);

    using Waited_t = Details::WaitedTask_t;
    auto sync      = std::make_shared<Waited_t::Sync_t>();

    // If the queue refuses the task (stopped), it is destroyed on the spot, which marks the sync as dropped.
    if (!Post(new Waited_t(task, sync, _MakeReporter())))
        return false;

    std::unique_lock<std::mutex> lock(sync->Mutex);
    const bool done = sync->Condition.wait_for(
        lock,
        std::chrono::milliseconds(timeoutMs),
        [&sync]() { return sync->Phase != Waited_t::Phase_e::Pending && sync->Phase != Waited_t::Phase_e::Running; });

    if (!done)
    {
        if (sync->Phase == Waited_t::Phase_e::Pending)
            sync->Phase = Waited_t::Phase_e::Cancelled;
        return false;
    }

    return sync->Phase == Waited_t::Phase_e::Finished;
}

size_t UiQueue_t::RunPending(uint32_t budgetUs)
{
    // A task may destroy the queue: the local reference keeps the implementation alive until the pump has unwound.
    std::shared_ptr<Details::UiQueueImpl_t> impl = _Queue->Impl;
    return impl->RunPending(std::chrono::microseconds(budgetUs));
}

size_t UiQueue_t::RunPendingIfIdle(uint32_t idleForMs)
{
    std::shared_ptr<Details::UiQueueImpl_t> impl = _Queue->Impl;
    return impl->RunPendingIfIdle(std::chrono::milliseconds(idleForMs));
}

FrameScope_t UiQueue_t::EnterFrame()
{
    auto &impl = _Queue->Impl;
    impl->LockExecution();
    if (!impl->IsStopped())
        impl->MarkFrameStart();

    try
    {
        return FrameScope_t(new Details::UiQueueRef_t(impl));
    }
    catch (...)
    {
        impl->UnlockExecution();
        throw;
    }
}

bool UiQueue_t::IsInUiThread() const
{
    return _Queue->Impl->IsInUiThread();
}

void UiQueue_t::AssertInUiThread() const
{
    assert(IsInUiThread() && "UiQueue_t: this code must run in the UI queue (inside a frame or a task)");
}

bool UiQueue_t::IsStopped() const
{
    return _Queue->Impl->IsStopped();
}

void UiQueue_t::Stop()
{
    std::shared_ptr<Details::UiQueueImpl_t> impl = _Queue->Impl;
    impl->Stop();
}

void UiQueue_t::SetErrorCallback(UiQueueErrorCallback_t callback, void *userData)
{
    _Queue->Impl->Errors()->Set(callback, userData);
}

void UiQueue_t::ReportError(const char *message) const
{
    _Queue->Impl->Errors()->Report(message);
}

Details::ErrorReporter_t UiQueue_t::_MakeReporter() const
{
    Details::ErrorChannel_t *channel = _Queue->Impl->Errors();
    channel->AddRef();
    return Details::ErrorReporter_t(channel);
}

bool IsInAnyUiQueue()
{
    const Details::HeldQueues_t &held = Details::t_HeldQueues;
    return held.Stored + held.Overflow > 0;
}

void AssertInAnyUiQueue()
{
    assert(IsInAnyUiQueue() && "OverlayUi: this code must run in a UI queue (inside a frame or a task)");
}

void ReportUiError(const char *message)
{
    const Details::HeldQueues_t &held = Details::t_HeldQueues;
    if (held.Stored > 0)
    {
        held.Channels[held.Stored - 1]->Report(message);
        return;
    }

    OVERLAYUI_ERROR("OverlayUi: error outside of any UI queue: %s", message == nullptr ? "" : message);
}

} // namespace OverlayUi
