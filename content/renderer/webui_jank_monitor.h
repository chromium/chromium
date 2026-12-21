// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_RENDERER_WEBUI_JANK_MONITOR_H_
#define CONTENT_RENDERER_WEBUI_JANK_MONITOR_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/task_observer.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "content/common/content_export.h"
#include "v8/include/v8-forward.h"

namespace content {

// Monitors main-thread task execution in a WebUI renderer and captures the
// active JavaScript call stack when a task exceeds `threshold_`.
//
// End-to-end flow:
// 1. `WillProcessTask()` / `DidProcessTask()` push and pop each main-thread
//    task on `active_tasks_` and mirror its `start_time + threshold_` deadline
//    onto `Watchdog`'s shared deadline stack.
// 2. While tasks are running on the main thread, `Watchdog` keeps at most one
//    delayed `CheckDeadlineAndMaybeReschedule()` task posted on a dedicated
//    background thread. When it runs, it:
//    - inspects the shared deadline stack and calls
//      `v8::Isolate::RequestInterrupt()` if the current (innermost) task has
//      exceeded its deadline, scheduling `OnInterrupt()` at the next V8
//      safepoint on the main thread;
//    - reposts itself with a delay matching the earliest remaining future
//      deadline on the stack (or goes dormant when no task has a future
//      deadline; the next `WillProcessTask()` wakes it back up).
// 3. `OnInterrupt()` captures the V8 stack trace into the current `ActiveTask`.
//    When the task later finishes in `DidProcessTask()`, its full wall-clock
//    duration and captured stack are posted to `callback_`.
//
// Because stack capture is driven by a V8 interrupt, a long task is only
// reported when V8 services that interrupt inside an active `v8::Context`
// before the task ends. Tasks whose slow phase runs entirely in C++ after JS
// finishes (such as layout or paint) normally do not hit a V8 safepoint and
// are not reported (unless V8 drains pending interrupts while a `v8::Context`
// is entered with no JS frames on the stack, in which case the task is
// reported with an empty stack trace).
// TODO(crbug.com/594955304): Investigate catching long tasks whose slow phase
// runs in C++ after JS finishes.
//
// Nested tasks (e.g., nested `RunLoop`s) are pushed onto both `active_tasks_`
// and `Watchdog`'s deadline stack and timed independently. When an inner task
// finishes without capturing jank, `DidProcessTask()` pops its deadline and, if
// the enclosing outer task is still armed and already overdue, `Watchdog`
// immediately requests a V8 interrupt on the main thread. When a task does
// capture jank, both `Watchdog` and `active_tasks_` disarm all enclosing tasks
// on the stack so unwinding after a janky inner task does not capture
// misleading stacks from outer tasks.
//
// Threading & lifetime:
// - All `WebUIJankMonitor` methods (including `OnInterrupt()`) run on the
//   renderer main (JS) thread; only the deadline stack, check-scheduling flag,
//   and pending-interrupt flag inside `Watchdog::SharedState` are shared across
//   threads under `SharedState::lock_`.
// - Pure RAII: construction starts monitoring immediately and destruction stops
//   `Watchdog` and cancels queued callbacks. At most one instance may exist per
//   renderer main thread at a time.
class CONTENT_EXPORT WebUIJankMonitor : public base::TaskObserver {
 public:
  using JankCallback =
      base::RepeatingCallback<void(double duration_ms,
                                   std::vector<std::string> stack_trace)>;

  static constexpr base::TimeDelta kDefaultThreshold = base::Milliseconds(50);
  static constexpr base::TimeDelta kMinThreshold = base::Milliseconds(1);
  static constexpr base::TimeDelta kMaxThreshold = base::Hours(1);

