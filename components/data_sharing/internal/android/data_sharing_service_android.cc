// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/data_sharing/internal/android/data_sharing_service_android.h"

#include <memory>
#include <string>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/notimplemented.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "components/data_sharing/internal/android/data_sharing_conversion_bridge.h"
#include "components/data_sharing/internal/android/data_sharing_network_loader_android.h"
#include "components/data_sharing/internal/android/fake_preview_server_proxy.h"
#include "components/data_sharing/internal/data_sharing_service_impl.h"
#include "components/data_sharing/internal/preview_server_proxy.h"
#include "components/data_sharing/public/android/conversion_utils.h"
#include "components/data_sharing/public/data_sharing_service.h"
#include "components/data_sharing/public/logger.h"
#include "components/data_sharing/public/logger_common.mojom.h"
#include "components/data_sharing/public/logger_utils.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/data_sharing/internal/jni_headers/DataSharingServiceImpl_jni.h"
#include "components/data_sharing/internal/jni_headers/ObserverBridge_jni.h"

using base::android::RunObjectCallbackAndroid;
using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;
using jni_zero::ScopedJavaLocalRef;

namespace data_sharing {
namespace {

const char kDataSharingServiceBridgeKey[] = "data_sharing_service_bridge";

void RunGroupDataOrFailureOutcomeCallback(
    JavaRef<JCallback<JDataSharingService_GroupDataOrFailureOutcome>>
        j_callback,
    const DataSharingService::GroupDataOrFailureOutcome& result) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JDataSharingService_GroupDataOrFailureOutcome> j_result =
      DataSharingConversionBridge::CreateGroupDataOrFailureOutcome(env, result);
  RunObjectCallbackAndroid(j_callback, j_result);
}

void RunPeopleGroupActionOutcomeCallback(
    JavaRef<JCallback<JInteger>> j_callback,
    DataSharingService::PeopleGroupActionOutcome result) {
  ScopedJavaLocalRef<JInteger> j_result =
      DataSharingConversionBridge::CreatePeopleGroupActionOutcome(
          AttachCurrentThread(), static_cast<int>(result));
  RunObjectCallbackAndroid(j_callback, j_result);
}

void RunSharedDataPreviewOrFailureOutcomeCallback(
    JavaRef<JCallback<JDataSharingService_SharedDataPreviewOrFailureOutcome>>
        j_callback,
    const DataSharingService::SharedDataPreviewOrFailureOutcome& result) {
  ScopedJavaLocalRef<JDataSharingService_SharedDataPreviewOrFailureOutcome>
      j_result =
          DataSharingConversionBridge::CreateSharedDataPreviewOrFailureOutcome(
              AttachCurrentThread(), result);
  RunObjectCallbackAndroid(j_callback, j_result);
}

}  // namespace

// Native counterpart of Java ObserverBridge. Observes the native service and
// sends notifications to the Java bridge.
class DataSharingServiceAndroid::GroupDataObserverBridge
    : public DataSharingService::Observer {
 public:
  GroupDataObserverBridge(
      DataSharingService* data_sharing_service,
      DataSharingServiceAndroid* data_sharing_service_android);
  ~GroupDataObserverBridge() override;

  GroupDataObserverBridge(const GroupDataObserverBridge&) = delete;
  GroupDataObserverBridge& operator=(const GroupDataObserverBridge&) = delete;

  // DataSharingService::Observer impl:
  void OnGroupChanged(const GroupData& group_data,
                      const base::Time& event_time) override;
  void OnGroupAdded(const GroupData& group_data,
                    const base::Time& event_time) override;
  void OnGroupRemoved(const GroupId& group_id,
                      const base::Time& event_time) override;

 private:
  ScopedJavaGlobalRef<JObserverBridge> java_obj_;
  base::ScopedObservation<DataSharingService, DataSharingService::Observer>
      scoped_obs_{this};
};

DataSharingServiceAndroid::GroupDataObserverBridge::GroupDataObserverBridge(
    DataSharingService* data_sharing_service,
    DataSharingServiceAndroid* data_sharing_service_android) {
  java_obj_ = data_sharing_service_android->GetJavaObserverBridge();
  scoped_obs_.Observe(data_sharing_service);
}

DataSharingServiceAndroid::GroupDataObserverBridge::~GroupDataObserverBridge() =
    default;

void DataSharingServiceAndroid::GroupDataObserverBridge::OnGroupChanged(
    const GroupData& group_data, const base::Time& event_time) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JGroupData> j_group =
      data_sharing::conversion::CreateJavaGroupData(env, group_data);
  java_obj_->onGroupChanged(env, j_group);
}

