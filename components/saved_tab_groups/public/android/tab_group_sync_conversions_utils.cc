// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/saved_tab_groups/public/android/tab_group_sync_conversions_utils.h"

#include <optional>

#include "base/uuid.h"
#include "components/saved_tab_groups/public/android/tab_group_sync_conversions_bridge.h"
#include "components/saved_tab_groups/public/types.h"
#include "third_party/jni_zero/jni_zero.h"

using jni_zero::JavaRef;

namespace tab_groups {
namespace {

// Invalid IDs are represented as -1 in the JNI bridge.
constexpr int kInvalidTabId = -1;

}  // namespace

LocalTabID FromJavaTabId(int tab_id) {
  return tab_id;
}

int32_t ToJavaTabId(const std::optional<LocalTabID>& tab_id) {
  return tab_id.value_or(kInvalidTabId);
}

EitherGroupID JavaSyncOrLocalGroupIdToEitherGroupId(
    JNIEnv* env,
    const std::string& sync_group_id,
    JavaRef<JLocalTabGroupId> j_local_group_id) {
  if (j_local_group_id.is_null()) {
    return base::Uuid::ParseLowercase(sync_group_id);
  } else {
    LocalTabGroupID local_group_id =
        TabGroupSyncConversionsBridge::FromJavaTabGroupId(env,
                                                          j_local_group_id);
    return local_group_id;
  }
}

}  // namespace tab_groups
