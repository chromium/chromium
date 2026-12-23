// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_TAB_STATE_STORAGE_SERVICE_ANDROID_H_
#define CHROME_BROWSER_ANDROID_TAB_STATE_STORAGE_SERVICE_ANDROID_H_

#include <stdint.h>

#include "base/functional/callback.h"
#include "base/scoped_observation.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/tab/jni_headers/TabStateStorageService_shared_jni.h"
#include "chrome/browser/tab/tab_state_storage_backend.h"
#include "chrome/browser/tab/tab_state_storage_service.h"
#include "chrome/browser/tab/tab_storage_packager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "third_party/jni_zero/jni_zero.h"

namespace tabs {

const char kTabStateStorageServiceAndroidKey[] =
    "tab_state_storage_service_android";

class TabStateStorageServiceAndroid : public base::SupportsUserData::Data,
                                      public TabStateStorageService::Observer {
 public:
  // ScopedBatchAndroid is a wrapper for TabStateStorageService::ScopedBatch
  // that allows it to be used across the JNI boundary. The destructor of
  // ScopedBatchAndroid will commit the batched operations.
  struct ScopedBatchAndroid {
    explicit ScopedBatchAndroid(TabStateStorageService::ScopedBatch batch);
    ~ScopedBatchAndroid();

    TabStateStorageService::ScopedBatch batch;
  };

  explicit TabStateStorageServiceAndroid(
      TabStateStorageService* tab_state_storage_service);
  ~TabStateStorageServiceAndroid() override;

  void BoostPriority();

  void Save(TabAndroid* tab);

  void SaveWithMetadata(const std::string& window_tag,
                        bool is_off_the_record,
                        TabAndroid* tab);

  void LoadAllData(
      const std::string& window_tag,
      bool is_off_the_record,
      jni_zero::JavaRef<JCallback<JStorageLoadedData>> j_loaded_data_callback);

  void CountTabsForWindow(const std::string& window_tag,
                          bool is_off_the_record,
                          base::OnceCallback<void(int)> count_callback);

  void ClearState();

  void ClearWindow(const std::string& window_tag);

  void ClearAllWindowsExcept(const std::vector<std::string>& window_tags);

  void ClearWindowWithOtrStatus(const std::string& window_tag,
                                bool is_off_the_record);
  void ClearUnusedNodesForWindow(const std::string& window_tag,
                                 bool is_off_the_record,
                                 const TabStripCollection* collection);

  void PrintAll();

  jni_zero::JniUniquePtr<ScopedBatchAndroid> CreateBatch();

  void SetKey(const std::string& window_tag, std::vector<uint8_t> key);

  void RemoveKey(const std::string& window_tag);

  jni_zero::ScopedJavaLocalRef<JArray<int8_t>> GenerateKey(
      JNIEnv* env,
      const std::string& window_tag);

  // Returns the Java `TabStateStorageService` for `tab_state_storage_service`,
  // creating it if needed.
  static jni_zero::ScopedJavaLocalRef<JTabStateStorageService> GetJavaObject(
      TabStateStorageService* tab_state_storage_service);

  // TabStateStorageService::Observer:
  void OnDatabaseRazed() override;
  void OnDatabaseRecovered() override;

 private:
  // A reference to the Java version of this class.
  jni_zero::ScopedJavaGlobalRef<JTabStateStorageService> java_obj_;

  // Not owned by this class.
  raw_ptr<TabStateStorageService> tab_state_storage_service_;

  base::ScopedObservation<TabStateStorageService,
                          TabStateStorageService::Observer>
      observation_{this};
};

}  // namespace tabs

#endif  // CHROME_BROWSER_ANDROID_TAB_STATE_STORAGE_SERVICE_ANDROID_H_
