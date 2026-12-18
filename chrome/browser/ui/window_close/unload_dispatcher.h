// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WINDOW_CLOSE_UNLOAD_DISPATCHER_H_
#define CHROME_BROWSER_UI_WINDOW_CLOSE_UNLOAD_DISPATCHER_H_

#include <stddef.h>

#include <set>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/time/time.h"

namespace content {
class RenderProcessHost;
class WebContents;
}  // namespace content

// Dispatches `WebContents::ClosePage()` unload handlers after window close is
// committed, supporting both serial dispatch and `kParallelUnloadDispatch`
// parallel dispatch with per-`RenderProcessHost` serialization and a
// configurable max-in-flight cap. Also tracks the unload phase duration for
// `Browser.UnloadController.UnloadPhaseDuration`.
class UnloadDispatcher {
 public:
  using TabSet = std::set<raw_ptr<content::WebContents>>;

  // Invoked after each parallel dispatch batch with the number of tabs
  // `ClosePage()` was dispatched to and the number still in flight afterwards.
  using UnloadBatchCallbackForTesting =
      base::RepeatingCallback<void(size_t dispatched, size_t in_flight)>;

  // Delegate encapsulating `WebContents` operations and controller hooks so
  // dispatch behavior can be unit-tested without real renderers.
  //
  // The default implementations forward directly to `content::WebContents` and
  // re-enter `UnloadDispatcher` directly.
  class Delegate {
   public:
    virtual ~Delegate() = default;

    // Returns the main-frame `RenderProcessHost` for `web_contents`, used to
    // serialize `ClosePage()` dispatch for tabs sharing a renderer process.
    virtual content::RenderProcessHost* GetRenderProcessHost(
        content::WebContents* web_contents) const;

    // Returns true if `web_contents` currently has a `RenderViewHost` capable
    // of running `ClosePage()`.
    virtual bool HasRenderViewHost(content::WebContents* web_contents) const;

    // Dispatches `ClosePage()` to `web_contents`.
    virtual void ClosePage(content::WebContents* web_contents);

    // Called when `web_contents` has no `RenderViewHost` during dispatch.
    // Default removes `web_contents` from `dispatcher` and triggers
    // `dispatcher.DispatchNextBatch()`.
    virtual void OnMissingRenderViewHost(UnloadDispatcher& dispatcher,
                                         content::WebContents* web_contents);

    // Called after a parallel dispatch batch finishes when one or more
    // synchronous re-entrant dispatch requests arrived during the batch loop.
    // Default invokes `dispatcher.DispatchNextBatch()`.
    virtual void OnReentrantDispatch(UnloadDispatcher& dispatcher);
  };

  // Constructs an `UnloadDispatcher`. `delegate` must outlive this
  // `UnloadDispatcher`.
  explicit UnloadDispatcher(Delegate& delegate);
  UnloadDispatcher(const UnloadDispatcher&) = delete;
  UnloadDispatcher& operator=(const UnloadDispatcher&) = delete;
  ~UnloadDispatcher();

  // Queues tab(s) awaiting unload (`ClosePage()`) completion.
  void AddTab(content::WebContents* web_contents);
  void AddTabs(const TabSet& tabs);

  // Removes `web_contents` from the pending and in-flight sets.
  // Returns true if `web_contents` was present in either set.
  bool RemoveTab(content::WebContents* web_contents);

  bool ContainsTab(const content::WebContents* web_contents) const;
  bool HasPendingTabs() const { return !tabs_needing_unload_fired_.empty(); }
  bool HasInFlightTabs() const { return !tabs_unload_in_flight_.empty(); }
  const TabSet& pending_tabs() const { return tabs_needing_unload_fired_; }

  // Returns true while `DispatchNextBatch()` is actively iterating over a
  // parallel batch and dispatching `ClosePage()`.
  bool is_dispatching() const { return is_dispatching_unload_; }

  // Latches that a re-entrant dispatch was requested while `is_dispatching()`
  // is true, so `Delegate::OnReentrantDispatch()` is invoked once the current
  // batch loop finishes.
  void RequestReentrantDispatch();

  // Dispatches the next pending tab (serial mode) or batch of eligible tabs
  // (parallel mode). If called synchronously while `is_dispatching()` is true,
  // records a pending re-entrant dispatch and returns immediately.
  void DispatchNextBatch();

  // Starts the unload phase timer if it is not already running.
  void StartPhaseTimerIfUnset();

  // Emits `Browser.UnloadController.UnloadPhaseDuration` if the phase timer is
  // running and clears the timer.
  void RecordPhaseComplete();

  // Clears the phase timer without emitting UMA (e.g. when returning to
  // beforeunload or cancelling before completion).
  void ResetPhaseTimer();

  // Clears all pending/in-flight tabs, any pending re-entrant dispatch latch,
  // and resets the phase timer without emitting UMA.
  void Reset();

  void SetUnloadBatchCallbackForTesting(UnloadBatchCallbackForTesting callback);

 private:
  // Fires `ClosePage()` for `web_contents`, or notifies
  // `Delegate::OnMissingRenderViewHost()` if it has no `RenderViewHost`.
  void DispatchUnload(content::WebContents* web_contents);

  const raw_ref<Delegate> delegate_;

  // Tracks tabs that need their unload event fired before the browser can
  // close.
  TabSet tabs_needing_unload_fired_;

  // Tracks tabs whose `ClosePage()` IPC has already been dispatched during
  // parallel unload processing, preventing redundant re-dispatch when
  // `DispatchNextBatch()` re-enters as individual tabs complete.
  TabSet tabs_unload_in_flight_;

  // True while `DispatchNextBatch()` is iterating over tabs to dispatch
  // `ClosePage()` in parallel, suppressing synchronous re-entrant dispatch
  // calls until the batch loop finishes.
  bool is_dispatching_unload_ = false;

  // Latches whether a synchronous re-entrant dispatch was suppressed while
  // `is_dispatching_unload_` was true.
  bool pending_reentrant_dispatch_ = false;

  // Timestamp when unload dispatch began; reset when unload completes, is
  // canceled, or returns to beforeunload.
  base::TimeTicks unload_phase_start_time_;

  UnloadBatchCallbackForTesting unload_batch_callback_for_testing_;
};

#endif  // CHROME_BROWSER_UI_WINDOW_CLOSE_UNLOAD_DISPATCHER_H_
