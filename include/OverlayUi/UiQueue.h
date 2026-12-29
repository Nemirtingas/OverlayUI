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

#pragma once

// The standard headers below are used by the inline function templates only (they are compiled in the host, from the host's own standard library).
// No standard library type appears in a non template declaration of this header: nothing of the standard library crosses the boundary between
// the code of the library and the code of its host.
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <type_traits>
#include <utility>

// Execution model
// ---------------
// A UiQueue_t serializes everything that touches the state of the UI. Any thread may post work; at most one thread at a time executes it.
// That thread is the one that holds the *execution lock* of the queue. It takes the lock either
//  - for the duration of a frame, through EnterFrame(), or
//  - for the duration of one pump, through RunPending() or RunPendingIfIdle().
// "In the queue" means "the current thread holds the execution lock": IsInUiThread() is true during a frame and while a task runs.
// The execution lock is recursive, so a thread that holds a frame may call RunPending() without deadlocking.
//
// Tasks must only modify UI state. They must not call ImGui or the renderer.
//
// Ownership of the work
// ---------------------
// The queue executes IUiTask_t objects. A task is allocated by the host and destroyed by the host, through IUiTask_t::Destroy(): the queue never
// deletes it. For every task handed to the queue, Run() is called at most once and then Destroy() is called exactly once, whatever happens to it:
// executed, refused because the queue is stopped, cancelled, skipped, or destroyed by Stop().
// The function templates (Post(F&&), Dispatch(F&&), PostDelayed(delay, F&&), Invoke(F&&, timeout)) wrap a callable in such a task, allocated with
// `new` and released with `delete` in the host's code, so a lambda can be posted directly.
//
// Durations
// ---------
// The non template methods take plain integers: RunPending() microseconds, everything else milliseconds. Overloads that take any std::chrono::duration
// are provided for convenience; they convert in the host's code (rounding up, clamping negative values to 0 and huge ones to the maximum of uint32_t).
//
// Threads
// -------
// Methods are callable from any thread unless their documentation says otherwise.

namespace OverlayUi
{

class UiQueue_t;

// A unit of work for UiQueue_t. Implemented by the host.
class IUiTask_t
{
  public:
    // Executes the task, in the queue. Called at most once. It must not throw: an exception that escapes is caught by the queue and reported to the error
    // callback, but an exception must not cross the boundary between the host and the library (the function templates of UiQueue_t catch for you).
    virtual void Run() = 0;

    // Releases the task. Called exactly once, from any thread, never with an internal lock of the queue held (the destructor of what the task captured
    // may therefore call the queue). The task is not used by the queue afterwards. It is typically `delete this`.
    virtual void Destroy() = 0;

  protected:
    // Not public: the task is never destroyed by deleting a pointer to the interface; the owner calls Destroy().
    ~IUiTask_t() = default;
};

// Receives the message of an error that happened in a task (see UiQueue_t::SetErrorCallback).
typedef void (*UiQueueErrorCallback_t)(const char *message, void *userData);

namespace Details
{

// Opaque, implemented by the library.
class UiQueueRef_t;
class TimerState_t;
class ErrorChannel_t;

// Reference to the error callback of a queue. It stays valid after the queue is destroyed (the report is then logged), which lets a task report an
// error even when its handler destroyed the queue. Copyable.
class ErrorReporter_t
{
  public:
    ErrorReporter_t(const ErrorReporter_t &other);
    ErrorReporter_t(ErrorReporter_t &&other) noexcept;
    ErrorReporter_t &operator=(const ErrorReporter_t &other);
    ErrorReporter_t &operator=(ErrorReporter_t &&other) noexcept;
    ~ErrorReporter_t();

    // Delivers the message to the error callback of the queue, or logs it when there is none. Does not throw.
    void Report(const char *message) const;

  private:
    friend class OverlayUi::UiQueue_t;

    // Adopts one reference of the channel.
    explicit ErrorReporter_t(ErrorChannel_t *channel);

