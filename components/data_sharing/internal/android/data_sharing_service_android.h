// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_DATA_SHARING_INTERNAL_ANDROID_DATA_SHARING_SERVICE_ANDROID_H_
#define COMPONENTS_DATA_SHARING_INTERNAL_ANDROID_DATA_SHARING_SERVICE_ANDROID_H_

#include "base/memory/raw_ptr.h"
#include "base/supports_user_data.h"
#include "components/data_sharing/internal/jni_headers/DataSharingServiceImpl_shared_jni.h"
#include "components/data_sharing/public/data_sharing_service.h"
#include "third_party/jni_zero/jni_zero.h"

using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;
using jni_zero::ScopedJavaLocalRef;

namespace data_sharing {

class DataSharingNetworkLoaderAndroid;

// Helper class responsible for bridging the DataSharingService between
// C++ and Java.
class DataSharingServiceAndroid : public base::SupportsUserData::Data {
 public:
  explicit DataSharingServiceAndroid(DataSharingService* service);
  ~DataSharingServiceAndroid() override;

  // DataSharingService Java API methods, implemented by native service:
  void ReadGroup(
      const std::string& group_id,
      JavaRef<JCallback<JDataSharingService_GroupDataOrFailureOutcome>>
          j_callback);
  void CreateGroup(
      const std::string& group_name,
      JavaRef<JCallback<JDataSharingService_GroupDataOrFailureOutcome>>
          j_callback);
  void InviteMember(const std::string& group_id,
                    const std::string& invitee_email,
                    JavaRef<JCallback<JInteger>> j_callback);
  void AddMember(const std::string& group_id,
                 const std::string& access_token,
                 JavaRef<JCallback<JInteger>> j_callback);
  void RemoveMember(const std::string& group_id,
                    const std::string& member_email,
                    JavaRef<JCallback<JInteger>> j_callback);
  bool IsEmptyService();
  ScopedJavaLocalRef<JDataSharingNetworkLoader> GetNetworkLoader();
  ScopedJavaLocalRef<JGURL> GetDataSharingUrl(JNIEnv* env,
                                              const std::string& group_id,
                                              const std::string& access_token);
  ScopedJavaLocalRef<JDataSharingService_ParseUrlResult> ParseDataSharingUrl(
      JNIEnv* env,
      JavaRef<JGURL> j_url);
  void EnsureGroupVisibility(
      const std::string& group_id,
      JavaRef<JCallback<JDataSharingService_GroupDataOrFailureOutcome>>
          j_callback);
  void GetSharedEntitiesPreview(
      const std::string& group_id,
      const std::string& access_token,
      JavaRef<JCallback<JDataSharingService_SharedDataPreviewOrFailureOutcome>>
          j_callback);
  ScopedJavaLocalRef<JDataSharingUIDelegate> GetUiDelegate();
  void Log(/*logger_common::mojom::LogSource*/ int32_t source,
           const std::string& message);

  void SetSharedEntitiesPreviewForTesting(const std::string& group_id);

  // Returns the DataSharingServiceImpl java object.
  ScopedJavaLocalRef<JDataSharingServiceImpl> GetJavaObject();

  // Returns the observer that routes the notifications to Java observers.
  ScopedJavaLocalRef<JObserverBridge> GetJavaObserverBridge();

 private:
  class GroupDataObserverBridge;

  // A reference to the Java counterpart of this class.  See
  // DataSharingServiceImpl.java.
  ScopedJavaGlobalRef<JDataSharingServiceImpl> java_obj_;

  // Not owned.
  raw_ptr<DataSharingService> data_sharing_service_;

  std::unique_ptr<DataSharingNetworkLoaderAndroid> network_loader_;

  std::unique_ptr<GroupDataObserverBridge> observer_bridge_;
};

}  // namespace data_sharing

#endif  // COMPONENTS_DATA_SHARING_INTERNAL_ANDROID_DATA_SHARING_SERVICE_ANDROID_H_
