// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OFFLINE_ITEMS_COLLECTION_CORE_ANDROID_OFFLINE_CONTENT_AGGREGATOR_BRIDGE_H_
#define COMPONENTS_OFFLINE_ITEMS_COLLECTION_CORE_ANDROID_OFFLINE_CONTENT_AGGREGATOR_BRIDGE_H_

#include "base/supports_user_data.h"
#include "components/offline_items_collection/core/jni_headers/OfflineContentAggregatorBridge_shared_jni.h"
#include "components/offline_items_collection/core/offline_content_aggregator.h"
#include "components/offline_items_collection/core/offline_content_provider.h"
#include "third_party/jni_zero/jni_zero.h"

namespace offline_items_collection {

struct ContentId;
struct OfflineItem;
class ThrottledOfflineContentProvider;

namespace android {

// A helper class responsible for bridging an OfflineContentAggregator from C++
// to Java.  This class attaches as a piece of SupportsUserData::Data to the
// OfflineContentAggregator and can only be created through the
// GetForOfflineContentAggregator() method.
// This class creates and contains a strong reference to it's Java counterpart,
// so the Java bridge will live as long as this class lives.  For more
// information on the Java counterpart see OfflineContentAggregatorBridge.java.
class OfflineContentAggregatorBridge : public OfflineContentProvider::Observer,
                                       public base::SupportsUserData::Data {
 public:
  // Returns a Java OfflineContentAggregatorBridge for |aggregator|.  There will
  // be only one bridge per OfflineContentAggregator.
  static jni_zero::ScopedJavaLocalRef<JOfflineContentAggregatorBridge>
  GetBridgeForOfflineContentAggregator(OfflineContentAggregator* aggregator);

  OfflineContentAggregatorBridge(const OfflineContentAggregatorBridge&) =
      delete;
  OfflineContentAggregatorBridge& operator=(
      const OfflineContentAggregatorBridge&) = delete;

  ~OfflineContentAggregatorBridge() override;

  // Methods called from Java via JNI.
  void OpenItem(JNIEnv* env,
                int32_t launch_location,
                bool j_open_in_incognito,
                jni_zero::JavaRef<jstring> j_namespace,
                jni_zero::JavaRef<jstring> j_id);
  void RemoveItem(JNIEnv* env,
                  jni_zero::JavaRef<jstring> j_namespace,
                  jni_zero::JavaRef<jstring> j_id);
  void CancelDownload(JNIEnv* env,
                      jni_zero::JavaRef<jstring> j_namespace,
                      jni_zero::JavaRef<jstring> j_id);
  void PauseDownload(JNIEnv* env,
                     jni_zero::JavaRef<jstring> j_namespace,
                     jni_zero::JavaRef<jstring> j_id);
  void ResumeDownload(JNIEnv* env,
                      jni_zero::JavaRef<jstring> j_namespace,
                      jni_zero::JavaRef<jstring> j_id);
  void ValidateDangerousDownload(JNIEnv* env,
                                 jni_zero::JavaRef<jstring> j_namespace,
                                 jni_zero::JavaRef<jstring> j_id);
  void GetItemById(JNIEnv* env,
                   jni_zero::JavaRef<jstring> j_namespace,
                   jni_zero::JavaRef<jstring> j_id,
                   jni_zero::JavaRef<JCallback<JOfflineItem>> jcallback);
  void GetAllItems(
      jni_zero::JavaRef<JCallback<JArrayList<JOfflineItem>>> jcallback);
  void GetVisualsForItem(JNIEnv* env,
                         jni_zero::JavaRef<jstring> j_namespace,
                         jni_zero::JavaRef<jstring> j_id,
                         jni_zero::JavaRef<JVisualsCallback> j_callback);
  void GetShareInfoForItem(JNIEnv* env,
                           jni_zero::JavaRef<jstring> j_namespace,
                           jni_zero::JavaRef<jstring> j_id,
                           jni_zero::JavaRef<JShareCallback> j_callback);
  void RenameItem(JNIEnv* env,
                  jni_zero::JavaRef<jstring> j_namespace,
                  jni_zero::JavaRef<jstring> j_id,
                  jni_zero::JavaRef<jstring> j_name,
                  jni_zero::JavaRef<JCallback<JInteger>> j_callback);

 private:
  OfflineContentAggregatorBridge(OfflineContentAggregator* aggregator);

  // OfflineContentProvider::Observer implementation.
  void OnItemsAdded(
      const OfflineContentProvider::OfflineItemList& items) override;
  void OnItemRemoved(const ContentId& id) override;
  void OnItemUpdated(const OfflineItem& item,
                     const std::optional<UpdateDelta>& update_delta) override;
  void OnContentProviderGoingDown() override;

  // A reference to the Java counterpart of this class.  See
  // OfflineContentAggregatorBridge.java.
  jni_zero::ScopedJavaGlobalRef<JOfflineContentAggregatorBridge> java_ref_;

  std::unique_ptr<ThrottledOfflineContentProvider> provider_;
};

}  // namespace android
}  // namespace offline_items_collection

#endif  // COMPONENTS_OFFLINE_ITEMS_COLLECTION_CORE_ANDROID_OFFLINE_CONTENT_AGGREGATOR_BRIDGE_H_
