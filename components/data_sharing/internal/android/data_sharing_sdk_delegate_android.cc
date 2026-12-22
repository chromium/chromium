// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/data_sharing/internal/android/data_sharing_sdk_delegate_android.h"

#include <stdint.h>

#include <vector>

#include "base/android/callback_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_runner.h"
#include "components/data_sharing/internal/android/data_sharing_network_loader_android.h"
#include "components/data_sharing/internal/jni_headers/DataSharingSDKDelegateBridge_jni.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"

using base::android::ConvertUTF8ToJavaString;
using base::android::ToJavaByteArray;
using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

namespace data_sharing {

// static
std::unique_ptr<DataSharingSDKDelegate> DataSharingSDKDelegate::CreateDelegate(
    DataSharingSDKDelegateAndroid::CreateJavaDelegateCallback
        sdk_delegate_callback) {
  return std::make_unique<DataSharingSDKDelegateAndroid>(
      std::move(sdk_delegate_callback));
}

DataSharingSDKDelegateAndroid::DataSharingSDKDelegateAndroid(
    CreateJavaDelegateCallback sdk_delegate_callback)
    : sdk_delegate_callback_(std::move(sdk_delegate_callback)) {}

DataSharingSDKDelegateAndroid::~DataSharingSDKDelegateAndroid() {
  if (!java_obj_) {
    return;
  }
  java_obj_->clearNativePtr(AttachCurrentThread());
}

void DataSharingSDKDelegateAndroid::LazyInitializeIfNeeded() {
  if (java_obj_) {
    return;
  }
  auto sdk_delegate = std::move(sdk_delegate_callback_).Run();
  JNIEnv* env = AttachCurrentThread();
  java_obj_.Reset(env, DataSharingSDKDelegateBridgeJni::create(
                           env, reinterpret_cast<int64_t>(this), sdk_delegate));
  CHECK(network_loader_);
  // DataSharingNetworkLoaderImpl implements DataSharingNetworkLoader, and
  // generated mirror types are flat.
  java_obj_->initialize(
      env, network_loader_->GetJavaObject().As<JDataSharingNetworkLoader>());
}

ScopedJavaLocalRef<JDataSharingSDKDelegateBridge>
DataSharingSDKDelegateAndroid::GetJavaObject() {
  LazyInitializeIfNeeded();
  return ScopedJavaLocalRef<JDataSharingSDKDelegateBridge>(java_obj_);
}

void DataSharingSDKDelegateAndroid::Initialize(
    DataSharingNetworkLoader* data_sharing_network_loader) {
  if (network_loader_) {
    return;
  }
  network_loader_ = std::make_unique<DataSharingNetworkLoaderAndroid>(
      data_sharing_network_loader);
}

void DataSharingSDKDelegateAndroid::ForceInitialize(
    DataSharingNetworkLoader* data_sharing_network_loader) {
  Initialize(data_sharing_network_loader);
  LazyInitializeIfNeeded();
}
void DataSharingSDKDelegateAndroid::CreateGroup(
    const data_sharing_pb::CreateGroupParams& params,
    CreateGroupCallback callback) {
  LazyInitializeIfNeeded();
  JNIEnv* env = AttachCurrentThread();
  std::string create_group_params;
  params.SerializeToString(&create_group_params);
  std::unique_ptr<CreateGroupCallback> wrapped_callback =
      std::make_unique<CreateGroupCallback>(
          base::BindPostTask(base::SingleThreadTaskRunner::GetCurrentDefault(),
                             std::move(callback)));
  CHECK(wrapped_callback.get());
  int64_t j_native_ptr = reinterpret_cast<int64_t>(wrapped_callback.get());
  java_obj_->createGroup(env, ToJavaByteArray(env, create_group_params),
                         j_native_ptr);
  // We expect Java to always call us back through
  // JNI_DataSharingSDKDelegateBridge_RunCreateGroupCallback.
  wrapped_callback.release();
}

void DataSharingSDKDelegateAndroid::ReadGroups(
    const data_sharing_pb::ReadGroupsParams& params,
    ReadGroupsCallback callback) {
  LazyInitializeIfNeeded();
  JNIEnv* env = AttachCurrentThread();
  std::string read_groups_params;
  params.SerializeToString(&read_groups_params);
  std::unique_ptr<ReadGroupsCallback> wrapped_callback =
      std::make_unique<ReadGroupsCallback>(
          base::BindPostTask(base::SingleThreadTaskRunner::GetCurrentDefault(),
                             std::move(callback)));
  CHECK(wrapped_callback.get());
  int64_t j_native_ptr = reinterpret_cast<int64_t>(wrapped_callback.get());
  java_obj_->readGroups(env, ToJavaByteArray(env, read_groups_params),
                        j_native_ptr);
  // We expect Java to always call us back through
  // JNI_DataSharingSDKDelegateBridge_RunReadGroupsCallback.
  wrapped_callback.release();
}

void DataSharingSDKDelegateAndroid::ReadGroupWithToken(
    const data_sharing_pb::ReadGroupWithTokenParams& params,
    base::OnceCallback<void(
        const base::expected<data_sharing_pb::ReadGroupsResult, absl::Status>&)>
        callback) {
  LazyInitializeIfNeeded();
  JNIEnv* env = AttachCurrentThread();
  std::string read_group_with_token_params;
  params.SerializeToString(&read_group_with_token_params);
  std::unique_ptr<ReadGroupsCallback> wrapped_callback =
      std::make_unique<ReadGroupsCallback>(
          base::BindPostTask(base::SingleThreadTaskRunner::GetCurrentDefault(),
                             std::move(callback)));
  CHECK(wrapped_callback.get());
  int64_t j_native_ptr = reinterpret_cast<int64_t>(wrapped_callback.get());
  java_obj_->readGroupWithToken(
      env, ToJavaByteArray(env, read_group_with_token_params), j_native_ptr);
  // We expect Java to always call us back through
  // JNI_DataSharingSDKDelegateBridge_RunReadGroupsCallback.
  wrapped_callback.release();
}

void DataSharingSDKDelegateAndroid::AddMember(
    const data_sharing_pb::AddMemberParams& params,
    GetStatusCallback callback) {
  LazyInitializeIfNeeded();
  JNIEnv* env = AttachCurrentThread();
  std::string add_member_params;
  params.SerializeToString(&add_member_params);
  std::unique_ptr<GetStatusCallback> wrapped_callback =
      std::make_unique<GetStatusCallback>(
          base::BindPostTask(base::SingleThreadTaskRunner::GetCurrentDefault(),
                             std::move(callback)));
  CHECK(wrapped_callback.get());
  int64_t j_native_ptr = reinterpret_cast<int64_t>(wrapped_callback.get());
  java_obj_->addMember(env, ToJavaByteArray(env, add_member_params),
                       j_native_ptr);
  // We expect Java to always call us back through
  // JNI_DataSharingSDKDelegateBridge_RunAddMemberCallback.
  wrapped_callback.release();
}

void DataSharingSDKDelegateAndroid::RemoveMember(
    const data_sharing_pb::RemoveMemberParams& params,
    GetStatusCallback callback) {
  LazyInitializeIfNeeded();
  JNIEnv* env = AttachCurrentThread();
  std::string remove_member_params;
  params.SerializeToString(&remove_member_params);
  std::unique_ptr<GetStatusCallback> wrapped_callback =
      std::make_unique<GetStatusCallback>(
          base::BindPostTask(base::SingleThreadTaskRunner::GetCurrentDefault(),
                             std::move(callback)));
  CHECK(wrapped_callback.get());
  int64_t j_native_ptr = reinterpret_cast<int64_t>(wrapped_callback.get());
  java_obj_->removeMember(env, ToJavaByteArray(env, remove_member_params),
                          j_native_ptr);
  // We expect Java to always call us back through
  // JNI_DataSharingSDKDelegateBridge_RunRemoveMemberCallback.
  wrapped_callback.release();
}

void DataSharingSDKDelegateAndroid::LeaveGroup(
    const data_sharing_pb::LeaveGroupParams& params,
    GetStatusCallback callback) {
  LazyInitializeIfNeeded();
  JNIEnv* env = AttachCurrentThread();
  std::string leave_group_params;
  params.SerializeToString(&leave_group_params);
  std::unique_ptr<GetStatusCallback> wrapped_callback =
      std::make_unique<GetStatusCallback>(
          base::BindPostTask(base::SingleThreadTaskRunner::GetCurrentDefault(),
                             std::move(callback)));
  CHECK(wrapped_callback.get());
  int64_t j_native_ptr = reinterpret_cast<int64_t>(wrapped_callback.get());
  java_obj_->leaveGroup(env, ToJavaByteArray(env, leave_group_params),
                        j_native_ptr);
  // We expect Java to always call us back through
  // JNI_DataSharingSDKDelegateBridge_RunDeleteGroupCallback.
  wrapped_callback.release();
}

void DataSharingSDKDelegateAndroid::DeleteGroup(
    const data_sharing_pb::DeleteGroupParams& params,
    GetStatusCallback callback) {
  LazyInitializeIfNeeded();
  JNIEnv* env = AttachCurrentThread();
  std::string delete_group_params;
  params.SerializeToString(&delete_group_params);
  std::unique_ptr<GetStatusCallback> wrapped_callback =
      std::make_unique<GetStatusCallback>(
          base::BindPostTask(base::SingleThreadTaskRunner::GetCurrentDefault(),
                             std::move(callback)));
  CHECK(wrapped_callback.get());
  int64_t j_native_ptr = reinterpret_cast<int64_t>(wrapped_callback.get());
  java_obj_->deleteGroup(env, ToJavaByteArray(env, delete_group_params),
                         j_native_ptr);
  // We expect Java to always call us back through
  // JNI_DataSharingSDKDelegateBridge_RunDeleteGroupCallback.
  wrapped_callback.release();
}

void DataSharingSDKDelegateAndroid::LookupGaiaIdByEmail(
    const data_sharing_pb::LookupGaiaIdByEmailParams& params,
    LookupGaiaIdByEmailCallback callback) {
  LazyInitializeIfNeeded();
  JNIEnv* env = AttachCurrentThread();
  std::string lookup_gaid_id_params;
  params.SerializeToString(&lookup_gaid_id_params);
  std::unique_ptr<LookupGaiaIdByEmailCallback> wrapped_callback =
      std::make_unique<LookupGaiaIdByEmailCallback>(
          base::BindPostTask(base::SingleThreadTaskRunner::GetCurrentDefault(),
                             std::move(callback)));
  CHECK(wrapped_callback.get());
  int64_t j_native_ptr = reinterpret_cast<int64_t>(wrapped_callback.get());
  java_obj_->lookupGaiaIdByEmail(
      env, ToJavaByteArray(env, lookup_gaid_id_params), j_native_ptr);
  // We expect Java to always call us back through
  // JNI_DataSharingSDKDelegateBridge_RunLookupGaiaIdByEmailCallback.
  wrapped_callback.release();
}

void DataSharingSDKDelegateAndroid::AddAccessToken(
    const data_sharing_pb::AddAccessTokenParams& params,
    AddAccessTokenCallback callback) {
  LazyInitializeIfNeeded();
  JNIEnv* env = AttachCurrentThread();
  std::string add_access_token_params;
  params.SerializeToString(&add_access_token_params);
  std::unique_ptr<AddAccessTokenCallback> wrapped_callback =
      std::make_unique<AddAccessTokenCallback>(
          base::BindPostTask(base::SingleThreadTaskRunner::GetCurrentDefault(),
                             std::move(callback)));
  CHECK(wrapped_callback.get());
  int64_t j_native_ptr = reinterpret_cast<int64_t>(wrapped_callback.get());
  java_obj_->addAccessToken(env, ToJavaByteArray(env, add_access_token_params),
                            j_native_ptr);
  // We expect Java to always call us back through
  // JNI_DataSharingSDKDelegateBridge_RunAddAccessTokenCallback.
  wrapped_callback.release();
}

static void JNI_DataSharingSDKDelegateBridge_RunCreateGroupCallback(
    JNIEnv* env,
    int64_t callback,
    jni_zero::JavaRef<JArray<int8_t>> j_serlialized_proto,
    int32_t j_status) {
  std::unique_ptr<DataSharingSDKDelegateAndroid::CreateGroupCallback>
      callback_ptr(
          reinterpret_cast<DataSharingSDKDelegateAndroid::CreateGroupCallback*>(
              callback));
  std::string str;
  base::android::JavaByteArrayToString(env, j_serlialized_proto, &str);
  data_sharing_pb::CreateGroupResult result;
  if (j_status != 0 || str.empty() || !result.ParseFromString(str)) {
    std::move(*callback_ptr).Run(base::unexpected(absl::CancelledError()));
  } else {
    std::move(*callback_ptr).Run(std::move(result));
  }
}

static void JNI_DataSharingSDKDelegateBridge_RunReadGroupsCallback(
    JNIEnv* env,
    int64_t callback,
    jni_zero::JavaRef<JArray<int8_t>> j_serlialized_proto,
    int32_t j_status) {
  std::unique_ptr<DataSharingSDKDelegateAndroid::ReadGroupsCallback>
      callback_ptr(
          reinterpret_cast<DataSharingSDKDelegateAndroid::ReadGroupsCallback*>(
              callback));
  std::string str;
  base::android::JavaByteArrayToString(env, j_serlialized_proto, &str);
  data_sharing_pb::ReadGroupsResult result;
  if (j_status != 0 || str.empty() || !result.ParseFromString(str)) {
    std::move(*callback_ptr).Run(base::unexpected(absl::CancelledError()));
  } else {
    std::move(*callback_ptr).Run(std::move(result));
  }
}

static void JNI_DataSharingSDKDelegateBridge_RunGetStatusCallback(
    int64_t callback,
    int32_t j_status) {
  std::unique_ptr<DataSharingSDKDelegateAndroid::GetStatusCallback>
      callback_ptr(
          reinterpret_cast<DataSharingSDKDelegateAndroid::GetStatusCallback*>(
              callback));
  absl::Status error_status =
      (j_status == 0) ? absl::OkStatus() : absl::CancelledError();
  std::move(*callback_ptr).Run(error_status);
}

static void JNI_DataSharingSDKDelegateBridge_RunLookupGaiaIdByEmailCallback(
    JNIEnv* env,
    int64_t callback,
    jni_zero::JavaRef<JArray<int8_t>> j_serlialized_proto,
    int32_t j_status) {
  std::unique_ptr<DataSharingSDKDelegateAndroid::LookupGaiaIdByEmailCallback>
      callback_ptr(reinterpret_cast<
                   DataSharingSDKDelegateAndroid::LookupGaiaIdByEmailCallback*>(
          callback));
  std::string str;
  base::android::JavaByteArrayToString(env, j_serlialized_proto, &str);
  data_sharing_pb::LookupGaiaIdByEmailResult result;
  if (j_status != 0 || str.empty() || !result.ParseFromString(str)) {
    std::move(*callback_ptr).Run(base::unexpected(absl::CancelledError()));
  } else {
    std::move(*callback_ptr).Run(std::move(result));
  }
}

static void JNI_DataSharingSDKDelegateBridge_RunAddAccessTokenCallback(
    JNIEnv* env,
    int64_t callback,
    jni_zero::JavaRef<JArray<int8_t>> j_serlialized_proto,
    int32_t j_status) {
  std::unique_ptr<DataSharingSDKDelegateAndroid::AddAccessTokenCallback>
      callback_ptr(reinterpret_cast<
                   DataSharingSDKDelegateAndroid::AddAccessTokenCallback*>(
          callback));
  std::string str;
  base::android::JavaByteArrayToString(env, j_serlialized_proto, &str);
  data_sharing_pb::AddAccessTokenResult result;
  if (j_status != 0 || str.empty() || !result.ParseFromString(str)) {
    std::move(*callback_ptr).Run(base::unexpected(absl::CancelledError()));
  } else {
    std::move(*callback_ptr).Run(std::move(result));
  }
}

}  // namespace data_sharing

DEFINE_JNI(DataSharingSDKDelegateBridge)