void DataSharingServiceAndroid::GroupDataObserverBridge::OnGroupAdded(
    const GroupData& group_data, const base::Time& event_time) {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JGroupData> j_group =
      data_sharing::conversion::CreateJavaGroupData(env, group_data);
  java_obj_->onGroupAdded(env, j_group);
}

void DataSharingServiceAndroid::GroupDataObserverBridge::OnGroupRemoved(
    const GroupId& group_id, const base::Time& event_time) {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->onGroupRemoved(env, group_id.value());
}

// This function is declared in data_sharing_service.h and
// should be linked in to any binary using
// DataSharingService::GetJavaObject.
// static
ScopedJavaLocalRef<JDataSharingService> DataSharingService::GetJavaObject(
    DataSharingService* service) {
  if (!service->GetUserData(kDataSharingServiceBridgeKey)) {
    service->SetUserData(kDataSharingServiceBridgeKey,
                         std::make_unique<DataSharingServiceAndroid>(service));
  }

  DataSharingServiceAndroid* bridge = static_cast<DataSharingServiceAndroid*>(
      service->GetUserData(kDataSharingServiceBridgeKey));

  // DataSharingServiceImpl implements DataSharingService, and generated mirror
  // types are flat.
  return bridge->GetJavaObject().As<JDataSharingService>();
}

DataSharingServiceAndroid::DataSharingServiceAndroid(
    DataSharingService* data_sharing_service)
    : data_sharing_service_(data_sharing_service),
      network_loader_(std::make_unique<DataSharingNetworkLoaderAndroid>(
          data_sharing_service->GetDataSharingNetworkLoader())) {
  DCHECK(data_sharing_service_);
  JNIEnv* env = AttachCurrentThread();
  java_obj_.Reset(env, DataSharingServiceImplJni::create(
                           env, reinterpret_cast<int64_t>(this)));
  observer_bridge_ =
      std::make_unique<GroupDataObserverBridge>(data_sharing_service, this);
}

DataSharingServiceAndroid::~DataSharingServiceAndroid() {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->clearNativePtr(env);
}

void DataSharingServiceAndroid::ReadGroup(
    const std::string& group_id,
    JavaRef<JCallback<JDataSharingService_GroupDataOrFailureOutcome>>
        j_callback) {
  // TODO(crbug.com/382033539): migrate android implementation to use
  // synchronous ReadGroup().
  data_sharing_service_->ReadGroupDeprecated(
      GroupId(group_id),
      base::BindOnce(
          &RunGroupDataOrFailureOutcomeCallback,
          ScopedJavaGlobalRef<
              JCallback<JDataSharingService_GroupDataOrFailureOutcome>>(
              j_callback)));
}

void DataSharingServiceAndroid::CreateGroup(
    const std::string& group_name,
    JavaRef<JCallback<JDataSharingService_GroupDataOrFailureOutcome>>
        j_callback) {
  data_sharing_service_->CreateGroup(
      group_name,
      base::BindOnce(
          &RunGroupDataOrFailureOutcomeCallback,
          ScopedJavaGlobalRef<
              JCallback<JDataSharingService_GroupDataOrFailureOutcome>>(
              j_callback)));
}

void DataSharingServiceAndroid::InviteMember(
    const std::string& group_id,
    const std::string& invitee_email,
    JavaRef<JCallback<JInteger>> j_callback) {
  data_sharing_service_->InviteMember(
      GroupId(group_id), invitee_email,
      base::BindOnce(&RunPeopleGroupActionOutcomeCallback,
                     ScopedJavaGlobalRef<JCallback<JInteger>>(j_callback)));
}

void DataSharingServiceAndroid::AddMember(
    const std::string& group_id,
    const std::string& access_token,
    JavaRef<JCallback<JInteger>> j_callback) {
  data_sharing_service_->AddMember(
      GroupId(group_id), access_token,
      base::BindOnce(&RunPeopleGroupActionOutcomeCallback,
                     ScopedJavaGlobalRef<JCallback<JInteger>>(j_callback)));
}

void DataSharingServiceAndroid::RemoveMember(
    const std::string& group_id,
    const std::string& member_email,
    JavaRef<JCallback<JInteger>> j_callback) {
  data_sharing_service_->RemoveMember(
      GroupId(group_id), member_email,
      base::BindOnce(&RunPeopleGroupActionOutcomeCallback,
                     ScopedJavaGlobalRef<JCallback<JInteger>>(j_callback)));
}

bool DataSharingServiceAndroid::IsEmptyService() {
  return data_sharing_service_->IsEmptyService();
}

ScopedJavaLocalRef<JDataSharingNetworkLoader>
DataSharingServiceAndroid::GetNetworkLoader() {
  // DataSharingNetworkLoaderImpl implements DataSharingNetworkLoader, and
  // generated mirror types are flat.
  return network_loader_->GetJavaObject().As<JDataSharingNetworkLoader>();
}

