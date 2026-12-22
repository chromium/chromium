// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/offline_items_collection/core/android/offline_item_bridge.h"

#include <algorithm>

#include "base/android/jni_string.h"
#include "base/containers/to_vector.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/offline_items_collection/core/jni_headers/OfflineItemBridge_jni.h"

using base::android::ConvertUTF8ToJavaString;
using jni_zero::ScopedJavaLocalRef;

namespace offline_items_collection {
namespace android {

namespace {

// Max data url size to be displayed.
const size_t kMaxDataURLSize = 64u;

// If this is a data URL, truncate it if it is too long.
void TruncatedDataUrlIfNeeded(GURL* url) {
  if (url->SchemeIs(url::kDataScheme)) {
    const std::string& data_url = url->spec();
    if (data_url.size() > kMaxDataURLSize) {
      GURL truncated_url(data_url.substr(0, kMaxDataURLSize));
      url->Swap(&truncated_url);
    }
  }
}

// Helper method to unify the OfflineItem conversion argument list to a single
// place.  This is meant to reduce code churn from OfflineItem member
// modification.  The behavior is as follows:
// - The method always returns the new Java OfflineItem instance.
// - If |jlist| is specified (an ArrayList<OfflineItem>), the item is added to
//   that list.  |jlist| can also be null, in which case the item isn't added to
//   anything.
static ScopedJavaLocalRef<JOfflineItem>
JNI_OfflineItemBridge_createOfflineItemAndMaybeAddToList(
    JNIEnv* env,
    jni_zero::JavaRef<JArrayList<JOfflineItem>> jlist,
    const OfflineItem& item) {
  GURL url = item.url;
  TruncatedDataUrlIfNeeded(&url);
  GURL original_url = item.original_url;
  TruncatedDataUrlIfNeeded(&original_url);
  return OfflineItemBridgeJni::createOfflineItemAndMaybeAddToList(
      env, jlist, ConvertUTF8ToJavaString(env, item.id.name_space),
      ConvertUTF8ToJavaString(env, item.id.id),
      ConvertUTF8ToJavaString(env, item.title),
      ConvertUTF8ToJavaString(env, item.description),
      static_cast<int32_t>(item.filter), item.is_transient, item.is_suggested,
      item.is_accelerated, item.promote_origin, item.total_size_bytes,
      item.externally_removed,
      item.creation_time.InMillisecondsSinceUnixEpoch(),
      item.completion_time.InMillisecondsSinceUnixEpoch(),
      item.last_accessed_time.InMillisecondsSinceUnixEpoch(), item.is_openable,
      ConvertUTF8ToJavaString(env, item.file_path.value()),
      ConvertUTF8ToJavaString(env, item.mime_type),
      url::GURLAndroid::FromNativeGURL(env, url),
      url::GURLAndroid::FromNativeGURL(env, original_url),
      item.is_off_the_record, ConvertUTF8ToJavaString(env, item.otr_profile_id),
      url::GURLAndroid::FromNativeGURL(env, item.referrer_url),
      item.has_user_gesture, static_cast<int32_t>(item.state),
      static_cast<int32_t>(item.fail_state),
      static_cast<int32_t>(item.pending_state), item.is_resumable,
      item.allow_metered, item.received_bytes, item.progress.value,
      item.progress.max.value_or(-1), static_cast<int32_t>(item.progress.unit),
      item.time_remaining_ms, item.danger_type, item.is_dangerous,
      item.can_rename, item.ignore_visuals, item.content_quality_score);
}

}  // namespace

// static
ScopedJavaLocalRef<JOfflineItem> OfflineItemBridge::CreateOfflineItem(
    JNIEnv* env,
    const OfflineItem& item) {
  return JNI_OfflineItemBridge_createOfflineItemAndMaybeAddToList(env, nullptr,
                                                                  item);
}

// static
ScopedJavaLocalRef<JArrayList<JOfflineItem>>
OfflineItemBridge::CreateOfflineItemList(
    JNIEnv* env,
    const std::vector<OfflineItem>& items) {
  ScopedJavaLocalRef<JArrayList<JOfflineItem>> jlist =
      OfflineItemBridgeJni::createArrayList(env);
  for (const auto& item : items) {
    JNI_OfflineItemBridge_createOfflineItemAndMaybeAddToList(env, jlist, item);
  }
  return jlist;
}

// static
ScopedJavaLocalRef<JArrayList<JOfflineItem>>
OfflineItemBridge::CreateOfflineItemList(
    JNIEnv* env,
    base::span<const OfflineItem* const> items) {
  ScopedJavaLocalRef<JArrayList<JOfflineItem>> jlist =
      OfflineItemBridgeJni::createArrayList(env);
  for (const OfflineItem* item : items) {
    JNI_OfflineItemBridge_createOfflineItemAndMaybeAddToList(env, jlist, *item);
  }
  return jlist;
}

// static
std::vector<const OfflineItem*> OfflineItemBridge::SelectItemsForJava(
    base::span<const OfflineItem> items,
    size_t max_items) {
  std::vector<const OfflineItem*> kept =
      base::ToVector(items, [](const OfflineItem& item) { return &item; });
  if (kept.size() <= max_items) {
    return kept;
  }
  // 0: active, 1: shown by Download Home, 2: usually filtered out by
  // InvalidStateOfflineItemFilter.java.
  auto rank = [](const OfflineItem* item) {
    switch (item->state) {
      case OfflineItemState::IN_PROGRESS:
      case OfflineItemState::PENDING:
      case OfflineItemState::PAUSED:
        return 0;
      case OfflineItemState::CANCELLED:
      case OfflineItemState::FAILED:
        return 2;
      default:
        return item->is_transient || item->externally_removed ? 2 : 1;
    }
  };
  std::ranges::partial_sort(
      kept, kept.begin() + max_items,
      [&rank](const OfflineItem* a, const OfflineItem* b) {
        if (rank(a) != rank(b)) {
          return rank(a) < rank(b);
        }
        return a->creation_time > b->creation_time;
      });
  kept.resize(max_items);
  return kept;
}

// static
ScopedJavaLocalRef<JUpdateDelta> OfflineItemBridge::CreateUpdateDelta(
    JNIEnv* env,
    const std::optional<UpdateDelta>& update_delta) {
  if (!update_delta.has_value())
    return nullptr;

  return OfflineItemBridgeJni::createUpdateDelta(
      env, update_delta.value().state_changed,
      update_delta.value().visuals_changed);
}

OfflineItemBridge::OfflineItemBridge() = default;

}  // namespace android
}  // namespace offline_items_collection

DEFINE_JNI(OfflineItemBridge)
