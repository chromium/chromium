// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CRITICAL_ACTIONS_CORE_BROWSER_CRITICAL_ACTION_SERVICE_OBSERVER_H_
#define COMPONENTS_CRITICAL_ACTIONS_CORE_BROWSER_CRITICAL_ACTION_SERVICE_OBSERVER_H_

#include <cstdint>
#include <optional>

#include "base/observer_list_types.h"

namespace critical_actions {

struct CriticalActionEntry;

// Observes critical actions as they are submitted to `CriticalActionService`.
class CriticalActionServiceObserver : public base::CheckedObserver {
 public:
  // Called synchronously, on the sequence the service lives on (the UI thread
  // in Chrome), each time a critical action is submitted, before visit
  // resolution and before any database write. This includes actions that the
  // service drops instead of persisting, e.g. when `navigation_id` is 0 or when
  // the navigation is discarded before its visit is resolved. Not called again
  // when a pending action is persisted or dropped, and not called after the
  // service's `Shutdown()`.
  //
  // `entry` is as provided by the caller: `visit_id` is usually unset, and
  // `conversation_id` and `conversation_anchor_id` may be empty even if the
  // service fills them in for the persisted entry. The entry is not validated
  // by the service, e.g. an oversized `conversation_anchor_id` or
  // invalid/oversized `metadata` is passed as is.
  //
  // `navigation_id` is `std::nullopt` for `AddCriticalAction()`. For
  // `AddCriticalActionWithNavigationId()` it is the value passed by the caller,
  // which can be 0. 0 is not a real navigation ID: it means that the caller had
  // none, and the service drops the entry instead of persisting it.
  //
  // Observers must not add critical actions from this method: the service's
  // observer list does not allow re-entrant notification (`base::ObserverList`
  // default).
  virtual void OnCriticalActionSubmitted(
      const CriticalActionEntry& entry,
      std::optional<int64_t> navigation_id) = 0;
};

}  // namespace critical_actions

#endif  // COMPONENTS_CRITICAL_ACTIONS_CORE_BROWSER_CRITICAL_ACTION_SERVICE_OBSERVER_H_
