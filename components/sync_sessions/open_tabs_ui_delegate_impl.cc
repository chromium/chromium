// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_sessions/open_tabs_ui_delegate_impl.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/time/time.h"
#include "components/sync/base/features.h"
#include "components/sync_sessions/session_sync_prefs.h"
#include "components/sync_sessions/sync_sessions_client.h"
#include "components/sync_sessions/synced_session_tracker.h"

namespace sync_sessions {
namespace {

void EraseExpiredForeignSessions(std::vector<const SyncedSession*>& sessions) {
  if (!base::FeatureList::IsEnabled(syncer::kSyncCrossDevice14DayExpiry)) {
    return;
  }
  const base::Time now = base::Time::Now();
  std::erase_if(sessions, [now](const SyncedSession* session) {
    return now - session->GetModifiedTime() > base::Days(14);
  });
}

}  // namespace

OpenTabsUIDelegateImpl::OpenTabsUIDelegateImpl(
    SyncSessionsClient* sessions_client,
    const SyncedSessionTracker* session_tracker,
    const DeleteForeignSessionCallback& delete_foreign_session_cb)
    : sessions_client_(sessions_client),
      session_tracker_(session_tracker),
      delete_foreign_session_cb_(delete_foreign_session_cb) {}

OpenTabsUIDelegateImpl::~OpenTabsUIDelegateImpl() = default;

bool OpenTabsUIDelegateImpl::GetAllForeignSessions(
    std::vector<const SyncedSession*>* sessions,
    ForeignSessionFilter filter) {
  *sessions = session_tracker_->LookupAllForeignSessions(
      filter == ForeignSessionFilter::kAll ? SyncedSessionTracker::NAMED
                                           : SyncedSessionTracker::PRESENTABLE);
  EraseExpiredForeignSessions(*sessions);
  std::ranges::sort(
      *sessions, std::greater(),
      [](const SyncedSession* session) { return session->GetModifiedTime(); });
  // Filter out sessions that the user has hidden via `SessionSyncPrefs` when
  // per-device tab visibility settings are enabled and presentable sessions
  // are requested.
  if (filter == ForeignSessionFilter::kPresentable &&
      SessionSyncPrefs::IsDeviceTabVisibilityEnabled()) {
    std::erase_if(*sessions, [this](const SyncedSession* session) {
      return sessions_client_->GetSessionSyncPrefs()->GetSessionVisibility(
                 session->GetSessionTag()) == SessionVisibility::kHidden;
    });
  }
  return !sessions->empty();
}

base::flat_map<std::string, base::Time>
OpenTabsUIDelegateImpl::GetAllForeignSessionLastModifiedTimes() const {
  std::vector<const SyncedSession*> sessions =
      session_tracker_->LookupAllForeignSessions(
          SyncedSessionTracker::PRESENTABLE);
  EraseExpiredForeignSessions(sessions);
  std::vector<std::pair<std::string, base::Time>> timestamps;
  timestamps.reserve(sessions.size());
  for (const SyncedSession* session : sessions) {
    timestamps.emplace_back(session->GetSessionTag(),
                            session->GetModifiedTime());
  }
  return base::flat_map<std::string, base::Time>(std::move(timestamps));
}

std::vector<const sessions::SessionWindow*>
OpenTabsUIDelegateImpl::GetForeignSession(const std::string& tag) {
  if (session_tracker_->IsCurrentOrRecentLocalSession(tag)) {
    return {};
  }
  return session_tracker_->LookupSessionWindows(tag);
}

bool OpenTabsUIDelegateImpl::GetForeignTab(const std::string& tag,
                                           const SessionID tab_id,
                                           const sessions::SessionTab** tab) {
  if (session_tracker_->IsCurrentOrRecentLocalSession(tag)) {
    *tab = nullptr;
    return false;
  }
  *tab = session_tracker_->LookupSessionTab(tag, tab_id);
  return *tab != nullptr;
}

bool OpenTabsUIDelegateImpl::GetForeignSessionTabs(
    const std::string& tag,
    std::vector<const sessions::SessionTab*>* tabs) {
  std::vector<const sessions::SessionWindow*> windows = GetForeignSession(tag);
  if (windows.empty()) {
    return false;
  }

  // Prune those tabs that are not syncable or are NewTabPage, then sort them
  // from most recent to least recent, independent of which window the tabs were
  // from.
  for (const sessions::SessionWindow* window : windows) {
    for (const std::unique_ptr<sessions::SessionTab>& tab : window->tabs) {
      if (tab->navigations.empty()) {
        continue;
      }
      const sessions::SerializedNavigationEntry& current_navigation =
          tab->navigations.at(tab->normalized_navigation_index());
      if (!sessions_client_->ShouldSyncURL(current_navigation.virtual_url())) {
        continue;
      }
      tabs->push_back(tab.get());
    }
  }
  std::ranges::stable_sort(
      *tabs, std::greater(),
      [](const sessions::SessionTab* tab) { return tab->timestamp; });
  return true;
}

void OpenTabsUIDelegateImpl::DeleteForeignSession(const std::string& tag) {
  delete_foreign_session_cb_.Run(tag);
}

bool OpenTabsUIDelegateImpl::GetLocalSession(
    const SyncedSession** local_session) {
  *local_session = session_tracker_->LookupLocalSession();
  return *local_session != nullptr;
}

}  // namespace sync_sessions
