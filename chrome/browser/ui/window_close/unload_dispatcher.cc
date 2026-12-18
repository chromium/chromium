// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/window_close/unload_dispatcher.h"

#include <set>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/feature_list.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "chrome/browser/ui/ui_features.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/web_contents.h"

content::RenderProcessHost* UnloadDispatcher::Delegate::GetRenderProcessHost(
    content::WebContents* web_contents) const {
  return web_contents->GetPrimaryMainFrame()->GetProcess();
}

bool UnloadDispatcher::Delegate::HasRenderViewHost(
    content::WebContents* web_contents) const {
  return web_contents->GetPrimaryMainFrame()->GetRenderViewHost() != nullptr;
}

void UnloadDispatcher::Delegate::ClosePage(content::WebContents* web_contents) {
  web_contents->ClosePage();
}

void UnloadDispatcher::Delegate::OnMissingRenderViewHost(
    UnloadDispatcher& dispatcher,
    content::WebContents* web_contents) {
  dispatcher.RemoveTab(web_contents);
  dispatcher.DispatchNextBatch();
}

void UnloadDispatcher::Delegate::OnReentrantDispatch(
    UnloadDispatcher& dispatcher) {
  dispatcher.DispatchNextBatch();
}

UnloadDispatcher::UnloadDispatcher(Delegate& delegate) : delegate_(delegate) {}

UnloadDispatcher::~UnloadDispatcher() = default;

void UnloadDispatcher::AddTab(content::WebContents* web_contents) {
  tabs_needing_unload_fired_.insert(web_contents);
}

void UnloadDispatcher::AddTabs(const TabSet& tabs) {
  tabs_needing_unload_fired_.insert(tabs.begin(), tabs.end());
}

bool UnloadDispatcher::RemoveTab(content::WebContents* web_contents) {
  const bool removed_pending =
      tabs_needing_unload_fired_.erase(web_contents) > 0;
  const bool removed_in_flight = tabs_unload_in_flight_.erase(web_contents) > 0;
  return removed_pending || removed_in_flight;
}

bool UnloadDispatcher::ContainsTab(
    const content::WebContents* web_contents) const {
  return tabs_needing_unload_fired_.contains(web_contents);
}

void UnloadDispatcher::RequestReentrantDispatch() {
  CHECK(is_dispatching_unload_);
  pending_reentrant_dispatch_ = true;
}

void UnloadDispatcher::DispatchNextBatch() {
  if (is_dispatching_unload_) {
    pending_reentrant_dispatch_ = true;
    return;
  }

  if (tabs_needing_unload_fired_.empty()) {
    return;
  }

  if (base::FeatureList::IsEnabled(features::kParallelUnloadDispatch)) {
    const size_t max_in_flight = features::kParallelUnloadMaxInFlight.Get();

    // Track main-frame renderer processes that already have an unload in
    // flight. Tabs sharing a renderer process run their handlers one after
    // another on one main thread while each ClosePage() starts its own 500 ms
    // timer, so dispatching them together makes them share one 500 ms budget.
    //
    // Progress is guaranteed: if nothing is in flight, no process is blocked,
    // so the first candidate is always selected. Every completion removes the
    // tab and re-invokes dispatch, which selects the next tab for that process.
    // A synchronous completion inside the loop sets
    // `pending_reentrant_dispatch_`, so the retry picks up skipped tabs.
    std::set<content::RenderProcessHost*> processes_in_flight;
    for (content::WebContents* const wc : tabs_unload_in_flight_) {
      processes_in_flight.insert(delegate_->GetRenderProcessHost(wc));
    }

    std::vector<base::WeakPtr<content::WebContents>> tabs_to_close;
    for (content::WebContents* const wc : tabs_needing_unload_fired_) {
      if (max_in_flight > 0 &&
          tabs_unload_in_flight_.size() + tabs_to_close.size() >=
              max_in_flight) {
        break;
      }
      if (tabs_unload_in_flight_.contains(wc)) {
        continue;
      }
      if (!processes_in_flight.insert(delegate_->GetRenderProcessHost(wc))
               .second) {
        continue;
      }
      tabs_to_close.push_back(wc->GetWeakPtr());
    }
    if (tabs_to_close.empty()) {
      return;
    }

    size_t dispatched = 0;
    {
      // Safe because `this` outlives the loop: browser deletion is posted,
      // never synchronous from ClosePage().
      base::AutoReset<bool> dispatching(&is_dispatching_unload_, true);
      for (const base::WeakPtr<content::WebContents>& weak_contents :
           tabs_to_close) {
        content::WebContents* const web_contents = weak_contents.get();
        if (!web_contents ||
            !tabs_needing_unload_fired_.contains(web_contents) ||
            !tabs_unload_in_flight_.insert(web_contents).second) {
          continue;
        }
        ++dispatched;
        DispatchUnload(web_contents);
      }
    }
    if (unload_batch_callback_for_testing_) {
      unload_batch_callback_for_testing_.Run(dispatched,
                                             tabs_unload_in_flight_.size());
    }
    if (pending_reentrant_dispatch_) {
      pending_reentrant_dispatch_ = false;
      delegate_->OnReentrantDispatch(*this);
    }
  } else {
    DispatchUnload(*(tabs_needing_unload_fired_.begin()));
  }
}

void UnloadDispatcher::StartPhaseTimerIfUnset() {
  if (unload_phase_start_time_.is_null()) {
    unload_phase_start_time_ = base::TimeTicks::Now();
  }
}

void UnloadDispatcher::RecordPhaseComplete() {
  if (!unload_phase_start_time_.is_null()) {
    base::UmaHistogramMediumTimes(
        "Browser.UnloadController.UnloadPhaseDuration",
        base::TimeTicks::Now() - unload_phase_start_time_);
    unload_phase_start_time_ = base::TimeTicks();
  }
}

void UnloadDispatcher::ResetPhaseTimer() {
  unload_phase_start_time_ = base::TimeTicks();
}

void UnloadDispatcher::Reset() {
  tabs_needing_unload_fired_.clear();
  tabs_unload_in_flight_.clear();
  pending_reentrant_dispatch_ = false;
  unload_phase_start_time_ = base::TimeTicks();
}

void UnloadDispatcher::SetUnloadBatchCallbackForTesting(
    UnloadBatchCallbackForTesting callback) {
  unload_batch_callback_for_testing_ = std::move(callback);
}

void UnloadDispatcher::DispatchUnload(content::WebContents* web_contents) {
  // Null check render_view_host here as this gets called on a PostTask and
  // the tab's render_view_host may have been nulled out.
  if (delegate_->HasRenderViewHost(web_contents)) {
    delegate_->ClosePage(web_contents);
  } else {
    delegate_->OnMissingRenderViewHost(*this, web_contents);
  }
}
