// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/data_sharing/internal/android/data_sharing_conversion_bridge.h"

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "components/data_sharing/public/android/conversion_utils.h"
#include "components/data_sharing/public/group_data.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/data_sharing/internal/jni_headers/DataSharingConversionBridge_jni.h"

using base::android::ConvertUTF8ToJavaString;
using base::android::ToTypedJavaArrayOfObjects;
using jni_zero::ScopedJavaLocalRef;

namespace data_sharing {

ScopedJavaLocalRef<JDataSharingService_GroupDataOrFailureOutcome>
DataSharingConversionBridge::CreateGroupDataOrFailureOutcome(
    JNIEnv* env,
    const DataSharingService::GroupDataOrFailureOutcome& data) {
  ScopedJavaLocalRef<JGroupData> j_group_data;
  DataSharingService::PeopleGroupActionFailure failure =
      DataSharingService::PeopleGroupActionFailure::kUnknown;
  if (data.has_value()) {
    j_group_data = conversion::CreateJavaGroupData(env, data.value());
  } else {
    failure = data.error();
  }
  return DataSharingConversionBridgeJni::createGroupDataOrFailureOutcome(
      env, j_group_data, static_cast<int>(failure));
}

// static
ScopedJavaLocalRef<JDataSharingService_GroupsDataSetOrFailureOutcome>
DataSharingConversionBridge::CreateGroupDataSetOrFailureOutcome(
    JNIEnv* env,
    const DataSharingService::GroupsDataSetOrFailureOutcome& data) {
  DataSharingService::PeopleGroupActionFailure failure =
      DataSharingService::PeopleGroupActionFailure::kUnknown;

  ScopedJavaLocalRef<JArray<JGroupData>> j_group_array;
  if (data.has_value()) {
    j_group_array = conversion::CreateGroupedDataArray(env, data.value());
  } else {
    failure = data.error();
  }
  return DataSharingConversionBridgeJni::createGroupDataSetOrFailureOutcome(
      env, j_group_array, static_cast<int>(failure));
}

// static
ScopedJavaLocalRef<JInteger>
DataSharingConversionBridge::CreatePeopleGroupActionOutcome(JNIEnv* env,
                                                            int value) {
  return DataSharingConversionBridgeJni::createPeopleGroupActionOutcome(env,
                                                                        value);
}

// static
ScopedJavaLocalRef<JDataSharingService_ParseUrlResult>
DataSharingConversionBridge::CreateParseUrlResult(JNIEnv* env,
                                                  const ParseUrlResult& data) {
  ScopedJavaLocalRef<JGroupToken> j_group_data;
  ParseUrlStatus status = ParseUrlStatus::kUnknown;
  if (data.has_value()) {
    j_group_data = conversion::CreateJavaGroupToken(env, data.value());
    status = ParseUrlStatus::kSuccess;
  } else {
    status = data.error();
  }
  return DataSharingConversionBridgeJni::createParseUrlResult(
      env, j_group_data, static_cast<int>(status));
}

// static
ScopedJavaLocalRef<JDataSharingService_SharedDataPreviewOrFailureOutcome>
DataSharingConversionBridge::CreateSharedDataPreviewOrFailureOutcome(
    JNIEnv* env,
    const DataSharingService::SharedDataPreviewOrFailureOutcome& data) {
  DataSharingService::DataPreviewActionFailure failure =
      DataSharingService::DataPreviewActionFailure::kUnknown;

  ScopedJavaLocalRef<JSharedTabGroupPreview> j_preview;
  if (data.has_value() && data.value().shared_tab_group_preview) {
    j_preview = conversion::CreateJavaSharedTabGroupPreview(
        env, data.value().shared_tab_group_preview.value());

  } else {
    failure = data.error();
  }

  return DataSharingConversionBridgeJni::
      createSharedDataPreviewOrFailureOutcome(env, j_preview,
                                              static_cast<int>(failure));
}
}  // namespace data_sharing

DEFINE_JNI(DataSharingConversionBridge)
