// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/saved_tab_groups/public/android/tab_group_sync_conversions_bridge.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/android/jni_string.h"
#include "base/uuid.h"
#include "components/saved_tab_groups/public/android/tab_group_sync_conversions_utils.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/saved_tab_group_tab.h"
#include "components/tab_groups/android/tab_group_id_jni_conversion.h"
#include "components/tab_groups/tab_group_id.h"
#include "third_party/jni_zero/default_conversions.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/saved_tab_groups/public/conversion_utils_jni_headers/TabGroupSyncConversionsBridge_jni.h"

using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace tab_groups {
namespace {

// Unspecified tab position is represented as -1 in Java.
constexpr int kInvalidTabPosition = -1;

// Helper method to create a Java SavedTabGroupTab, and optionally add it to
// a group if a non-null |j_tab_group| is specified.
static ScopedJavaLocalRef<JSavedTabGroupTab>
JNI_TabGroupSyncConversionsBridge_createTabAndMaybeAddToGroup(
    JNIEnv* env,
    const SavedTabGroupTab& tab,
    JavaRef<JSavedTabGroup> j_tab_group) {
  auto j_local_tab_id = ToJavaTabId(tab.local_tab_id());

  return TabGroupSyncConversionsBridgeJni::createTabAndMaybeAddToGroup(
      env, tab.saved_tab_guid().AsLowercaseString(), j_local_tab_id,
      tab.saved_group_guid().AsLowercaseString(),
      static_cast<int32_t>(tab.position().value_or(kInvalidTabPosition)),
      tab.url(), tab.title(),
      tab.creation_time().InMillisecondsSinceUnixEpoch(),
      tab.update_time().InMillisecondsSinceUnixEpoch(),
      tab.creator_cache_guid().value_or(std::string()),
      tab.last_updater_cache_guid().value_or(std::string()), j_tab_group);
}

// Helper method to create a Java SavedTabGroup. This doesn't include the tabs.
static ScopedJavaLocalRef<JSavedTabGroup>
JNI_TabGroupSyncConversionsBridge_createGroup(JNIEnv* env,
                                              const SavedTabGroup& group) {
  auto j_local_id = TabGroupSyncConversionsBridge::ToJavaTabGroupId(
      env, group.local_group_id());
  std::optional<std::string_view> collaboration_id;
  if (group.collaboration_id().has_value()) {
    collaboration_id = group.collaboration_id()->value();
  }
  auto j_archival_time =
      group.archival_time().has_value()
          ? group.archival_time().value().InMillisecondsSinceUnixEpoch()
          : -1;

  return TabGroupSyncConversionsBridgeJni::createGroup(
      env, group.saved_guid().AsLowercaseString(), j_local_id, group.title(),
      static_cast<int32_t>(group.color()),
      group.creation_time().InMillisecondsSinceUnixEpoch(),
      group.update_time().InMillisecondsSinceUnixEpoch(),
      group.creator_cache_guid().value_or(std::string()),
      group.last_updater_cache_guid().value_or(std::string()), collaboration_id,
      j_archival_time);
}

}  // namespace

// Java-to-native conversion helper methods.

// static
static void JNI_TabGroupSyncConversionsBridge_UpdateVisualData(
    JNIEnv* env,
    int64_t j_group_ptr,
    JavaRef<JLocalTabGroupId> j_group_id,
    std::optional<std::u16string>&& title,
    int32_t j_color) {
  // Set visuals on the given SavedTabGroup.
  SavedTabGroup* group = reinterpret_cast<SavedTabGroup*>(j_group_ptr);
  if (j_group_id) {
    group->SetLocalGroupId(
        TabGroupSyncConversionsBridge::FromJavaTabGroupId(env, j_group_id));
  }

  if (title) {
    group->SetTitle(std::move(*title));
  }
  group->SetColor(static_cast<tab_groups::TabGroupColorId>(j_color));
}

// static
static void JNI_TabGroupSyncConversionsBridge_AddTab(
    int64_t j_group_ptr,
    int32_t j_tab_id,
    const std::u16string& title,
    const GURL& url) {
  SavedTabGroup* group = reinterpret_cast<SavedTabGroup*>(j_group_ptr);

  // Add a tab to the given SavedTabGroup.
  LocalTabID tab_id = FromJavaTabId(j_tab_id);

  SavedTabGroupTab tab(url, title, group->saved_guid(),
                       /*position=*/std::nullopt,
                       /*saved_tab_guid=*/std::nullopt, tab_id);
  group->AddTabLocally(std::move(tab));
}

// Native-to-Java conversion helper methods.

// static
ScopedJavaLocalRef<JSavedTabGroup> TabGroupSyncConversionsBridge::CreateGroup(
    JNIEnv* env,
    const SavedTabGroup& group) {
  auto j_tab_group = JNI_TabGroupSyncConversionsBridge_createGroup(env, group);
  for (const auto& tab : group.saved_tabs()) {
    JNI_TabGroupSyncConversionsBridge_createTabAndMaybeAddToGroup(env, tab,
                                                                  j_tab_group);
  }

  return j_tab_group;
}

// static
LocalTabGroupID TabGroupSyncConversionsBridge::FromJavaTabGroupId(
    JNIEnv* env,
    JavaRef<JLocalTabGroupId> j_group_id) {
  return TabGroupSyncConversionsBridgeJni::getNativeTabGroupId(env, j_group_id)
      .token();
}

// static
ScopedJavaLocalRef<JLocalTabGroupId>
TabGroupSyncConversionsBridge::ToJavaTabGroupId(
    JNIEnv* env,
    const std::optional<LocalTabGroupID>& group_id) {
  return group_id.has_value()
             ? TabGroupSyncConversionsBridgeJni::createJavaTabGroupId(
                   env, TabGroupId::FromRawToken(group_id.value()))
             : nullptr;
}

// static
void TabGroupSyncConversionsBridge::FillNativeSavedTabGroup(
    JNIEnv* env,
    const int64_t native_saved_tab_group_ptr,
    JavaRef<JSavedTabGroup> j_saved_tab_group) {
  TabGroupSyncConversionsBridgeJni::toNativeSavedTabGroup(
      env, native_saved_tab_group_ptr, j_saved_tab_group);
}

}  // namespace tab_groups

DEFINE_JNI(TabGroupSyncConversionsBridge)
