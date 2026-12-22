// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_RESOURCE_COORDINATOR_UTILS_H_
#define CHROME_BROWSER_RESOURCE_COORDINATOR_UTILS_H_

#include <optional>

#include "base/functional/function_ref.h"
#include "base/unguessable_token.h"
#include "chrome/browser/performance_manager/policies/discard_eligibility_policy.h"
#include "chrome/browser/resource_coordinator/lifecycle_unit_state.mojom-forward.h"
#include "third_party/abseil-cpp/absl/container/flat_hash_set.h"

namespace content {
class WebContents;
}  // namespace content

namespace resource_coordinator {

class TabLifecycleUnitSource;

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(AttemptFastKillForDiscardResult)
enum class AttemptFastKillForDiscardResult {
  kKilled = 0,
  kSkipped = 1,
  kKilledWithoutUnloadHandlers = 2,
  kKilledWithoutUnloadHandlersAndWorkers = 3,
  kMaxValue = kKilledWithoutUnloadHandlersAndWorkers,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/tab/enums.xml:AttemptFastKillForDiscardResult)

// Returns the TabLifecycleUnitSource indirectly owned by g_browser_process.
TabLifecycleUnitSource* GetTabLifecycleUnitSource();

// Attempts to fast kill the process hosting the main frame of `web_contents`
// if only hosting the main frame. Note that fast-killing a renderer process
// synchronously notifies process-exit observers, which may close, detach, or
// destroy `web_contents`; callers must re-check their own state after this
// function returns.
//
// When `features::kWebContentsDiscard` is enabled, `should_continue` is
// consulted after each out-of-process iframe (OOPIF) process that is actually
// shut down before the main frame's process. It is not consulted when no OOPIF
// is shut down or after shutting down the main frame's process. No further
// process is shut down once it returns false; callers can use it to stop the
// fast kill when a process-exit observer changed state that only the caller
// knows about (e.g. the tab was detached from its tab strip without destroying
// `web_contents`).
void AttemptFastKillForDiscard(
    content::WebContents* web_contents,
    ::mojom::LifecycleUnitDiscardReason discard_reason,
    base::FunctionRef<bool()> should_continue = +[] { return true; });

// Discards the least important tab that supports discarding under
// `discard_reason` and returns the discarded WebContents. Uses default
// protection windows.
// `allowed_browser_context_ids` optionally restricts the discarding to a
// specific set of browser contexts.
content::WebContents* DiscardLeastImportantTab(
    ::mojom::LifecycleUnitDiscardReason discard_reason,
    bool ignore_recent_visibility = false,
    std::optional<absl::flat_hash_set<base::UnguessableToken>>
        allowed_browser_context_ids = std::nullopt);

}  // namespace resource_coordinator

#endif  // CHROME_BROWSER_RESOURCE_COORDINATOR_UTILS_H_
