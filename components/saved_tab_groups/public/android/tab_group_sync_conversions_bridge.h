// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SAVED_TAB_GROUPS_PUBLIC_ANDROID_TAB_GROUP_SYNC_CONVERSIONS_BRIDGE_H_
#define COMPONENTS_SAVED_TAB_GROUPS_PUBLIC_ANDROID_TAB_GROUP_SYNC_CONVERSIONS_BRIDGE_H_

#include "components/saved_tab_groups/public/conversion_utils_jni_headers/TabGroupSyncConversionsBridge_shared_jni.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "third_party/jni_zero/jni_zero.h"

namespace tab_groups {

// A helper class for creating Java SavedTabGroup instances from its native
// counterpart.
class TabGroupSyncConversionsBridge {
 public:
  // Creates a Java SavedTabGroup from the given |group|.
  static jni_zero::ScopedJavaLocalRef<JSavedTabGroup> CreateGroup(
      JNIEnv* env,
      const SavedTabGroup& group);

  // Converts a Java local tab group ID to its native representation.
  static LocalTabGroupID FromJavaTabGroupId(
      JNIEnv* env,
      jni_zero::JavaRef<JLocalTabGroupId> j_group_id);

  // Converts a local tab group ID in native to Java. If the tab group ID isn't
  // present, null will be returned.
  static jni_zero::ScopedJavaLocalRef<JLocalTabGroupId> ToJavaTabGroupId(
      JNIEnv* env,
      const std::optional<LocalTabGroupID>& group_id);

  // Fills in into a native SavedTabGroup object referred by its native pointer
  // from its Java counterpart.
  static void FillNativeSavedTabGroup(
      JNIEnv* env,
      const int64_t native_saved_tab_group_ptr,
      jni_zero::JavaRef<JSavedTabGroup> j_saved_tab_group);

 private:
  TabGroupSyncConversionsBridge() = default;
};

}  // namespace tab_groups

#endif  // COMPONENTS_SAVED_TAB_GROUPS_PUBLIC_ANDROID_TAB_GROUP_SYNC_CONVERSIONS_BRIDGE_H_
