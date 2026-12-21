// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/renderer/webui_jank_monitor.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/sequence_checker.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/synchronization/lock.h"
#include "base/task/current_thread.h"
#include "base/task/single_thread_task_runner.h"
#include "base/thread_annotations.h"
#include "base/threading/thread.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "gin/converter.h"
#include "v8/include/v8-debug.h"
#include "v8/include/v8-isolate.h"
#include "v8/include/v8-local-handle.h"
#include "v8/include/v8-primitive.h"

namespace content {

namespace {

// Tracks the live `WebUIJankMonitor` on the current renderer main (JS) thread
// so `WebUIJankMonitor::OnInterrupt()` can locate it without dereferencing a
// potentially stale `void*` data pointer after destruction. `thread_local`
// keeps in-process renderer threads isolated under `--single-process`.
constinit thread_local WebUIJankMonitor* g_active_monitor = nullptr;

void RecordInterruptResult(WebUIJankMonitor::InterruptResult result) {
  base::UmaHistogramEnumeration("WebUI.JankMonitor.InterruptResult", result);
}

std::vector<std::string> FormatStackTrace(
    v8::Isolate* isolate,
    v8::Local<v8::StackTrace> stack_trace) {
  const int frame_count = stack_trace->GetFrameCount();
  TRACE_EVENT("renderer", "WebUIJankMonitor::FormatStackTrace", "frame_count",
              frame_count);
  std::vector<std::string> formatted_frames;
  formatted_frames.reserve(frame_count);
  for (int i = 0; i < frame_count; ++i) {
    v8::Local<v8::StackFrame> frame = stack_trace->GetFrame(isolate, i);
    std::string fn_name = gin::V8ToString(isolate, frame->GetFunctionName());
    if (fn_name.empty()) {
      fn_name = "<anonymous>";
    }
    std::string script_name =
        gin::V8ToString(isolate, frame->GetScriptNameOrSourceURL());
    if (script_name.empty()) {
      script_name = "<unknown>";
    }
    formatted_frames.push_back(
        base::StrCat({fn_name, " (", script_name, ":",
                      base::NumberToString(frame->GetLineNumber()), ":",
                      base::NumberToString(frame->GetColumn()), ")"}));
  }
  return formatted_frames;
}

std::vector<std::string> CaptureCurrentStackTrace(v8::Isolate* isolate) {
  TRACE_EVENT("renderer", "WebUIJankMonitor::CaptureCurrentStackTrace");
  CHECK(isolate);
  CHECK(isolate->InContext());
  v8::HandleScope handle_scope(isolate);

  // TODO(crbug.com/585395860): Avoid eagerly symbolizing and formatting V8
  // stack frames into strings inside `OnInterrupt()`. Capture only minimal raw
  // frame state here and defer symbolization until the stack trace is
  // inspected.
  v8::Local<v8::StackTrace> stack_trace;
  {
    TRACE_EVENT("renderer", "WebUIJankMonitor::CurrentStackTrace");
    stack_trace =
        v8::StackTrace::CurrentStackTrace(isolate, /*frame_limit=*/50);
  }
  if (stack_trace.IsEmpty() || stack_trace->GetFrameCount() == 0) {
    RecordInterruptResult(WebUIJankMonitor::InterruptResult::kEmptyStackTrace);
    return {};
  }

  std::vector<std::string> formatted_frames =
      FormatStackTrace(isolate, stack_trace);
  RecordInterruptResult(WebUIJankMonitor::InterruptResult::kStackCaptured);
  return formatted_frames;
}

}  // namespace

// Owns the dedicated background watchdog thread and deadline stack. Public
// methods run on the renderer main (JS) thread; `RunScheduledCheck()` runs on
// `thread_`. At most one delayed check task is ever posted on `thread_`: fast
// tasks only push/pop under an uncontended lock, `PushTask()` posts only when
// waking from dormant, and `SharedState::CheckDeadlineAndMaybeReschedule()`
// self-reschedules until idle or all armed tasks are overdue.
class WebUIJankMonitor::Watchdog {
 public:
  explicit Watchdog(v8::Isolate* isolate)
      : shared_(*this, isolate), thread_("WebUIJankWatchdog") {
    DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_checker_);
    DETACH_FROM_SEQUENCE(watchdog_sequence_checker_);
    CHECK(thread_.Start());
    watchdog_task_runner_ = thread_.task_runner();
    CHECK(watchdog_task_runner_);
  }