  // Outcome of a `WebUIJankMonitor::OnInterrupt()` invocation, recorded to
  // `WebUI.JankMonitor.InterruptResult`.
  //
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // LINT.IfChange(WebUIJankMonitorInterruptResult)
  enum class InterruptResult {
    kStackCaptured = 0,
    kNoActiveMonitor = 1,
    kNoActiveTask = 2,
    kCallbackTaskSuppressed = 3,
    kAlreadyCapturedForTask = 4,
    kTaskBelowThreshold = 5,
    kNotInContext = 6,
    kEmptyStackTrace = 7,
    kMaxValue = kEmptyStackTrace,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/ui/enums.xml:WebUIJankMonitorInterruptResult)

  // Starts monitoring main-thread tasks on `isolate` immediately. `isolate` and
  // `callback_task_runner` must be non-null, `isolate` must outlive this
  // `WebUIJankMonitor`, `callback_task_runner` must belong to the current
  // thread, and no other `WebUIJankMonitor` may be live on the current thread.
  // `threshold` is clamped to `[kMinThreshold, kMaxThreshold]`. `callback` is
  // posted to `callback_task_runner` after each janky JS task finishes, with
  // jank reporting suppressed while `callback` runs.
  WebUIJankMonitor(
      v8::Isolate* isolate,
      scoped_refptr<base::SingleThreadTaskRunner> callback_task_runner,
      JankCallback callback = JankCallback(),
      base::TimeDelta threshold = kDefaultThreshold);
  WebUIJankMonitor(const WebUIJankMonitor&) = delete;
  WebUIJankMonitor& operator=(const WebUIJankMonitor&) = delete;
  ~WebUIJankMonitor() override;

  // base::TaskObserver:
  void WillProcessTask(const base::PendingTask& pending_task,
                       bool was_blocked_or_low_priority) override;
  void DidProcessTask(const base::PendingTask& pending_task) override;

  base::TimeDelta threshold_for_testing() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(main_thread_sequence_checker_);
    return threshold_;
  }
  bool HasCapturedJankForCurrentTaskForTesting() const;
  bool HasPendingInterruptForTesting() const;

 private:
  friend class WebUIJankMonitorTest;
  class Watchdog;

  struct ActiveTask {
    explicit ActiveTask(base::TimeTicks start_time);
    ActiveTask(ActiveTask&&) noexcept;
    ActiveTask& operator=(ActiveTask&&) noexcept;
    ~ActiveTask();

    base::TimeTicks start_time;
    // Set while running `InvokeCallback()` so a slow `callback_` execution does
    // not recursively report jank on itself.
    bool callback_invoked = false;
    // Set when an inner nested task captures jank (mirroring
    // `Watchdog::OnInterruptDrained(/*disarm=*/true)` on `deadlines_`) so a
    // stale V8 interrupt from a later non-JS nested task does not capture this
    // outer task when it resumes JS.
    bool nested_jank_captured = false;
    // `std::nullopt` until `OnInterrupt()` fires for this task after exceeding
    // `threshold_`. Once engaged, holds the captured JS stack frames (which may
    // be empty if V8 drained the interrupt when no JS frames were on the
    // stack).
    std::optional<std::vector<std::string>> captured_stack;
  };

  // Invoked on the renderer main thread at a V8 safepoint after `Watchdog`
  // calls `v8::Isolate::RequestInterrupt()`.
  static void OnInterrupt(v8::Isolate* isolate, void* data);
  void InvokeCallback(double duration_ms, std::vector<std::string> stack_trace);

  SEQUENCE_CHECKER(main_thread_sequence_checker_);

  const raw_ptr<v8::Isolate> isolate_;
  const base::TimeDelta threshold_;
  const scoped_refptr<base::SingleThreadTaskRunner> callback_task_runner_;
  const JankCallback callback_;

  std::vector<ActiveTask> active_tasks_
      GUARDED_BY_CONTEXT(main_thread_sequence_checker_);
  std::unique_ptr<Watchdog> watchdog_
      GUARDED_BY_CONTEXT(main_thread_sequence_checker_);
  base::WeakPtrFactory<WebUIJankMonitor> weak_factory_{this};
};

}  // namespace content

#endif  // CONTENT_RENDERER_WEBUI_JANK_MONITOR_H_
