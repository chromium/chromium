// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/saved_tab_groups/public/android/tab_group_sync_conversions_bridge.h"

#include <optional>
#include <vector>

#include "base/android/jni_string.h"
#include "base/uuid.h"
#include "components/saved_tab_groups/public/android/tab_group_sync_conversions_utils.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/saved_tab_group_tab.h"
#include "components/tab_groups/android/tab_group_id_jni_conversion.h"
#include "components/tab_groups/tab_group_id.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/saved_tab_groups/public/conversion_utils_jni_headers/TabGroupSyncConversionsBridge_jni.h"

using base::android::ConvertJavaStringToUTF16;
using base::android::ConvertUTF16ToJavaString;
using base::android::ConvertUTF8ToJavaString;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace tab_groups {
namespace {

// Unspecified tab position is represented as -1 in Java.
constexpr int kInvalidTabPosition = -1;

// Converts collaboration group ID to Java. If the collaboration group ID is
// not present, null is returned.
ScopedJavaLocalRef<jstring> ToJavaCollaborationId(
    JNIEnv* env,
    const std::optional<syncer::CollaborationId>& collaboration_id) {
  return collaboration_id.has_value()
             ? ConvertUTF8ToJavaString(env, collaboration_id->value())
             : ScopedJavaLocalRef<jstring>();
}

// Helper method to create a Java SavedTabGroupTab, and optionally add it to
// a group if a non-null |j_tab_group| is specified.
static ScopedJavaLocalRef<JSavedTabGroupTab>
JNI_TabGroupSyncConversionsBridge_createTabAndMaybeAddToGroup(
    JNIEnv* env,
    const SavedTabGroupTab& tab,
    JavaRef<JSavedTabGroup> j_tab_group) {
  auto j_sync_tab_id = UuidToJavaString(env, tab.saved_tab_guid());
  auto j_local_tab_id = ToJavaTabId(tab.local_tab_id());
  auto j_sync_group_id = UuidToJavaString(env, tab.saved_group_guid());
  auto j_url = url::GURLAndroid::FromNativeGURL(env, tab.url());
  auto j_creator_cache_guid = ConvertUTF8ToJavaString(
      env, tab.creator_cache_guid().value_or(std::string()));
  auto j_last_updater_cache_guid = ConvertUTF8ToJavaString(
      env, tab.last_updater_cache_guid().value_or(std::string()));

  return TabGroupSyncConversionsBridgeJni::createTabAndMaybeAddToGroup(
      env, j_sync_tab_id, j_local_tab_id, j_sync_group_id,
      static_cast<int32_t>(tab.position().value_or(kInvalidTabPosition)), j_url,
      ConvertUTF16ToJavaString(env, tab.title()),
      tab.creation_time().InMillisecondsSinceUnixEpoch(),
      tab.update_time().InMillisecondsSinceUnixEpoch(), j_creator_cache_guid,
      j_last_updater_cache_guid, j_tab_group);
}

// Helper method to create a Java SavedTabGroup. This doesn't include the tabs.
static ScopedJavaLocalRef<JSavedTabGroup>
JNI_TabGroupSyncConversionsBridge_createGroup(JNIEnv* env,
                                              const SavedTabGroup& group) {
  auto j_sync_id = UuidToJavaString(env, group.saved_guid());
  auto j_local_id = TabGroupSyncConversionsBridge::ToJavaTabGroupId(
      env, group.local_group_id());
  auto j_creator_cache_guid = ConvertUTF8ToJavaString(
      env, group.creator_cache_guid().value_or(std::string()));
  auto j_last_updater_cache_guid = ConvertUTF8ToJavaString(
      env, group.last_updater_cache_guid().value_or(std::string()));
  auto j_collaboration_id =
      ToJavaCollaborationId(env, group.collaboration_id());
  auto j_archival_time =
      group.archival_time().has_value()
          ? group.archival_time().value().InMillisecondsSinceUnixEpoch()
          : -1;

  return TabGroupSyncConversionsBridgeJni::createGroup(
      env, j_sync_id, j_local_id, ConvertUTF16ToJavaString(env, group.title()),
      static_cast<int32_t>(group.color()),
      group.creation_time().InMillisecondsSinceUnixEpoch(),
      group.update_time().InMillisecondsSinceUnixEpoch(), j_creator_cache_guid,
      j_last_updater_cache_guid, j_collaboration_id, j_archival_time);
}

}  // namespace

// Java-to-native conversion helper methods.

// static
static void JNI_TabGroupSyncConversionsBridge_UpdateVisualData(
    JNIEnv* env,
    int64_t j_group_ptr,
    JavaRef<JLocalTabGroupId> j_group_id,
    JavaRef<jstring> j_title,
    int32_t j_color) {
  // Set visuals on the given SavedTabGroup.
  SavedTabGroup* group = reinterpret_cast<SavedTabGroup*>(j_group_ptr);
  if (j_group_id) {
    group->SetLocalGroupId(
        TabGroupSyncConversionsBridge::FromJavaTabGroupId(env, j_group_id));
  }

  if (j_title) {
    group->SetTitle(ConvertJavaStringToUTF16(env, j_title));
  }
  group->SetColor(static_cast<tab_groups::TabGroupColorId>(j_color));
}

// static
static void JNI_TabGroupSyncConversionsBridge_AddTab(JNIEnv* env,
                                                     int64_t j_group_ptr,
                                                     int32_t j_tab_id,
                                                     JavaRef<jstring> j_title,
                                                     JavaRef<JGURL> j_url) {
  SavedTabGroup* group = reinterpret_cast<SavedTabGroup*>(j_group_ptr);

  // Add a tab to the given SavedTabGroup.
  LocalTabID tab_id = FromJavaTabId(j_tab_id);
  std::u16string title =
      j_title ? ConvertJavaStringToUTF16(env, j_title) : std::u16string();
  GURL url = url::GURLAndroid::ToNativeGURL(env, j_url);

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