ScopedJavaLocalRef<JGURL> DataSharingServiceAndroid::GetDataSharingUrl(
    JNIEnv* env,
    const std::string& group_id,
    const std::string& access_token) {
  // Note that this function is only passing the required fields to the native
  // service.
  std::unique_ptr<GURL> url = data_sharing_service_->GetDataSharingUrl(
      GroupData(GroupId(group_id), /*display_name*/ "", /*members*/ {},
                /*former_members*/ {}, access_token));

  if (url) {
    return url::GURLAndroid::FromNativeGURL(env, *url);
  } else {
    return nullptr;
  }
}

ScopedJavaLocalRef<JDataSharingService_ParseUrlResult>
DataSharingServiceAndroid::ParseDataSharingUrl(JNIEnv* env,
                                               JavaRef<JGURL> j_url) {
  ParseUrlResult parse_result = DataSharingUtils::ParseDataSharingUrl(
      url::GURLAndroid::ToNativeGURL(env, j_url));
  return DataSharingConversionBridge::CreateParseUrlResult(env, parse_result);
}

void DataSharingServiceAndroid::EnsureGroupVisibility(
    const std::string& group_id,
    JavaRef<JCallback<JDataSharingService_GroupDataOrFailureOutcome>>
        j_callback) {
  data_sharing_service_->EnsureGroupVisibility(
      GroupId(group_id),
      base::BindOnce(
          &RunGroupDataOrFailureOutcomeCallback,
          ScopedJavaGlobalRef<
              JCallback<JDataSharingService_GroupDataOrFailureOutcome>>(
              j_callback)));
}

void DataSharingServiceAndroid::GetSharedEntitiesPreview(
    const std::string& group_id,
    const std::string& access_token,
    JavaRef<JCallback<JDataSharingService_SharedDataPreviewOrFailureOutcome>>
        j_callback) {
  data_sharing_service_->GetSharedEntitiesPreview(
      GroupToken(GroupId(group_id), access_token),
      base::BindOnce(
          &RunSharedDataPreviewOrFailureOutcomeCallback,
          ScopedJavaGlobalRef<
              JCallback<JDataSharingService_SharedDataPreviewOrFailureOutcome>>(
              j_callback)));
}

ScopedJavaLocalRef<JDataSharingUIDelegate>
DataSharingServiceAndroid::GetUiDelegate() {
  return data_sharing_service_->GetUiDelegate()->GetJavaObject();
}

void DataSharingServiceAndroid::Log(
    /*logger_common::mojom::LogSource*/ int32_t source,
    const std::string& message) {
  DATA_SHARING_LOG(static_cast<logger_common::mojom::LogSource>(source),
                   data_sharing_service_->GetLogger(), message);
}

ScopedJavaLocalRef<JDataSharingServiceImpl>
DataSharingServiceAndroid::GetJavaObject() {
  return ScopedJavaLocalRef<JDataSharingServiceImpl>(java_obj_);
}

ScopedJavaLocalRef<JObserverBridge>
DataSharingServiceAndroid::GetJavaObserverBridge() {
  JNIEnv* env = AttachCurrentThread();
  return java_obj_->getObserverBridge(env);
}

static ScopedJavaLocalRef<JGURL>
JNI_DataSharingServiceImpl_GetDataSharingUrlForTesting(
    JNIEnv* env,
    const std::string& group_id,
    const std::string& access_token) {
  GURL url = *DataSharingServiceImpl::GetDataSharingUrl(
      GroupToken(GroupId(group_id), access_token));
  return url::GURLAndroid::FromNativeGURL(env, url);
}

void DataSharingServiceAndroid::SetSharedEntitiesPreviewForTesting(
    const std::string& group_id) {
  auto fake_proxy = std::make_unique<FakePreviewServerProxy>();
  data_sharing::SharedTabGroupPreview preview;
  preview.title = "my group title";

  for (int i = 0; i < 3; i++) {
    preview.tabs.emplace_back(
        GURL("https://google.com/" + base::NumberToString(i)));
  }
  data_sharing::SharedDataPreview sharedDataPreview;
  sharedDataPreview.shared_tab_group_preview = std::move(preview);
  data_sharing::DataSharingService::SharedDataPreviewOrFailureOutcome outcome =
      std::move(sharedDataPreview);

  fake_proxy->SetSharedEntitiesPreviewForTesting(GroupId(group_id),
                                                 std::move(outcome));

  data_sharing_service_->SetPreviewServerProxyForTesting(std::move(fake_proxy));
}

}  // namespace data_sharing

DEFINE_JNI(DataSharingServiceImpl)
DEFINE_JNI(ObserverBridge)
