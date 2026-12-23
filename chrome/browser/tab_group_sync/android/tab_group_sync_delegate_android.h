// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TAB_GROUP_SYNC_ANDROID_TAB_GROUP_SYNC_DELEGATE_ANDROID_H_
#define CHROME_BROWSER_TAB_GROUP_SYNC_ANDROID_TAB_GROUP_SYNC_DELEGATE_ANDROID_H_

#include <memory>

#include "base/uuid.h"
#include "chrome/browser/tab_group_sync/delegate_jni_headers/TabGroupSyncDelegate_shared_jni.h"
#include "components/saved_tab_groups/delegate/tab_group_sync_delegate.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/types.h"
#include "third_party/jni_zero/jni_zero.h"

class Profile;

namespace tab_groups {

// Android implementation of TabGroupSyncDelegate. Owns the Java object and
// passes all the calls to it which hosts all the interaction logic.
class TabGroupSyncDelegateAndroid : public TabGroupSyncDelegate {
 public:
  // `profile` must be non-null and not off-the-record.
  TabGroupSyncDelegateAndroid(
      Profile* profile,
      jni_zero::JavaRef<JTabGroupSyncDelegate_Deps> j_delegate_deps);
  ~TabGroupSyncDelegateAndroid() override;

  // TabGroupSyncDelegate implementation.
  std::optional<LocalTabGroupID> HandleOpenTabGroupRequest(
      const base::Uuid& sync_tab_group_id,
      std::unique_ptr<TabGroupActionContext> context) override;
  void CreateLocalTabGroup(const SavedTabGroup& tab_group) override;
  void CloseLocalTabGroup(const LocalTabGroupID& local_id) override;
  void ConnectLocalTabGroup(const SavedTabGroup& group) override;
  void DisconnectLocalTabGroup(const LocalTabGroupID& local_id) override;
  void UpdateLocalTabGroup(const SavedTabGroup& group) override;
  std::vector<LocalTabGroupID> GetLocalTabGroupIds() override;
  std::vector<LocalTabID> GetLocalTabIdsForTabGroup(
      const LocalTabGroupID& local_tab_group_id) override;
  std::set<LocalTabID> GetSelectedTabs() override;
  std::u16string GetTabTitle(const LocalTabID& local_tab_id) override;
  std::unique_ptr<SavedTabGroup> CreateSavedTabGroupFromLocalGroup(
      const LocalTabGroupID& local_tab_group_id) override;
  std::unique_ptr<ScopedLocalObservationPauser>
  CreateScopedLocalObserverPauser() override;

 private:
  // A reference to the Java counterpart of this class. See
  // TabGroupSyncServiceDelegate.java.
  jni_zero::ScopedJavaGlobalRef<JTabGroupSyncDelegate> java_obj_;
};

}  // namespace tab_groups

#endif  // CHROME_BROWSER_TAB_GROUP_SYNC_ANDROID_TAB_GROUP_SYNC_DELEGATE_ANDROID_H_
