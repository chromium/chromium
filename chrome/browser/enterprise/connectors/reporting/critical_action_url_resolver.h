// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_CRITICAL_ACTION_URL_RESOLVER_H_
#define CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_CRITICAL_ACTION_URL_RESOLVER_H_

#include <cstdint>
#include <optional>

#include "url/gurl.h"

namespace actor {
class ActorKeyedService;
}  // namespace actor

namespace critical_actions {
struct CriticalActionEntry;
}  // namespace critical_actions

namespace enterprise_connectors {

inline constexpr char kCriticalActionUrlResolutionHistogram[] =
    "Enterprise.CriticalActionReporting.UrlResolution";

// How the page URL of a critical action was resolved from the last actuated
// surface of its agent task. A surface is a tab or a headless page.
//
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(CriticalActionUrlResolution)
enum class CriticalActionUrlResolution {
  // The surface still shows the document the action was logged for.
  kResolved = 0,
  // The surface has navigated to another document since the action.
  kNavigationMismatch = 1,
  // The action was submitted without a navigation ID, so the document in the
  // surface cannot be checked.
  kUnverified = 2,
  // The entry has no agent task ID.
  kNoTaskId = 3,
  // There is no active task with this ID, or no actor service.
  kTaskNotFound = 4,
  // The task has no last actuated surface, or that surface no longer exists.
  kNoSurface = 5,
  kMaxValue = kNoSurface,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/enterprise/enums.xml:EnterpriseCriticalActionUrlResolution)

struct CriticalActionPageUrl {
  CriticalActionUrlResolution resolution;
  // Set only for `kResolved`.
  GURL url;
};

// Resolves the URL of the page that the critical action `entry` was performed
// on. Critical Action History does not pass the URL to its observers, so it is
// taken from the last actuated surface of the agent task of `entry`: a tab or a
// headless page.
//
// That surface may have navigated since the action, e.g. after a login. The URL
// is returned only if the document in the surface is the one the action was
// logged for: `navigation_id`, as passed to
// `CriticalActionServiceObserver::OnCriticalActionSubmitted()`, must be the
// navigation ID of the surface's primary main frame. A same-document navigation
// does not change that ID, so the URL can still differ from the one at the
// time of the action within the same document.
//
// `actor_service` may be null.
CriticalActionPageUrl ResolveCriticalActionPageUrl(
    actor::ActorKeyedService* actor_service,
    const critical_actions::CriticalActionEntry& entry,
    std::optional<int64_t> navigation_id);

// Classifies the URL resolution for `ResolveCriticalActionPageUrl()` once the
// page is known. `entry_navigation_id` is the navigation ID the action was
// submitted with: `std::nullopt` or 0 if it had none. `surface_navigation_id`
// is the navigation ID of the primary main frame of the task's last actuated
// surface.
CriticalActionUrlResolution ClassifyUrlResolution(
    std::optional<int64_t> entry_navigation_id,
    int64_t surface_navigation_id);

}  // namespace enterprise_connectors

#endif  // CHROME_BROWSER_ENTERPRISE_CONNECTORS_REPORTING_CRITICAL_ACTION_URL_RESOLVER_H_
