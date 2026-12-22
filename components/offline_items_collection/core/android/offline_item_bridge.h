// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OFFLINE_ITEMS_COLLECTION_CORE_ANDROID_OFFLINE_ITEM_BRIDGE_H_
#define COMPONENTS_OFFLINE_ITEMS_COLLECTION_CORE_ANDROID_OFFLINE_ITEM_BRIDGE_H_

#include <optional>
#include <vector>

#include "base/containers/span.h"
#include "components/offline_items_collection/core/jni_headers/OfflineItemBridge_shared_jni.h"
#include "components/offline_items_collection/core/offline_item.h"
#include "components/offline_items_collection/core/update_delta.h"
#include "third_party/jni_zero/jni_zero.h"

namespace offline_items_collection {
namespace android {

// A helper class for creating Java OfflineItem instances from the C++
// OfflineItem counterpart.
class OfflineItemBridge {
 public:
  // Creates a Java OfflineItem from |item|.
  static jni_zero::ScopedJavaLocalRef<JOfflineItem> CreateOfflineItem(
      JNIEnv* env,
      const OfflineItem& item);

  // Creates an Java ArrayList<OfflineItem> from |items|.
  static jni_zero::ScopedJavaLocalRef<JArrayList<JOfflineItem>>
  CreateOfflineItemList(JNIEnv* env, const std::vector<OfflineItem>& items);
  static jni_zero::ScopedJavaLocalRef<JArrayList<JOfflineItem>>
  CreateOfflineItemList(JNIEnv* env,
                        base::span<const OfflineItem* const> items);

  // Returns pointers to at most |max_items| of |items|, in their original
  // order when nothing is dropped. Otherwise keeps active downloads first,
  // then items Download Home shows, then the rest, newest first in each group.
  static std::vector<const OfflineItem*> SelectItemsForJava(
      base::span<const OfflineItem> items,
      size_t max_items);

  // Creates a Java UpdateDelta from |update_delta|.
  static jni_zero::ScopedJavaLocalRef<JUpdateDelta> CreateUpdateDelta(
      JNIEnv* env,
      const std::optional<UpdateDelta>& update_delta);

 private:
  OfflineItemBridge();
};

}  // namespace android
}  // namespace offline_items_collection

#endif  // COMPONENTS_OFFLINE_ITEMS_COLLECTION_CORE_ANDROID_OFFLINE_ITEM_BRIDGE_H_