  Watchdog(const Watchdog&) = delete;
  Watchdog& operator=(const Watchdog&) = delete;

  ~Watchdog() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_checker_);
    // Clear deadlines first so an already-ripe check cannot queue an interrupt
    // before `thread_.Stop()` discards pending tasks and joins.
    shared_.ClearAll();
    thread_.Stop();
  }

  void PushTask(base::TimeTicks deadline, base::TimeTicks now) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_checker_);
    shared_.PushTask(deadline, now);
  }

  void PopTask() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_checker_);
    shared_.PopTask();
  }

  void DisarmCurrentTask() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_checker_);
    shared_.DisarmCurrentTask();
  }

  void OnInterruptDrained(bool disarm) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_checker_);
    shared_.OnInterruptDrained(disarm);
  }

  bool HasPendingInterruptForTesting() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_checker_);
    return shared_.HasPendingInterruptForTesting();
  }

 private:
  // Encapsulates all cross-thread state shared between the main thread and
  // `thread_`.
  class SharedState {
   public:
    SharedState(Watchdog& watchdog, v8::Isolate* isolate)
        : watchdog_(watchdog), isolate_(isolate) {}
    SharedState(const SharedState&) = delete;
    SharedState& operator=(const SharedState&) = delete;

    void PushTask(base::TimeTicks deadline, base::TimeTicks now) {
      base::AutoLock auto_lock(lock_);
      deadlines_.push_back(deadline);
      if (!is_check_scheduled_) {
        CHECK_GE(deadline, now);
        ScheduleCheckLocked(deadline - now);
      }
    }

    // Pops the finished task. If an outer task is still armed and already
    // overdue (e.g., an inner task finished without capturing jank or drained a
    // pending V8 interrupt), requests a V8 interrupt immediately. Enclosing
    // tasks whose inner task already captured jank were disarmed in
    // `OnInterruptDrained()` and take the early return below.
    void PopTask() {
      base::AutoLock auto_lock(lock_);
      CHECK(!deadlines_.empty());
      deadlines_.pop_back();
      if (deadlines_.empty() || !deadlines_.back().has_value()) {
        return;
      }
      if (base::TimeTicks::Now() >= *deadlines_.back()) {
        RequestInterruptLocked();
      } else {
        // No need to schedule a check when the outer task's deadline is still
        // in the future:
        // - Pushing the outer task ensured a check was in flight
        //   (`is_check_scheduled_ == true`).
        // - `CheckDeadlineAndMaybeReschedule()` only goes dormant after
        //   scanning all of `deadlines_` under `lock_` and finding no armed
        //   future deadline. Because `TimeTicks::Now()` is monotonic and
        //   sampled under `lock_` above, an armed outer deadline in the future
        //   means the watchdog could not have gone dormant since that task
        //   started.
        // - That in-flight check is also guaranteed to fire at or before
        //   `*deadlines_.back()`, because deadlines are pushed in
        //   non-decreasing order and `CheckDeadlineAndMaybeReschedule()` always
        //   reschedules for the earliest remaining future deadline on the
        //   stack.
        CHECK(is_check_scheduled_);
      }
    }

    void DisarmCurrentTask() {
      base::AutoLock auto_lock(lock_);
      CHECK(!deadlines_.empty());
      deadlines_.back().reset();
    }

    void ClearAll() {
      base::AutoLock auto_lock(lock_);
      deadlines_.clear();
    }

    // Clears the pending interrupt flag and (when capturing) disarms all tasks
    // on `deadlines_` atomically so `CheckDeadlineAndMaybeReschedule()` cannot
    // queue a duplicate interrupt and unwinding out of a janky nested `RunLoop`
    // does not capture misleading stacks from enclosing tasks.
    // TODO(crbug.com/487136777): Consider bumping enclosing deadlines to
    // `now + threshold_` instead of disarming them so independent jank in an
    // outer task after the nested loop finishes can still be captured.
    void OnInterruptDrained(bool disarm) {
      base::AutoLock auto_lock(lock_);
      has_pending_v8_interrupt_ = false;
      if (disarm) {
        CHECK(!deadlines_.empty());
        for (std::optional<base::TimeTicks>& deadline : deadlines_) {
          deadline.reset();
        }
      }
    }

    // Inspects `deadlines_` from `thread_`: requests a V8 interrupt if the
    // current task is overdue (keeping its entry armed until `OnInterrupt()`
    // captures the stack so a nested `RunLoop` draining the interrupt still
    // re-triggers on `PopTask()`), then reschedules for the earliest armed
    // deadline after `now`. Goes dormant when idle, disarmed, or every armed
    // task is already overdue; the next `PushTask()` restarts the watchdog.
    void CheckDeadlineAndMaybeReschedule() {
      base::AutoLock auto_lock(lock_);
      CHECK(is_check_scheduled_);
      is_check_scheduled_ = false;
      const base::TimeTicks now = base::TimeTicks::Now();
      if (!deadlines_.empty() && deadlines_.back().has_value() &&
          now >= *deadlines_.back()) {
        RequestInterruptLocked();
      }
      // Deadlines are pushed in non-decreasing order, so the first armed entry
      // after `now` is the earliest future deadline on the stack.
      for (const std::optional<base::TimeTicks>& deadline : deadlines_) {
        if (deadline.has_value() && now < *deadline) {
          ScheduleCheckLocked(*deadline - now);
          return;
        }
      }
    }

    bool HasPendingInterruptForTesting() const {
      base::AutoLock auto_lock(lock_);
      return has_pending_v8_interrupt_;
    }

   private:
    // Marks a check scheduled and posts it under `lock_` so `thread_` cannot
    // run and clear `is_check_scheduled_` before it is set. Lock order:
    // `lock_` -> `watchdog_task_runner_`'s internal queue lock (which is never
    // held while executing `RunScheduledCheck()`).
    void ScheduleCheckLocked(base::TimeDelta delay)
        EXCLUSIVE_LOCKS_REQUIRED(lock_) {
      CHECK(!is_check_scheduled_);
      is_check_scheduled_ = true;
      watchdog_->ScheduleCheck(delay);
    }

    // Lock order: `lock_` -> V8's internal `ExecutionAccess` mutex.
    // `isolate_->RequestInterrupt()` acquires `ExecutionAccess` while `lock_`
    // is held (`v8/src/execution/isolate.cc`). This is deadlock-free because V8
    // releases `ExecutionAccess` before invoking API interrupt callbacks
    // (`Isolate::InvokeApiInterruptCallbacks()`), and `OnInterrupt()` must
    // never call back into V8 while holding `lock_`.
    void RequestInterruptLocked() EXCLUSIVE_LOCKS_REQUIRED(lock_) {
      if (has_pending_v8_interrupt_) {
        // Keep at most one V8 interrupt queued at a time (e.g., across
        // consecutive non-JS tasks that finish before V8 hits a safepoint).
        return;
      }
      has_pending_v8_interrupt_ = true;
      TRACE_EVENT_INSTANT("renderer", "WebUIJankMonitor::RequestInterrupt");
      isolate_->RequestInterrupt(&WebUIJankMonitor::OnInterrupt,
                                 /*data=*/nullptr);
    }

    const raw_ref<Watchdog> watchdog_;
    const raw_ptr<v8::Isolate> isolate_;

    mutable base::Lock lock_;
    // Mirrors `WebUIJankMonitor::active_tasks_` in non-decreasing deadline
    // order. `std::nullopt` marks a task already captured or suppressed.
    std::vector<std::optional<base::TimeTicks>> deadlines_ GUARDED_BY(lock_);
    // True while the single delayed check task is in flight on `thread_`.
    bool is_check_scheduled_ GUARDED_BY(lock_) = false;
    bool has_pending_v8_interrupt_ GUARDED_BY(lock_) = false;
  };

  void ScheduleCheck(base::TimeDelta delay) {
    // Safe to pass `base::Unretained(this)` because `~Watchdog()` calls
    // `thread_.Stop()`, joining `thread_` before any member is destroyed.
    // Note: `PostDelayedTask()` uses default timer leeway (`kFlexibleNoSooner`)
    // and on Windows OS wakeups are also subject to the ~15.6ms default timer
    // resolution when high-resolution timers are not active, so the wakeup can
    // lag the task's deadline.
    watchdog_task_runner_->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&Watchdog::RunScheduledCheck, base::Unretained(this)),
        delay);
  }

  // Runs on `thread_`. Enforces sequence affinity before forwarding to
  // `SharedState::CheckDeadlineAndMaybeReschedule()`.
  void RunScheduledCheck() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(watchdog_sequence_checker_);
    shared_.CheckDeadlineAndMaybeReschedule();
  }

  SEQUENCE_CHECKER(main_thread_checker_);
  SEQUENCE_CHECKER(watchdog_sequence_checker_);

  SharedState shared_;
  base::Thread thread_ GUARDED_BY_CONTEXT(main_thread_checker_);
  // Set once in the constructor after `thread_.Start()`; safe to use from both
  // threads thereafter.
  scoped_refptr<base::SingleThreadTaskRunner> watchdog_task_runner_;
};