    ErrorChannel_t *_Channel = nullptr;
};

// Reports the exception being handled. Call it from a catch block only.
inline void ReportCurrentException(const ErrorReporter_t &reporter) noexcept
{
    try
    {
        throw;
    }
    catch (const std::exception &e)
    {
        reporter.Report(e.what());
    }
    catch (...)
    {
        reporter.Report("unknown exception");
    }
}

// Converts a duration to a number of `Unit`, as a uint32_t: rounded up, 0 for a negative duration, the maximum for a duration that does not fit.
template <typename Unit, typename Rep, typename Period>
uint32_t ClampDuration(std::chrono::duration<Rep, Period> duration)
{
    constexpr uint32_t kMax = (std::numeric_limits<uint32_t>::max)();

    if (duration <= duration.zero())
        return 0;

    // Compared as a floating point number first so that a huge duration cannot overflow the integer conversion below.
    if (!(std::chrono::duration<double, typename Unit::period>(duration).count() < static_cast<double>(kMax)))
        return kMax;

    return static_cast<uint32_t>(std::chrono::ceil<Unit>(duration).count());
}

// Result of UiQueue_t::Invoke: the value of the callable, or an empty optional. For a callable that returns void: true when it was executed.
template <typename R>
struct InvokeResult_t
{
    using Type_t = std::optional<R>;
};

template <>
struct InvokeResult_t<void>
{
    using Type_t = bool;
};

// Stored in place of a value when the callable returns void.
struct InvokeVoid_t
{
};

// State shared between the thread that calls Invoke and the task it posts. Allocated and used by the host's code only.
template <typename R>
struct InvokeState_t
{
    enum class Phase_e
    {
        Pending,   // Posted, not started.
        Running,   // The task is executing the callable.
        Finished,  // The callable returned; Value is set.
        Dropped,   // The callable threw, or the task was destroyed without being executed.
        Cancelled, // The caller gave up before the task started: the callable will never run.
    };

    std::mutex Mutex;
    std::condition_variable Condition;
    Phase_e Phase = Phase_e::Pending;
    std::optional<std::conditional_t<std::is_void_v<R>, InvokeVoid_t, R>> Value;
};

// Task that runs a callable (Post, Dispatch, PostDelayed). Allocated by the host, released by the host.
template <typename Callable_t>
class CallableTask_t final : public IUiTask_t
{
  public:
    template <typename F>
    CallableTask_t(F &&callable, ErrorReporter_t reporter)
        : _Callable(std::forward<F>(callable))
        , _Reporter(std::move(reporter))
    {
    }

    void Run() override
    {
        try
        {
            _Callable();
        }
        catch (...)
        {
            ReportCurrentException(_Reporter);
        }
    }

    void Destroy() override { delete this; }

  private:
    ~CallableTask_t() = default;

    Callable_t _Callable;
    ErrorReporter_t _Reporter;
};

// Task of UiQueue_t::Invoke. Allocated by the host, released by the host.
template <typename Callable_t, typename R>
class InvokeTask_t final : public IUiTask_t
{
  public:
    using State_t = InvokeState_t<R>;

    template <typename F>
    InvokeTask_t(F &&callable, std::shared_ptr<State_t> state, ErrorReporter_t reporter)
        : _Callable(std::forward<F>(callable))
        , _State(std::move(state))
        , _Reporter(std::move(reporter))
    {
    }

    void Run() override
    {
        {
            std::lock_guard<std::mutex> lock(_State->Mutex);
            if (_State->Phase != State_t::Phase_e::Pending)
                return; // The caller gave up.
            _State->Phase = State_t::Phase_e::Running;
        }

        try
        {
            if constexpr (std::is_void_v<R>)
            {
                _Callable();
                _State->Value.emplace();
            }
            else
            {
                _State->Value.emplace(_Callable());
            }
        }
        catch (...)
        {
            _SetPhase(State_t::Phase_e::Dropped);
            ReportCurrentException(_Reporter);
            return;
        }

        _SetPhase(State_t::Phase_e::Finished);
    }

    void Destroy() override
    {
        // A task that never ran releases the caller that waits for it.
        {
            std::lock_guard<std::mutex> lock(_State->Mutex);
            if (_State->Phase == State_t::Phase_e::Pending)
                _State->Phase = State_t::Phase_e::Dropped;
        }
        _State->Condition.notify_all();

        delete this;
    }

