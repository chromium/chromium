// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/collaboration/internal/android/collaboration_service_android.h"

#include <memory>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "components/collaboration/internal/core_jni_headers/CollaborationServiceImpl_jni.h"
#include "components/collaboration/public/android/conversion_utils.h"
#include "components/collaboration/public/collaboration_controller_delegate.h"
#include "components/collaboration/public/collaboration_service.h"
#include "components/data_sharing/public/android/conversion_utils.h"
#include "components/saved_tab_groups/public/android/tab_group_sync_conversions_bridge.h"
#include "components/saved_tab_groups/public/android/tab_group_sync_conversions_utils.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/collaboration/public/core_jni_headers/ServiceStatus_jni.h"

using data_sharing::GroupData;
using data_sharing::GroupId;
using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;
using jni_zero::ScopedJavaLocalRef;

namespace collaboration {
namespace {

const char kCollaborationServiceBridgeKey[] = "collaboration_service_bridge";

}  // namespace

// This function is declared in collaboration_service.h and
// should be linked in to any binary using
// CollaborationService::GetJavaObject.
// static
ScopedJavaLocalRef<JCollaborationService> CollaborationService::GetJavaObject(
    CollaborationService* service) {
  if (!service->GetUserData(kCollaborationServiceBridgeKey)) {
    service->SetUserData(
        kCollaborationServiceBridgeKey,
        std::make_unique<CollaborationServiceAndroid>(service));
  }

  CollaborationServiceAndroid* bridge =
      static_cast<CollaborationServiceAndroid*>(
          service->GetUserData(kCollaborationServiceBridgeKey));

  // CollaborationServiceImpl implements CollaborationService, and generated
  // mirror types are flat.
  return bridge->GetJavaObject().As<JCollaborationService>();
}

CollaborationServiceAndroid::CollaborationServiceAndroid(
    CollaborationService* collaboration_service)
    : collaboration_service_(collaboration_service) {
  DCHECK(collaboration_service_);
  JNIEnv* env = AttachCurrentThread();
  java_obj_.Reset(env, CollaborationServiceImplJni::create(
                           env, reinterpret_cast<int64_t>(this)));
}

CollaborationServiceAndroid::~CollaborationServiceAndroid() {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->clearNativePtr(env);
}

bool CollaborationServiceAndroid::IsEmptyService() {
  return collaboration_service_->IsEmptyService();
}

void CollaborationServiceAndroid::StartJoinFlow(JNIEnv* env,
                                                int64_t delegateNativePtr,
                                                JavaRef<JGURL> j_url) {
  collaboration_service_->StartJoinFlow(
      conversion::GetDelegateUniquePtrFromJava(delegateNativePtr),
      url::GURLAndroid::ToNativeGURL(env, j_url));
}

void CollaborationServiceAndroid::StartShareOrManageFlow(
    JNIEnv* env,
    int64_t delegateNativePtr,
    const std::string& sync_group_id,
    JavaRef<JLocalTabGroupId> j_local_group_id,
    int32_t entry) {
  tab_groups::EitherGroupID either_id =
      tab_groups::JavaSyncOrLocalGroupIdToEitherGroupId(env, sync_group_id,
                                                        j_local_group_id);

  collaboration_service_->StartShareOrManageFlow(
      conversion::GetDelegateUniquePtrFromJava(delegateNativePtr), either_id,
      static_cast<CollaborationServiceShareOrManageEntryPoint>(entry));
}

void CollaborationServiceAndroid::StartLeaveOrDeleteFlow(
    JNIEnv* env,
    int64_t delegateNativePtr,
    const std::string& sync_group_id,
    JavaRef<JLocalTabGroupId> j_local_group_id,
    int32_t entry) {
  tab_groups::EitherGroupID either_id =
      tab_groups::JavaSyncOrLocalGroupIdToEitherGroupId(env, sync_group_id,
                                                        j_local_group_id);

  collaboration_service_->StartLeaveOrDeleteFlow(
      conversion::GetDelegateUniquePtrFromJava(delegateNativePtr), either_id,
      static_cast<CollaborationServiceLeaveOrDeleteEntryPoint>(entry));
}

ScopedJavaLocalRef<JServiceStatus>
CollaborationServiceAndroid::GetServiceStatus(JNIEnv* env) {
  ServiceStatus status = collaboration_service_->GetServiceStatus();

  return ServiceStatusJni::createServiceStatus(
      env, static_cast<int>(status.signin_status),
      static_cast<int>(status.sync_status),
      static_cast<int>(status.collaboration_status));
}

int32_t CollaborationServiceAndroid::GetCurrentUserRoleForGroup(
    const std::string& group_id) {
  data_sharing::MemberRole role =
      collaboration_service_->GetCurrentUserRoleForGroup(GroupId(group_id));

  return static_cast<int32_t>(role);
}

jni_zero::ScopedJavaLocalRef<JGroupData>
CollaborationServiceAndroid::GetGroupData(JNIEnv* env,
                                          const std::string& group_id) {
  const std::optional<GroupData> data =
      collaboration_service_->GetGroupData(GroupId(group_id));
  if (!data.has_value()) {
    return nullptr;
  }

  return data_sharing::conversion::CreateJavaGroupData(env, data.value());
}

void CollaborationServiceAndroid::LeaveGroup(
    const std::string& group_id,
    JavaRef<JCallback<JBoolean>> j_callback) {
  collaboration_service_->LeaveGroup(
      GroupId(group_id),
      base::BindOnce(&base::android::RunBooleanCallbackAndroid,
                     ScopedJavaGlobalRef<JCallback<JBoolean>>(j_callback)));
}

void CollaborationServiceAndroid::DeleteGroup(
    const std::string& group_id,
    JavaRef<JCallback<JBoolean>> j_callback) {
  collaboration_service_->DeleteGroup(
      GroupId(group_id),
      base::BindOnce(&base::android::RunBooleanCallbackAndroid,
                     ScopedJavaGlobalRef<JCallback<JBoolean>>(j_callback)));
}

ScopedJavaLocalRef<JCollaborationServiceImpl>
CollaborationServiceAndroid::GetJavaObject() {
  return ScopedJavaLocalRef<JCollaborationServiceImpl>(java_obj_);
}

void CollaborationServiceAndroid::OnServiceStatusChanged(
    const ServiceStatusUpdate& update) {
  JNIEnv* env = AttachCurrentThread();

  auto j_old_status = ServiceStatusJni::createServiceStatus(
      env, static_cast<int>(update.old_status.signin_status),
      static_cast<int>(update.old_status.sync_status),
      static_cast<int>(update.old_status.collaboration_status));
  auto j_new_status = ServiceStatusJni::createServiceStatus(
      env, static_cast<int>(update.new_status.signin_status),
      static_cast<int>(update.new_status.sync_status),
      static_cast<int>(update.new_status.collaboration_status));

  java_obj_->onServiceStatusChanged(env, j_old_status, j_new_status);
}

}  // namespace collaboration

DEFINE_JNI(CollaborationServiceImpl)
DEFINE_JNI(ServiceStatus)
