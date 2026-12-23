// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/tab_group_sync/android/tab_group_sync_delegate_android.h"

#include "base/android/jni_string.h"
#include "base/check.h"
#include "chrome/browser/profiles/profile.h"
#include "components/saved_tab_groups/public/android/tab_group_sync_conversions_bridge.h"
#include "components/saved_tab_groups/public/android/tab_group_sync_conversions_utils.h"
#include "components/saved_tab_groups/public/types.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/tab_group_sync/delegate_jni_headers/TabGroupSyncDelegate_jni.h"

namespace tab_groups {

TabGroupSyncDelegateAndroid::TabGroupSyncDelegateAndroid(
    Profile* profile,
    jni_zero::JavaRef<JTabGroupSyncDelegate_Deps> j_delegate_deps) {
  CHECK(profile);
  CHECK(!profile->IsOffTheRecord());
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_obj_.Reset(
      env, TabGroupSyncDelegateJni::create(env, profile, j_delegate_deps));
}

TabGroupSyncDelegateAndroid::~TabGroupSyncDelegateAndroid() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_obj_->destroy(env);
}

std::optional<LocalTabGroupID>
TabGroupSyncDelegateAndroid::HandleOpenTabGroupRequest(
    const base::Uuid& sync_tab_group_id,
    std::unique_ptr<TabGroupActionContext> context) {
  return std::nullopt;
}

std::unique_ptr<ScopedLocalObservationPauser>
TabGroupSyncDelegateAndroid::CreateScopedLocalObserverPauser() {
  return nullptr;
}

void TabGroupSyncDelegateAndroid::CreateLocalTabGroup(
    const SavedTabGroup& tab_group) {}

void TabGroupSyncDelegateAndroid::CloseLocalTabGroup(
    const LocalTabGroupID& local_id) {}

void TabGroupSyncDelegateAndroid::ConnectLocalTabGroup(
    const SavedTabGroup& group) {}

void TabGroupSyncDelegateAndroid::DisconnectLocalTabGroup(
    const LocalTabGroupID& local_id) {}

void TabGroupSyncDelegateAndroid::UpdateLocalTabGroup(
    const SavedTabGroup& group) {}

std::vector<LocalTabGroupID>
TabGroupSyncDelegateAndroid::GetLocalTabGroupIds() {
  return std::vector<LocalTabGroupID>();
}

std::vector<LocalTabID> TabGroupSyncDelegateAndroid::GetLocalTabIdsForTabGroup(
    const LocalTabGroupID& local_tab_group_id) {
  return std::vector<LocalTabID>();
}

std::set<LocalTabID> TabGroupSyncDelegateAndroid::GetSelectedTabs() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  std::vector<int32_t> selected_tabs = java_obj_->getSelectedTabs(env);
  return std::set<LocalTabID>(selected_tabs.begin(), selected_tabs.end());
}

std::u16string TabGroupSyncDelegateAndroid::GetTabTitle(
    const LocalTabID& local_tab_id) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return java_obj_->getTabTitle(env, ToJavaTabId(local_tab_id));
}

std::unique_ptr<SavedTabGroup>
TabGroupSyncDelegateAndroid::CreateSavedTabGroupFromLocalGroup(
    const LocalTabGroupID& local_tab_group_id) {
  return nullptr;
}

}  // namespace tab_groups

DEFINE_JNI(TabGroupSyncDelegate)
