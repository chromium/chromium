// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/sync/glue/synced_tab_delegate_android.h"

#include <optional>

#include "base/feature_list.h"
#include "base/memory/ref_counted.h"
#include "base/uuid.h"
#include "chrome/browser/android/tab_android_data_provider.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sync/glue/synced_window_delegates_getter_android.h"
#include "chrome/browser/sync/glue/web_contents_state_synced_tab_delegate.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/browser/ui/sync/tab_contents_synced_tab_delegate.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/saved_tab_group_tab.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/sessions/core/session_id.h"
#include "components/sync_sessions/features.h"
#include "components/sync_sessions/sync_sessions_client.h"
#include "components/sync_sessions/synced_window_delegate.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"

namespace {

bool ContainsURLThatShouldSync(
    const std::vector<sessions::SerializedNavigationEntry>& navigations,
    sync_sessions::SyncSessionsClient* sessions_client) {
  for (const sessions::SerializedNavigationEntry& entry : navigations) {
    if (sessions_client->ShouldSyncURL(entry.virtual_url())) {
      return true;
    }
  }
  return false;
}

}  // namespace

SyncedTabDelegateAndroid::SyncedTabDelegateAndroid(
    TabAndroidDataProvider* tab_android_data_provider)
    : tab_android_data_provider_(tab_android_data_provider) {}

SyncedTabDelegateAndroid::~SyncedTabDelegateAndroid() = default;

SessionID SyncedTabDelegateAndroid::GetWindowId() const {
  return tab_android_data_provider_->GetWindowId();
}

SessionID SyncedTabDelegateAndroid::GetSessionId() const {
  return SessionIdFromAndroidId(tab_android_data_provider_->GetAndroidId());
}

std::optional<base::Uuid> SyncedTabDelegateAndroid::GetSavedTabGuid() const {
  Profile* profile = GetProfile();
  if (!profile) {
    const SessionID window_id = tab_android_data_provider_->GetWindowId();
    if (window_id.is_valid()) {
      if (TabModel* tab_model =
              TabModelList::FindTabModelWithWindowSessionId(window_id)) {
        profile = tab_model->GetProfile();
      }
    }
  }
  return GetSavedTabGuidForTab(profile,
                               tab_android_data_provider_->GetAndroidId());
}

bool SyncedTabDelegateAndroid::IsPlaceholderTab() const {
  return web_contents() == nullptr;
}

// This function creates a synced tab delegate for a tab that was previously
// known as a placeholder tab. After the new synced tab delegate has been
// created, the associated tab should no longer be seen as a placeholder tab.
std::unique_ptr<sync_sessions::SyncedTabDelegate>
SyncedTabDelegateAndroid::ReadPlaceholderTabSnapshotIfItShouldSync(
    sync_sessions::SyncSessionsClient* sessions_client) {
  std::unique_ptr<WebContentsStateByteBuffer> web_contents_byte_buffer =
      tab_android_data_provider_->GetWebContentsByteBuffer();

  // If the web contents is null return a nullptr to the callback to be handled
  // in local_session_event_handler.
  if (!web_contents_byte_buffer) {
    return nullptr;
  }

  if (base::FeatureList::IsEnabled(
          sync_sessions::kOptimizeAssociateWindowsAndroid)) {
    bool is_off_the_record;
    int current_entry_index;
    std::vector<sessions::SerializedNavigationEntry> navigations;
    // This is duplicating the navigation entry extraction, but it's still far
    // cheaper than creating an empty WebContents.
    bool success = WebContentsState::ExtractNavigationEntries(
        web_contents_byte_buffer->GetBuffer(),
        web_contents_byte_buffer->state_version(), &is_off_the_record,
        &current_entry_index, &navigations);

    if (!success || !ContainsURLThatShouldSync(navigations, sessions_client)) {
      return nullptr;
    }
  }

  TabModel* tab_model = TabModelList::FindTabModelWithWindowSessionId(
      tab_android_data_provider_->GetWindowId());
  CHECK(tab_model, base::NotFatalUntil::M163);
  Profile* profile = tab_model->GetProfile();

  return WebContentsStateSyncedTabDelegate::Create(
      profile, tab_android_data_provider_, web_contents_byte_buffer.get());
}

void SyncedTabDelegateAndroid::SetWebContents(
    content::WebContents* web_contents,
    tasks::TaskTabHelper* task_tab_helper,
    SupervisedUserNavigationObserver* supervised_user_navigation_observer) {
  TabContentsSyncedTabDelegate::SetWebContents(
      web_contents, task_tab_helper, supervised_user_navigation_observer);
}

void SyncedTabDelegateAndroid::ResetWebContents() {
  TabContentsSyncedTabDelegate::SetWebContents(nullptr, nullptr, nullptr);
}

SessionID SyncedTabDelegateAndroid::SessionIdFromAndroidId(int android_tab_id) {
  // Increment with 1 since SessionID considers zero as invalid value, whereas
  // Android IDs start at 0.
  // TODO(crbug.com/41395165): Returning SessionID instances that haven't been
  // generated with SessionID::NewUnique() is problematic or at least hard to
  // reason about, due to possible conflicts in case they were put together or
  // compared with regular SessionID instances. We should either migrate this
  // whole class hierarchy away from type SessionID, or alternative unify the ID
  // generation between Android and SessionIDs.
  return SessionID::FromSerializedValue(1 + android_tab_id);
}

// static
std::optional<base::Uuid> SyncedTabDelegateAndroid::GetSavedTabGuidForTab(
    Profile* profile,
    int android_tab_id) {
  if (!profile || profile->IsOffTheRecord() || android_tab_id < 0) {
    return std::nullopt;
  }

  tab_groups::TabGroupSyncService* tab_group_sync_service =
      tab_groups::TabGroupSyncServiceFactory::GetForProfile(profile);
  if (!tab_group_sync_service) {
    return std::nullopt;
  }

  for (const tab_groups::SavedTabGroup* group :
       tab_group_sync_service->ReadAllGroups()) {
    if (group->is_shared_tab_group() || !group->local_group_id().has_value() ||
        group->archival_time().has_value()) {
      continue;
    }
    const tab_groups::SavedTabGroupTab* saved_tab =
        group->GetTab(android_tab_id);
    if (saved_tab && saved_tab->saved_tab_guid().is_valid()) {
      return saved_tab->saved_tab_guid();
    }
  }
  return std::nullopt;
}