WebUIJankMonitor::ActiveTask::ActiveTask(base::TimeTicks start_time)
    : start_time(start_time) {}

WebUIJankMonitor::ActiveTask::ActiveTask(ActiveTask&&) noexcept = default;

WebUIJankMonitor::ActiveTask& WebUIJankMonitor::ActiveTask::operator=(
    ActiveTask&&) noexcept = default;

WebUIJankMonitor::ActiveTask::~ActiveTask() = default;

WebUIJankMonitor::WebUIJankMonitor(
    v8::Isolate* isolate,
    scoped_refptr<base::SingleThreadTaskRunner> callback_task_runner,
    JankCallback callback,
    base::TimeDelta threshold)
    : isolate_(isolate),
      threshold_(std::clamp(threshold, kMinThreshold, kMaxThreshold)),
      callback_task_runner_(std::move(callback_task_runner)),
      callback_(std::move(callback)) {
  CHECK(isolate_);
  CHECK(callback_task_runner_);
  CHECK(callback_task_runner_->BelongsToCurrentThread());
  CHECK(!g_active_monitor);

  watchdog_ = std::make_unique<Watchdog>(isolate_);
  g_active_monitor = this;
  base::CurrentThread::Get()->AddTaskObserver(this);
}

WebUIJankMonitor::~WebUIJankMonitor() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  weak_factory_.InvalidateWeakPtrs();
  CHECK_EQ(g_active_monitor, this);
  g_active_monitor = nullptr;
  base::CurrentThread::Get()->RemoveTaskObserver(this);
  watchdog_.reset();
}