  private:
    ~InvokeTask_t() = default;

    void _SetPhase(typename State_t::Phase_e phase)
    {
        {
            std::lock_guard<std::mutex> lock(_State->Mutex);
            _State->Phase = phase;
        }
        _State->Condition.notify_all();
    }

    Callable_t _Callable;
    std::shared_ptr<State_t> _State;
    ErrorReporter_t _Reporter;
};

// SFINAE helper: the function templates of UiQueue_t only accept a callable object, never a pointer to a task.
template <typename F, typename R>
using EnableIfCallable_t = std::enable_if_t<std::is_invocable_v<std::decay_t<F> &>, R>;

} // namespace Details

// Cancels a delayed task. Copyable and movable; a default constructed handle is empty and cancelling it does nothing.
// A handle stays valid after the queue is destroyed.
class TimerHandle_t
{
  public:
    TimerHandle_t();
    TimerHandle_t(const TimerHandle_t &other);
    TimerHandle_t(TimerHandle_t &&other) noexcept;
    TimerHandle_t &operator=(const TimerHandle_t &other);
    TimerHandle_t &operator=(TimerHandle_t &&other) noexcept;
    ~TimerHandle_t();

    // Prevents the task from running if it has not started. Callable from any thread, any number of times, on any copy of the handle.
    // Returns true when this call prevented the execution. Returns false, with no other effect, when the task already ran (or is running), was already
    // cancelled, was destroyed by Stop(), when the queue was stopped or no longer exists, or when the handle is empty. Does not wait for anything.
    // The cancelled task is not destroyed by this call: IUiTask_t::Destroy() is called the next time the queue is pumped, or by Stop().
    bool Cancel() const;

  private:
    friend class UiQueue_t;

    // Adopts one reference of the state.
    explicit TimerHandle_t(Details::TimerState_t *state);

    Details::TimerState_t *_State = nullptr;
};

// Keeps the execution lock of a queue for its lifetime. Returned by UiQueue_t::EnterFrame().
// Movable, not copyable. It must be destroyed (or released) on the thread that created it. It keeps the queue implementation alive:
// it may outlive the UiQueue_t object, for instance when a task destroys the queue during a frame.
class FrameScope_t
{
  public:
    FrameScope_t();
    FrameScope_t(FrameScope_t &&other) noexcept;
    FrameScope_t &operator=(FrameScope_t &&other) noexcept;
    FrameScope_t(const FrameScope_t &)            = delete;
    FrameScope_t &operator=(const FrameScope_t &) = delete;
    ~FrameScope_t();

    // Releases the execution lock before the end of the scope. Does nothing on an empty or already released scope.
    void Release();

  private:
    friend class UiQueue_t;

    // Adopts the reference; the execution lock is already held.
    explicit FrameScope_t(Details::UiQueueRef_t *queue);

    Details::UiQueueRef_t *_Queue = nullptr;
};

class UiQueue_t
{
  public:
    UiQueue_t();
    // Calls Stop(). The queue may be destroyed from one of its own tasks or from the thread that holds a frame.
    ~UiQueue_t();

    UiQueue_t(const UiQueue_t &)            = delete;
    UiQueue_t &operator=(const UiQueue_t &) = delete;

    // ----- Tasks ---------------------------------------------------------------------------------------------------------------------

    // Queues the task and takes its ownership. Any thread. Tasks posted by one thread run in the order they were posted.
    // The task runs later, on the thread that pumps the queue; never inline, even from inside the queue.
    // Returns false when the queue is stopped (or `task` is null): the task is then destroyed, unexecuted, before the call returns.
    bool Post(IUiTask_t *task);

    // Runs the task immediately when the caller is already in the queue (during a frame or a task); otherwise behaves like Post().
    // Returns false when the queue is stopped, also when called from inside the queue: the task is destroyed, unexecuted.
    bool Dispatch(IUiTask_t *task);

