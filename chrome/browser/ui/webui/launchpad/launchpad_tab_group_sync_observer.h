// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_LAUNCHPAD_LAUNCHPAD_TAB_GROUP_SYNC_OBSERVER_H_
#define CHROME_BROWSER_UI_WEBUI_LAUNCHPAD_LAUNCHPAD_TAB_GROUP_SYNC_OBSERVER_H_

#include "base/containers/flat_set.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "base/supports_user_data.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/tab_groups/tab_group_id.h"

// Unpins Launchpad-created tab groups immediately when `TabGroupSyncService`
// is initialized, or attaches to `service` via `base::SupportsUserData` to
// defer unpinning until `OnInitialized()` if a group is created before
// initialization completes (surviving transient WebUI handler destruction).
class LaunchpadTabGroupSyncObserver
    : public base::SupportsUserData::Data,
      public tab_groups::TabGroupSyncService::Observer {
 public:
  LaunchpadTabGroupSyncObserver();
  LaunchpadTabGroupSyncObserver(const LaunchpadTabGroupSyncObserver&) = delete;
  LaunchpadTabGroupSyncObserver& operator=(
      const LaunchpadTabGroupSyncObserver&) = delete;
  ~LaunchpadTabGroupSyncObserver() override;

  // Unpins `group_id` immediately if present in `service`, or defers until
  // `service` finishes initializing. `service` may be null (no-op); when
  // deferred, an observer is attached to `service` as `SupportsUserData` and
  // retains `service` only while actively observing it.
  static void UnpinOrDefer(tab_groups::TabGroupSyncService* service,
                           const tab_groups::TabGroupId& group_id);

  // tab_groups::TabGroupSyncService::Observer:
  void OnInitialized() override;
  void OnWillBeDestroyed() override;

 private:
  void Defer(tab_groups::TabGroupSyncService* service,
             const tab_groups::TabGroupId& group_id);

  // Non-null only while `observation_` is actively observing `service_`,
  // ensuring `OnWillBeDestroyed()` clears it before `service_` is destroyed.
  raw_ptr<tab_groups::TabGroupSyncService> service_ = nullptr;
  bool is_initialized_ = false;
  base::flat_set<tab_groups::TabGroupId> pending_group_ids_;
  base::ScopedObservation<tab_groups::TabGroupSyncService,
                          tab_groups::TabGroupSyncService::Observer>
      observation_{this};
};

#endif  // CHROME_BROWSER_UI_WEBUI_LAUNCHPAD_LAUNCHPAD_TAB_GROUP_SYNC_OBSERVER_H_
