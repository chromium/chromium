// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SAVED_TAB_GROUPS_PUBLIC_ANDROID_TAB_GROUP_SYNC_CONVERSIONS_UTILS_H_
#define COMPONENTS_SAVED_TAB_GROUPS_PUBLIC_ANDROID_TAB_GROUP_SYNC_CONVERSIONS_UTILS_H_

#include <optional>

#include "base/uuid.h"
#include "components/saved_tab_groups/public/conversion_utils_jni_headers/TabGroupSyncConversionsBridge_shared_jni.h"
#include "components/saved_tab_groups/public/types.h"
#include "third_party/jni_zero/jni_zero.h"

namespace tab_groups {

// Converts a Java local tab ID to its native representation.
LocalTabID FromJavaTabId(int tab_id);

// Converts a local tab ID in native to its Java counterpart. If tab ID isn't
// present, -1 will be returned.
int32_t ToJavaTabId(const std::optional<LocalTabID>& tab_id);

// Converts a base::Uuid to a Java string.
jni_zero::ScopedJavaLocalRef<jstring> UuidToJavaString(JNIEnv* env,
                                                       const base::Uuid& uuid);

// Converts a Java string to base::Uuid.
base::Uuid JavaStringToUuid(JNIEnv* env, jni_zero::JavaRef<jstring> j_uuid);

// Converts a Java sync or local group ID to EitherGroupID.
EitherGroupID JavaSyncOrLocalGroupIdToEitherGroupId(
    JNIEnv* env,
    const std::string& sync_group_id,
    jni_zero::JavaRef<JLocalTabGroupId> j_local_group_id);

}  // namespace tab_groups

#endif  // COMPONENTS_SAVED_TAB_GROUPS_PUBLIC_ANDROID_TAB_GROUP_SYNC_CONVERSIONS_UTILS_H_