    // Queues the task once `delayMs` milliseconds have elapsed. Any thread. The deadline only makes the task eligible: it runs when a pump
    // (RunPending, RunPendingIfIdle) finds it due, so it can run later than the deadline but never sooner. A due timer and a posted task are served in
    // the order in which they became ready (the deadline of the timer, the time of the post), so neither starves the other.
    // Returns an empty handle when the queue is stopped (or `task` is null): the task is then destroyed, unexecuted.
    TimerHandle_t PostDelayed(uint32_t delayMs, IUiTask_t *task);

    // Runs the task in the queue and waits for it.
    //  - Called from inside the queue: runs the task inline, then destroys it.
    //  - Called from another thread: posts the task and waits at most `timeoutMs` milliseconds. The queue must be pumped meanwhile by another thread.
    //    A timeout cancels the task when it has not started (Run() is never called; it is destroyed when the queue next reaches it, or by Stop()) but
    //    cannot interrupt a task that is already running.
    // Returns true when Run() ran to completion; false on timeout, when the queue is stopped (immediately, without waiting; the task is destroyed),
    // or when `task` is null. After a timeout the task may still be running or be destroyed later, by the queue, from any thread.
    bool Invoke(IUiTask_t *task, uint32_t timeoutMs);

    // Convenience templates: the callable is moved (or copied) into a task allocated with `new` in the host's code and released by Destroy() in the
    // host's code. The task catches every exception of the callable and reports it with ReportError() (the message of what() for a std::exception,
    // "unknown exception" otherwise): nothing is thrown into the queue. The return value of the callable is ignored. Same contracts as the methods
    // above, including the return value. They accept callable objects only; a task pointer selects the non template overload.
    template <typename F>
    Details::EnableIfCallable_t<F, bool> Post(F &&callable);

    template <typename F>
    Details::EnableIfCallable_t<F, bool> Dispatch(F &&callable);

    template <typename F>
    Details::EnableIfCallable_t<F, TimerHandle_t> PostDelayed(uint32_t delayMs, F &&callable);

    template <typename Rep, typename Period, typename F>
    Details::EnableIfCallable_t<F, TimerHandle_t> PostDelayed(std::chrono::duration<Rep, Period> delay, F &&callable);

    // Runs `callable` in the queue and returns its result.
    //  - Called from inside the queue: runs it inline.
    //  - Called from another thread: copies it into a task, posts it and waits at most `timeoutMs` milliseconds. The queue must be pumped meanwhile by
    //    another thread. What the callable captures by reference must outlive the call *only if* it can still be running after a timeout:
    //    a timeout cancels the callable when it has not started (it never runs) but cannot interrupt it when it is already running; its result is
    //    then discarded. The state shared with the task is owned by the task and by this call, so nothing dangles.
    // Returns std::optional<R> holding the result of the callable, or an empty optional when the timeout elapsed, when the callable threw, or when the
    // queue is stopped (immediately, without waiting). For a callable returning void the result is a bool: true when it ran to completion.
    // An exception thrown by the callable is reported with ReportError() like any task exception; it never reaches the caller.
    // Never call it from a thread that is expected to pump the queue without holding the execution lock: nothing would run the callable, it would time out.
    template <typename F>
    auto Invoke(F &&callable, uint32_t timeoutMs) -> typename Details::InvokeResult_t<std::invoke_result_t<std::decay_t<F> &>>::Type_t;

    template <typename F, typename Rep, typename Period>
    auto Invoke(F &&callable, std::chrono::duration<Rep, Period> timeout) -> typename Details::InvokeResult_t<std::invoke_result_t<std::decay_t<F> &>>::Type_t;

    // ----- Pumps ---------------------------------------------------------------------------------------------------------------------

    // Frame pump. Takes the execution lock (waits if another thread holds it; recursive when the caller already holds it, for instance under
    // EnterFrame()), then runs ready tasks. At least one ready task is run if there is one; the pump then stops as soon as `budgetUs` microseconds have
    // elapsed, so a task that keeps reposting itself cannot hold the frame. Tasks that were posted but not run stay queued for the next pump.
    // Returns the number of tasks executed. Does nothing after Stop().
    size_t RunPending(uint32_t budgetUs);

    // Fallback pump for when no frame is rendered. Does nothing, and does not wait, when a frame started less than `idleForMs` milliseconds ago
    // (see EnterFrame) or when another thread holds the execution lock. Otherwise runs ready tasks for at most 50 ms. Intended for a thread other than
    // the render thread. Returns the number of tasks executed. Does nothing after Stop().
    size_t RunPendingIfIdle(uint32_t idleForMs);

