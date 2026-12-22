// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/offline_items_collection/core/android/offline_content_aggregator_bridge.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "components/offline_items_collection/core/android/offline_item_bridge.h"
#include "components/offline_items_collection/core/android/offline_item_share_info_bridge.h"
#include "components/offline_items_collection/core/android/offline_item_visuals_bridge.h"
#include "components/offline_items_collection/core/offline_item.h"
#include "components/offline_items_collection/core/throttled_offline_content_provider.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/offline_items_collection/core/jni_headers/OfflineContentAggregatorBridge_jni.h"

using base::android::ConvertJavaStringToUTF8;
using base::android::ConvertUTF8ToJavaString;
using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;
using jni_zero::ScopedJavaLocalRef;

namespace offline_items_collection {

using GetVisualsOptions = OfflineContentProvider::GetVisualsOptions;

namespace android {

namespace {
const char kOfflineContentAggregatorBridgeUserDataKey[] = "aggregator_bridge";

static ContentId JNI_OfflineContentAggregatorBridge_CreateContentId(
    JNIEnv* env,
    JavaRef<jstring> j_namespace,
    JavaRef<jstring> j_id) {
  return ContentId(ConvertJavaStringToUTF8(env, j_namespace),
                   ConvertJavaStringToUTF8(env, j_id));
}

// Helper callback that glues the Java-specific callback logic to the native
// VisualsCallback that is required by the OfflineContentProvider native class.
void GetVisualsForItemHelperCallback(
    ScopedJavaGlobalRef<JVisualsCallback> j_callback,
    const ContentId& id,
    std::unique_ptr<OfflineItemVisuals> visuals) {
  JNIEnv* env = AttachCurrentThread();
  OfflineContentAggregatorBridgeJni::onVisualsAvailable(
      env, j_callback, ConvertUTF8ToJavaString(env, id.name_space),
      ConvertUTF8ToJavaString(env, id.id),
      OfflineItemVisualsBridge::CreateOfflineItemVisuals(env,
                                                         std::move(visuals)));
}

void ForwardShareInfoToJavaCallback(
    ScopedJavaGlobalRef<JShareCallback> j_callback,
    const ContentId& id,
    std::unique_ptr<OfflineItemShareInfo> shareInfo) {
  JNIEnv* env = AttachCurrentThread();
  OfflineContentAggregatorBridgeJni::onShareInfoAvailable(
      env, j_callback, ConvertUTF8ToJavaString(env, id.name_space),
      ConvertUTF8ToJavaString(env, id.id),
      OfflineItemShareInfoBridge::CreateOfflineItemShareInfo(
          env, std::move(shareInfo)));
}

void RenameItemCallback(ScopedJavaGlobalRef<JCallback<JInteger>> j_callback,
                        RenameResult result) {
  base::android::RunIntCallbackAndroid(j_callback,
                                       static_cast<int32_t>(result));
}

// The most items GetAllItems() hands to Java. Marshaling a very large download
// history can exhaust the Java heap, so Download Home (list, search, filter
// chips, storage summary) and the availability check see only these.
constexpr size_t kMaxItemsForJava = 1000;

void RunGetAllItemsCallback(JavaRef<JCallback<JList<JOfflineItem>>> j_callback,
                            const std::vector<OfflineItem>& items) {
  JNIEnv* env = AttachCurrentThread();
  base::android::RunObjectCallbackAndroid(
      j_callback,
      OfflineItemBridge::CreateOfflineItemList(
          env, OfflineItemBridge::SelectItemsForJava(items, kMaxItemsForJava)));
}

void RunGetItemByIdCallback(JavaRef<JCallback<JOfflineItem>> j_callback,
                            const std::optional<OfflineItem>& item) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JOfflineItem> j_item;
  if (item.has_value()) {
    j_item = OfflineItemBridge::CreateOfflineItem(env, item.value());
  }
  base::android::RunObjectCallbackAndroid(j_callback, j_item);
}

}  // namespace

// static
ScopedJavaLocalRef<JOfflineContentAggregatorBridge>
OfflineContentAggregatorBridge::GetBridgeForOfflineContentAggregator(
    OfflineContentAggregator* aggregator) {
  if (!aggregator->GetUserData(kOfflineContentAggregatorBridgeUserDataKey)) {
    aggregator->SetUserData(
        kOfflineContentAggregatorBridgeUserDataKey,
        base::WrapUnique(new OfflineContentAggregatorBridge(aggregator)));
  }
  OfflineContentAggregatorBridge* bridge =
      static_cast<OfflineContentAggregatorBridge*>(
          aggregator->GetUserData(kOfflineContentAggregatorBridgeUserDataKey));

  return ScopedJavaLocalRef<JOfflineContentAggregatorBridge>(bridge->java_ref_);
}

OfflineContentAggregatorBridge::OfflineContentAggregatorBridge(
    OfflineContentAggregator* aggregator)
    : provider_(std::make_unique<ThrottledOfflineContentProvider>(aggregator)) {
  JNIEnv* env = AttachCurrentThread();
  java_ref_.Reset(OfflineContentAggregatorBridgeJni::create(
      env, reinterpret_cast<intptr_t>(this)));

  provider_->AddObserver(this);
}

OfflineContentAggregatorBridge::~OfflineContentAggregatorBridge() {
  // TODO(dtrainor): Do not need to unregister because in the destructor of the
  // base class of OfflineContentAggregator.  Is |observers_| already dead?
  provider_->RemoveObserver(this);

  java_ref_->onNativeDestroyed(AttachCurrentThread());
}

void OfflineContentAggregatorBridge::OpenItem(JNIEnv* env,
                                              int32_t launch_location,
                                              bool j_open_in_incognito,
                                              JavaRef<jstring> j_namespace,
                                              JavaRef<jstring> j_id) {
  OpenParams open_params(static_cast<LaunchLocation>(launch_location));
  open_params.open_in_incognito = j_open_in_incognito;
  provider_->OpenItem(open_params,
                      JNI_OfflineContentAggregatorBridge_CreateContentId(
                          env, j_namespace, j_id));
}

void OfflineContentAggregatorBridge::RemoveItem(JNIEnv* env,
                                                JavaRef<jstring> j_namespace,
                                                JavaRef<jstring> j_id) {
  provider_->RemoveItem(JNI_OfflineContentAggregatorBridge_CreateContentId(
      env, j_namespace, j_id));
}

void OfflineContentAggregatorBridge::CancelDownload(
    JNIEnv* env,
    JavaRef<jstring> j_namespace,
    JavaRef<jstring> j_id) {
  provider_->CancelDownload(JNI_OfflineContentAggregatorBridge_CreateContentId(
      env, j_namespace, j_id));
}

void OfflineContentAggregatorBridge::PauseDownload(JNIEnv* env,
                                                   JavaRef<jstring> j_namespace,
                                                   JavaRef<jstring> j_guid) {
  provider_->PauseDownload(JNI_OfflineContentAggregatorBridge_CreateContentId(
      env, j_namespace, j_guid));
}

void OfflineContentAggregatorBridge::ResumeDownload(
    JNIEnv* env,
    JavaRef<jstring> j_namespace,
    JavaRef<jstring> j_id) {
  provider_->ResumeDownload(JNI_OfflineContentAggregatorBridge_CreateContentId(
      env, j_namespace, j_id));
}

void OfflineContentAggregatorBridge::ValidateDangerousDownload(
    JNIEnv* env,
    JavaRef<jstring> j_namespace,
    JavaRef<jstring> j_id) {
  provider_->ValidateDangerousDownload(
      JNI_OfflineContentAggregatorBridge_CreateContentId(env, j_namespace,
                                                         j_id));
}

void OfflineContentAggregatorBridge::GetItemById(
    JNIEnv* env,
    JavaRef<jstring> j_namespace,
    JavaRef<jstring> j_id,
    JavaRef<JCallback<JOfflineItem>> jcallback) {
  OfflineContentProvider::SingleItemCallback callback =
      base::BindOnce(&RunGetItemByIdCallback,
                     ScopedJavaGlobalRef<JCallback<JOfflineItem>>(jcallback));
  provider_->GetItemById(JNI_OfflineContentAggregatorBridge_CreateContentId(
                             env, j_namespace, j_id),
                         std::move(callback));
}

void OfflineContentAggregatorBridge::GetAllItems(
    JavaRef<JCallback<JList<JOfflineItem>>> jcallback) {
  OfflineContentProvider::MultipleItemCallback callback = base::BindOnce(
      &RunGetAllItemsCallback,
      ScopedJavaGlobalRef<JCallback<JList<JOfflineItem>>>(jcallback));

  provider_->GetAllItems(std::move(callback));
}

void OfflineContentAggregatorBridge::GetVisualsForItem(
    JNIEnv* env,
    JavaRef<jstring> j_namespace,
    JavaRef<jstring> j_id,
    JavaRef<JVisualsCallback> j_callback) {
  provider_->GetVisualsForItem(
      JNI_OfflineContentAggregatorBridge_CreateContentId(env, j_namespace,
                                                         j_id),
      GetVisualsOptions::IconOnly(),
      base::BindOnce(&GetVisualsForItemHelperCallback,
                     ScopedJavaGlobalRef<JVisualsCallback>(env, j_callback)));
}

void OfflineContentAggregatorBridge::GetShareInfoForItem(
    JNIEnv* env,
    JavaRef<jstring> j_namespace,
    JavaRef<jstring> j_id,
    JavaRef<JShareCallback> j_callback) {
  provider_->GetShareInfoForItem(
      JNI_OfflineContentAggregatorBridge_CreateContentId(env, j_namespace,
                                                         j_id),
      base::BindOnce(&ForwardShareInfoToJavaCallback,
                     ScopedJavaGlobalRef<JShareCallback>(env, j_callback)));
}

void OfflineContentAggregatorBridge::RenameItem(
    JNIEnv* env,
    JavaRef<jstring> j_namespace,
    JavaRef<jstring> j_id,
    JavaRef<jstring> j_name,
    JavaRef<JCallback<JInteger>> j_callback) {
  base::OnceCallback<void(RenameResult)> callback =
      base::BindOnce(&RenameItemCallback,
                     ScopedJavaGlobalRef<JCallback<JInteger>>(env, j_callback));

  provider_->RenameItem(JNI_OfflineContentAggregatorBridge_CreateContentId(
                            env, j_namespace, j_id),
                        ConvertJavaStringToUTF8(env, j_name),
                        std::move(callback));
}

void OfflineContentAggregatorBridge::OnItemsAdded(
    const OfflineContentProvider::OfflineItemList& items) {
  if (java_ref_.is_null())
    return;

  JNIEnv* env = AttachCurrentThread();
  java_ref_->onItemsAdded(env,
                          OfflineItemBridge::CreateOfflineItemList(env, items));
}

void OfflineContentAggregatorBridge::OnItemRemoved(const ContentId& id) {
  if (java_ref_.is_null())
    return;

  JNIEnv* env = AttachCurrentThread();
  java_ref_->onItemRemoved(env, ConvertUTF8ToJavaString(env, id.name_space),
                           ConvertUTF8ToJavaString(env, id.id));
}

void OfflineContentAggregatorBridge::OnItemUpdated(
    const OfflineItem& item,
    const std::optional<UpdateDelta>& update_delta) {
  if (java_ref_.is_null())
    return;

  JNIEnv* env = AttachCurrentThread();
  java_ref_->onItemUpdated(
      env, OfflineItemBridge::CreateOfflineItem(env, item),
      OfflineItemBridge::CreateUpdateDelta(env, update_delta));
}

void OfflineContentAggregatorBridge::OnContentProviderGoingDown() {
  // TODO(crbug.com/40168774): This event is only needed for desktop Chrome,
  // so we didn't add an onContentProviderGoingDown() method yet. If Java
  // observers need to listen for this event in the future, we should add some
  // plumbing here.
}

}  // namespace android
}  // namespace offline_items_collection

DEFINE_JNI(OfflineContentAggregatorBridge)