void WebUIJankMonitor::WillProcessTask(const base::PendingTask& pending_task,
                                       bool was_blocked_or_low_priority) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  const base::TimeTicks now = base::TimeTicks::Now();
  active_tasks_.emplace_back(now);
  watchdog_->PushTask(now + threshold_, now);
}

void WebUIJankMonitor::DidProcessTask(const base::PendingTask& pending_task) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  if (active_tasks_.empty()) {
    return;
  }
  ActiveTask finished_task = std::move(active_tasks_.back());
  active_tasks_.pop_back();

  // Pop this task's deadline from `Watchdog`. When returning from a nested
  // task that finished without capturing jank (for instance, a long non-JS
  // inner task or a fast inner task that drained a pending V8 interrupt), if
  // the enclosing outer task is still armed and already overdue, `PopTask()`
  // immediately requests a new V8 interrupt so the outer task's JS stack can
  // still be captured once it resumes.
  // TODO(crbug.com/487136777): Suppress the paused outer task when a nested
  // `RunLoop` is entered for a DevTools debugger pause so interactive
  // breakpoint inspection is not reported as jank.
  watchdog_->PopTask();

  if (finished_task.captured_stack.has_value()) {
    const double total_duration_ms =
        (base::TimeTicks::Now() - finished_task.start_time).InMillisecondsF();
    TRACE_EVENT_INSTANT("renderer", "WebUIJankMonitor::JankDetected",
                        "duration_ms", total_duration_ms);
    if (callback_) {
      callback_task_runner_->PostTask(
          FROM_HERE,
          base::BindOnce(&WebUIJankMonitor::InvokeCallback,
                         weak_factory_.GetWeakPtr(), total_duration_ms,
                         std::move(*finished_task.captured_stack)));
    }
  }
}