    template <typename Rep, typename Period>
    size_t RunPending(std::chrono::duration<Rep, Period> budget)
    {
        return RunPending(Details::ClampDuration<std::chrono::microseconds>(budget));
    }

    template <typename Rep, typename Period>
    size_t RunPendingIfIdle(std::chrono::duration<Rep, Period> idleFor)
    {
        return RunPendingIfIdle(Details::ClampDuration<std::chrono::milliseconds>(idleFor));
    }

    // Takes the execution lock (waits if another thread holds it) and records the start time of the frame. The lock is held until the returned scope
    // is destroyed. After Stop() it still returns a valid scope (so IsInUiThread() stays accurate) but the queue runs nothing and the time is not recorded.
    [[nodiscard]] FrameScope_t EnterFrame();

    // ----- State ---------------------------------------------------------------------------------------------------------------------

    // True when the calling thread holds the execution lock. Lock free and cheap; false for any thread after the lock was released.
    bool IsInUiThread() const;

    // Asserts IsInUiThread(). Compiled out when NDEBUG is defined when the library is built.
    void AssertInUiThread() const;

    // True once Stop() was called and took effect: after it returned, or, when called from inside the queue, once it was called.
    bool IsStopped() const;

    // Stops the queue for good.
    //  - From a thread outside the queue: waits for the running task or frame to finish (it takes the execution lock). A pump running on
    //    another thread does not start any further task: it ends after the task it is executing.
    //  - From inside the queue (a task or a frame): does not wait and does not deadlock. The task or frame in progress completes normally;
    //    the pending tasks are destroyed as soon as the current pump is done (immediately when called from a frame outside any pump).
    // It then destroys the pending tasks and timers, cancelled or not, without running them: when it returns (or, from inside the queue, after the current
    // task returns) IUiTask_t::Destroy() has been called for every task the queue holds, except the one being executed, which is destroyed when it ends.
    // Afterwards Post, Dispatch, PostDelayed and Invoke refuse their work (and destroy it), RunPending and RunPendingIfIdle return 0 and
    // TimerHandle_t::Cancel does nothing. Calling it again is harmless. Tasks are destroyed under the execution lock, normally by the thread that calls
    // Stop(); do not call it while holding a lock that the destructor of a task needs.
    void Stop();

    // ----- Errors --------------------------------------------------------------------------------------------------------------------

    // Sets the function that receives the errors of tasks (an exception caught by the function templates or by the queue itself). Any thread; the new
    // function applies to errors reported afterwards. It is called in the queue, without any internal lock held, so it may be running on the pumping thread
    // while this call returns: `userData` must stay valid until Stop() has returned or the queue is destroyed. An exception thrown by the callback is
    // logged and dropped. Without callback (nullptr) the message is logged with OVERLAYUI_ERROR.
    void SetErrorCallback(UiQueueErrorCallback_t callback, void *userData);

    // Delivers a message to the error callback, as if a task had failed. Any thread. Used by the function templates.
    void ReportError(const char *message) const;

  private:
    Details::ErrorReporter_t _MakeReporter() const;

