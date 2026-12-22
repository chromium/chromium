// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OFFLINE_ITEMS_COLLECTION_CORE_ANDROID_OFFLINE_ITEM_SHARE_INFO_BRIDGE_H_
#define COMPONENTS_OFFLINE_ITEMS_COLLECTION_CORE_ANDROID_OFFLINE_ITEM_SHARE_INFO_BRIDGE_H_

#include "components/offline_items_collection/core/jni_headers/OfflineItemShareInfoBridge_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace offline_items_collection {

struct OfflineItemShareInfo;

namespace android {

// A helper class for creating Java OfflineItemShareInfo instances from the C++
// OfflineItemShareInfo counterpart.
class OfflineItemShareInfoBridge {
 public:
  // Creates a Java OfflineItemVisuals from |visuals|.
  static jni_zero::ScopedJavaLocalRef<JOfflineItemShareInfo>
  CreateOfflineItemShareInfo(JNIEnv* env,
                             std::unique_ptr<OfflineItemShareInfo> share_info);

 private:
  OfflineItemShareInfoBridge();
};

}  // namespace android
}  // namespace offline_items_collection

#endif  // COMPONENTS_OFFLINE_ITEMS_COLLECTION_CORE_ANDROID_OFFLINE_ITEM_SHARE_INFO_BRIDGE_H_
