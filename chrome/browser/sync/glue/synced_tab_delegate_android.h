// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SYNC_GLUE_SYNCED_TAB_DELEGATE_ANDROID_H_
#define CHROME_BROWSER_SYNC_GLUE_SYNCED_TAB_DELEGATE_ANDROID_H_

#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/uuid.h"
#include "chrome/browser/ui/sync/tab_contents_synced_tab_delegate.h"
#include "components/sync_sessions/synced_tab_delegate.h"

namespace content {
class WebContents;
}

class Profile;
class SupervisedUserNavigationObserver;
class TabAndroidDataProvider;

namespace tasks {
class TaskTabHelper;
}

// On Android a tab can exist even without web contents.

// SyncedTabDelegateAndroid specializes TabContentsSyncedTabDelegate with
// support for setting web contents on a late stage (for placeholder tabs),
// when the tab is brought to memory.
class SyncedTabDelegateAndroid : public TabContentsSyncedTabDelegate {
 public:
  explicit SyncedTabDelegateAndroid(
      TabAndroidDataProvider* tab_android_data_provider);

  SyncedTabDelegateAndroid(const SyncedTabDelegateAndroid&) = delete;
  SyncedTabDelegateAndroid& operator=(const SyncedTabDelegateAndroid&) = delete;

  ~SyncedTabDelegateAndroid() override;

  // SyncedTabDelegate:
  SessionID GetWindowId() const override;
  SessionID GetSessionId() const override;
  std::optional<base::Uuid> GetSavedTabGuid() const override;
  bool IsPlaceholderTab() const override;
  std::unique_ptr<SyncedTabDelegate> ReadPlaceholderTabSnapshotIfItShouldSync(
      sync_sessions::SyncSessionsClient* sessions_client) override;

  // Set the web contents and associated tab helpers for this tab.
  void SetWebContents(
      content::WebContents* web_contents,
      tasks::TaskTabHelper* task_tab_helper,
      SupervisedUserNavigationObserver* supervised_user_navigation_observer);

  // Set web contents to null.
  void ResetWebContents();

  static SessionID SessionIdFromAndroidId(int android_tab_id);

  // Returns the saved tab GUID for `android_tab_id` when it belongs to an open,
  // non-shared, non-archived saved tab group in `profile`, or `std::nullopt`
  // otherwise.
  static std::optional<base::Uuid> GetSavedTabGuidForTab(Profile* profile,
                                                         int android_tab_id);

 private:
  const raw_ptr<TabAndroidDataProvider> tab_android_data_provider_;
};

#endif  // CHROME_BROWSER_SYNC_GLUE_SYNCED_TAB_DELEGATE_ANDROID_H_
