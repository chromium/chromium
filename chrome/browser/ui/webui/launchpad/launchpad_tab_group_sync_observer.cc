// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/launchpad/launchpad_tab_group_sync_observer.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check_op.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"

namespace {

const void* const kLaunchpadTabGroupSyncObserverKey =
    &kLaunchpadTabGroupSyncObserverKey;

bool UnpinIfPresent(tab_groups::TabGroupSyncService* service,
                    const tab_groups::TabGroupId& group_id) {
  std::optional<tab_groups::SavedTabGroup> saved_group =
      service->GetGroup(group_id);
  if (!saved_group.has_value()) {
    return false;
  }
  if (saved_group->is_pinned()) {
    service->UpdateGroupPosition(saved_group->saved_guid(),
                                 /*is_pinned=*/false,
                                 /*new_index=*/std::nullopt);
  }
  return true;
}

}  // namespace

LaunchpadTabGroupSyncObserver::LaunchpadTabGroupSyncObserver() = default;

LaunchpadTabGroupSyncObserver::~LaunchpadTabGroupSyncObserver() = default;

// static
void LaunchpadTabGroupSyncObserver::UnpinOrDefer(
    tab_groups::TabGroupSyncService* service,
    const tab_groups::TabGroupId& group_id) {
  if (!service || UnpinIfPresent(service, group_id)) {
    return;
  }
  auto* observer = static_cast<LaunchpadTabGroupSyncObserver*>(
      service->GetUserData(kLaunchpadTabGroupSyncObserverKey));
  if (!observer) {
    auto new_observer = std::make_unique<LaunchpadTabGroupSyncObserver>();
    observer = new_observer.get();
    service->SetUserData(kLaunchpadTabGroupSyncObserverKey,
                         std::move(new_observer));
  }
  observer->Defer(service, group_id);
}

void LaunchpadTabGroupSyncObserver::Defer(
    tab_groups::TabGroupSyncService* service,
    const tab_groups::TabGroupId& group_id) {
  if (is_initialized_) {
    return;
  }
  pending_group_ids_.insert(group_id);
  if (!observation_.IsObserving()) {
    service_ = service;
    // `AddObserver()` synchronously invokes `OnInitialized()` if `service_`
    // is already initialized.
    observation_.Observe(service_);
  } else {
    CHECK_EQ(service_, service);
  }
}

void LaunchpadTabGroupSyncObserver::OnInitialized() {
  if (!service_) {
    return;
  }
  is_initialized_ = true;
  for (const tab_groups::TabGroupId& group_id : pending_group_ids_) {
    UnpinIfPresent(service_, group_id);
  }
  pending_group_ids_.clear();
  observation_.Reset();
  service_ = nullptr;
}

void LaunchpadTabGroupSyncObserver::OnWillBeDestroyed() {
  pending_group_ids_.clear();
  observation_.Reset();
  service_ = nullptr;
}