bool WebUIJankMonitor::HasCapturedJankForCurrentTaskForTesting() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  return !active_tasks_.empty() &&
         active_tasks_.back().captured_stack.has_value();
}

bool WebUIJankMonitor::HasPendingInterruptForTesting() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  return watchdog_->HasPendingInterruptForTesting();
}

// static
void WebUIJankMonitor::OnInterrupt(v8::Isolate* isolate, void* data) {
  WebUIJankMonitor* self = g_active_monitor;
  // V8 provides no API to cancel a queued `RequestInterrupt()`, so
  // `OnInterrupt()` can still fire after the monitor is destroyed (leaving
  // `g_active_monitor` null) or replaced for another isolate.
  if (!self || self->isolate_ != isolate) {
    RecordInterruptResult(InterruptResult::kNoActiveMonitor);
    return;
  }
  DCHECK_CALLED_ON_VALID_SEQUENCE(self->main_thread_sequence_checker_);

  // Ignore stale V8 interrupts from an earlier non-JS task, suppressed callback
  // tasks, or tasks already captured (directly or by a nested task).
  std::optional<InterruptResult> skip_reason;
  if (self->active_tasks_.empty()) {
    skip_reason = InterruptResult::kNoActiveTask;
  } else if (self->active_tasks_.back().callback_invoked) {
    skip_reason = InterruptResult::kCallbackTaskSuppressed;
  } else if (self->active_tasks_.back().captured_stack.has_value() ||
             self->active_tasks_.back().nested_jank_captured) {
    skip_reason = InterruptResult::kAlreadyCapturedForTask;
  } else if (base::TimeTicks::Now() <
             self->active_tasks_.back().start_time + self->threshold_) {
    skip_reason = InterruptResult::kTaskBelowThreshold;
  } else if (!isolate->InContext()) {
    // V8 drains queued API interrupts not only at JS execution safepoints, but
    // also from C++ tasks where no `v8::Context` is entered (e.g., when
    // `v8::internal::TracingCpuProfilerImpl` flushes pending interrupts on a
    // foreground task). Ignore interrupts that fire outside a JS context.
    // Known limitation: the task stays armed and overdue while `Watchdog` is
    // already dormant, so jank later in this same task is missed unless a
    // nested task finishes (`PopTask()`). Re-requesting inside `OnInterrupt()`
    // is not possible because `InvokeApiInterruptCallbacks()` loops until the
    // queue is empty.
    skip_reason = InterruptResult::kNotInContext;
  }

  // `v8::Isolate::InvokeApiInterruptCallbacks()` drains all queued API
  // interrupts in a single pass before returning. Clear the pending flag and
  // (when capturing) disarm the watchdog atomically under one lock so
  // `CheckDeadlineAndMaybeReschedule()` cannot queue a duplicate interrupt in
  // between.
  self->watchdog_->OnInterruptDrained(/*disarm=*/!skip_reason.has_value());
  if (skip_reason.has_value()) {
    RecordInterruptResult(*skip_reason);
    return;
  }

  TRACE_EVENT("renderer", "WebUIJankMonitor::OnInterrupt");
  // Mirror `Watchdog::OnInterruptDrained(/*disarm=*/true)` on enclosing tasks
  // so a stale V8 interrupt from a later non-JS nested task cannot capture an
  // already-disarmed outer task when it resumes JS.
  for (size_t i = 0; i + 1 < self->active_tasks_.size(); ++i) {
    self->active_tasks_[i].nested_jank_captured = true;
  }
  self->active_tasks_.back().captured_stack = CaptureCurrentStackTrace(isolate);
}

void WebUIJankMonitor::InvokeCallback(double duration_ms,
                                      std::vector<std::string> stack_trace) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
  // Suppress monitoring for the jank callback task itself so a slow callback
  // cannot trigger a self-sustaining loop of jank reports.
  CHECK(!active_tasks_.empty());
  active_tasks_.back().callback_invoked = true;
  watchdog_->DisarmCurrentTask();

  JankCallback callback = callback_;
  callback.Run(duration_ms, std::move(stack_trace));
}

}  // namespace content