    Details::UiQueueRef_t *_Queue = nullptr;
};

// ----- Thread marker --------------------------------------------------------------------------------------------------------------
// Lets code that does not know the queue (the ViewModels, the bindings, the controls) check that it runs in one. A thread is "in a queue" while it holds
// the execution lock of any UiQueue_t: during a frame (EnterFrame), a pump (RunPending, RunPendingIfIdle) and an inline task (Dispatch, Invoke).
// Lock free (a thread_local counter maintained by the queue). Callable from any thread.

// True when the calling thread holds the execution lock of at least one UiQueue_t.
bool IsInAnyUiQueue();

// Asserts IsInAnyUiQueue(). Compiled out when NDEBUG is defined when the library is built.
void AssertInAnyUiQueue();

// Delivers a message to the error callback of the queue the calling thread is in (the most recent one when it holds several), as
// UiQueue_t::ReportError() does; logs it with OVERLAYUI_ERROR when the thread is in no queue. Used to report the exceptions thrown by the code of the host
// (getters, setters, commands) without a reference to the queue. Does not throw.
void ReportUiError(const char *message);

namespace Details
{

// Reports the exception being handled with ReportUiError(). Call it from a catch block only.
inline void ReportCurrentUiException() noexcept
{
    try
    {
        throw;
    }
    catch (const std::exception &e)
    {
        ReportUiError(e.what());
    }
    catch (...)
    {
        ReportUiError("unknown exception");
    }
}

} // namespace Details

// ----- Function templates ---------------------------------------------------------------------------------------------------------------

template <typename F>
Details::EnableIfCallable_t<F, bool> UiQueue_t::Post(F &&callable)
{
    return Post(static_cast<IUiTask_t *>(new Details::CallableTask_t<std::decay_t<F>>(std::forward<F>(callable), _MakeReporter())));
}

template <typename F>
Details::EnableIfCallable_t<F, bool> UiQueue_t::Dispatch(F &&callable)
{
    return Dispatch(static_cast<IUiTask_t *>(new Details::CallableTask_t<std::decay_t<F>>(std::forward<F>(callable), _MakeReporter())));
}

template <typename F>
Details::EnableIfCallable_t<F, TimerHandle_t> UiQueue_t::PostDelayed(uint32_t delayMs, F &&callable)
{
    return PostDelayed(delayMs, static_cast<IUiTask_t *>(new Details::CallableTask_t<std::decay_t<F>>(std::forward<F>(callable), _MakeReporter())));
}

template <typename Rep, typename Period, typename F>
Details::EnableIfCallable_t<F, TimerHandle_t> UiQueue_t::PostDelayed(std::chrono::duration<Rep, Period> delay, F &&callable)
{
    return PostDelayed(Details::ClampDuration<std::chrono::milliseconds>(delay), std::forward<F>(callable));
}

template <typename F, typename Rep, typename Period>
auto UiQueue_t::Invoke(F &&callable, std::chrono::duration<Rep, Period> timeout) -> typename Details::InvokeResult_t<std::invoke_result_t<std::decay_t<F> &>>::Type_t
{
    return Invoke(std::forward<F>(callable), Details::ClampDuration<std::chrono::milliseconds>(timeout));
}

template <typename F>
auto UiQueue_t::Invoke(F &&callable, uint32_t timeoutMs) -> typename Details::InvokeResult_t<std::invoke_result_t<std::decay_t<F> &>>::Type_t
{
    using Callable_t = std::decay_t<F>;
    using R          = std::invoke_result_t<Callable_t &>;
    static_assert(!std::is_reference_v<R>, "UiQueue_t::Invoke: the callable must return a value or void, not a reference");
    using State_t = Details::InvokeState_t<R>;

    if (IsStopped())
        return {};

    if (IsInUiThread())
    {
        try
        {
            if constexpr (std::is_void_v<R>)
            {
                callable();
                return true;
            }
            else
            {
                return std::optional<R>(callable());
            }
        }
        catch (...)
        {
            Details::ReportCurrentException(_MakeReporter());
            return {};
        }
    }

    auto state = std::make_shared<State_t>();

    // If the queue refuses the task (stopped), it is destroyed on the spot, which marks the state as dropped.
    if (!Post(static_cast<IUiTask_t *>(new Details::InvokeTask_t<Callable_t, R>(std::forward<F>(callable), state, _MakeReporter()))))
        return {};

    std::unique_lock<std::mutex> lock(state->Mutex);
    const bool done = state->Condition.wait_for(
        lock,
        std::chrono::milliseconds(timeoutMs),
        [&state]() { return state->Phase != State_t::Phase_e::Pending && state->Phase != State_t::Phase_e::Running; });

    if (!done)
    {
        if (state->Phase == State_t::Phase_e::Pending)
            state->Phase = State_t::Phase_e::Cancelled;
        return {};
    }

    if (state->Phase != State_t::Phase_e::Finished)
        return {};

    if constexpr (std::is_void_v<R>)
        return true;
    else
        return std::move(state->Value);
}

} // namespace OverlayUi
