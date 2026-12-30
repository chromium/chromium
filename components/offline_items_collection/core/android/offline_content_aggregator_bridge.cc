// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/offline_items_collection/core/android/offline_content_aggregator_bridge.h"

#include <memory>
#include <string>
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

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;
using jni_zero::ScopedJavaLocalRef;

namespace offline_items_collection {

using GetVisualsOptions = OfflineContentProvider::GetVisualsOptions;

namespace android {

namespace {
const char kOfflineContentAggregatorBridgeUserDataKey[] = "aggregator_bridge";

// Helper callback that glues the Java-specific callback logic to the native
// VisualsCallback that is required by the OfflineContentProvider native class.
void GetVisualsForItemHelperCallback(
    ScopedJavaGlobalRef<JVisualsCallback> j_callback,
    const ContentId& id,
    std::unique_ptr<OfflineItemVisuals> visuals) {
  JNIEnv* env = AttachCurrentThread();
  OfflineContentAggregatorBridgeJni::onVisualsAvailable(
      env, j_callback, id.name_space, id.id,
      OfflineItemVisualsBridge::CreateOfflineItemVisuals(env,
                                                         std::move(visuals)));
}

void ForwardShareInfoToJavaCallback(
    ScopedJavaGlobalRef<JShareCallback> j_callback,
    const ContentId& id,
    std::unique_ptr<OfflineItemShareInfo> shareInfo) {
  JNIEnv* env = AttachCurrentThread();
  OfflineContentAggregatorBridgeJni::onShareInfoAvailable(
      env, j_callback, id.name_space, id.id,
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

void OfflineContentAggregatorBridge::OpenItem(int32_t launch_location,
                                              bool j_open_in_incognito,
                                              const std::string& name_space,
                                              const std::string& id) {
  OpenParams open_params(static_cast<LaunchLocation>(launch_location));
  open_params.open_in_incognito = j_open_in_incognito;
  provider_->OpenItem(open_params, ContentId(name_space, id));
}

void OfflineContentAggregatorBridge::RemoveItem(const std::string& name_space,
                                                const std::string& id) {
  provider_->RemoveItem(ContentId(name_space, id));
}

void OfflineContentAggregatorBridge::CancelDownload(
    const std::string& name_space,
    const std::string& id) {
  provider_->CancelDownload(ContentId(name_space, id));
}

void OfflineContentAggregatorBridge::PauseDownload(
    const std::string& name_space,
    const std::string& id) {
  provider_->PauseDownload(ContentId(name_space, id));
}

void OfflineContentAggregatorBridge::ResumeDownload(
    const std::string& name_space,
    const std::string& id) {
  provider_->ResumeDownload(ContentId(name_space, id));
}

void OfflineContentAggregatorBridge::ValidateDangerousDownload(
    const std::string& name_space,
    const std::string& id) {
  provider_->ValidateDangerousDownload(ContentId(name_space, id));
}

void OfflineContentAggregatorBridge::GetItemById(
    const std::string& name_space,
    const std::string& id,
    JavaRef<JCallback<JOfflineItem>> jcallback) {
  OfflineContentProvider::SingleItemCallback callback =
      base::BindOnce(&RunGetItemByIdCallback,
                     ScopedJavaGlobalRef<JCallback<JOfflineItem>>(jcallback));
  provider_->GetItemById(ContentId(name_space, id), std::move(callback));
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
    const std::string& name_space,
    const std::string& id,
    JavaRef<JVisualsCallback> j_callback) {
  provider_->GetVisualsForItem(
      ContentId(name_space, id), GetVisualsOptions::IconOnly(),
      base::BindOnce(&GetVisualsForItemHelperCallback,
                     ScopedJavaGlobalRef<JVisualsCallback>(env, j_callback)));
}

void OfflineContentAggregatorBridge::GetShareInfoForItem(
    JNIEnv* env,
    const std::string& name_space,
    const std::string& id,
    JavaRef<JShareCallback> j_callback) {
  provider_->GetShareInfoForItem(
      ContentId(name_space, id),
      base::BindOnce(&ForwardShareInfoToJavaCallback,
                     ScopedJavaGlobalRef<JShareCallback>(env, j_callback)));
}

void OfflineContentAggregatorBridge::RenameItem(
    JNIEnv* env,
    const std::string& name_space,
    const std::string& id,
    const std::string& name,
    JavaRef<JCallback<JInteger>> j_callback) {
  base::OnceCallback<void(RenameResult)> callback =
      base::BindOnce(&RenameItemCallback,
                     ScopedJavaGlobalRef<JCallback<JInteger>>(env, j_callback));

  provider_->RenameItem(ContentId(name_space, id), name, std::move(callback));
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
  java_ref_->onItemRemoved(env, id.name_space, id.id);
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
