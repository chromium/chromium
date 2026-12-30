// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/collaboration/internal/android/messaging/messaging_backend_service_bridge.h"

#include <memory>
#include <optional>
#include <set>

#include "base/android/jni_string.h"
#include "base/containers/to_vector.h"
#include "base/functional/callback.h"
#include "base/memory/ptr_util.h"
#include "base/notreached.h"
#include "base/uuid.h"
#include "components/collaboration/internal/android/messaging/conversion_utils.h"
#include "components/collaboration/public/messaging/activity_log.h"
#include "components/collaboration/public/messaging/message.h"
#include "components/saved_tab_groups/public/android/tab_group_sync_conversions_bridge.h"
#include "components/saved_tab_groups/public/android/tab_group_sync_conversions_utils.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/collaboration/internal/messaging_jni_headers/MessagingBackendServiceBridge_jni.h"

namespace collaboration::messaging::android {
namespace {
const char kMessagingBackendServiceBridgeUserDataKey[] =
    "messaging_backend_service";
constexpr int32_t kInvalidTabId = -1;
}  // namespace

// static
jni_zero::ScopedJavaLocalRef<JMessagingBackendService>
MessagingBackendServiceBridge::GetBridgeForMessagingBackendService(
    MessagingBackendService* service) {
  if (!service->GetUserData(kMessagingBackendServiceBridgeUserDataKey)) {
    service->SetUserData(
        kMessagingBackendServiceBridgeUserDataKey,
        base::WrapUnique(new MessagingBackendServiceBridge(service)));
  }

  MessagingBackendServiceBridge* bridge =
      static_cast<MessagingBackendServiceBridge*>(
          service->GetUserData(kMessagingBackendServiceBridgeUserDataKey));
  return bridge->GetJavaObject();
}

// static
std::unique_ptr<MessagingBackendServiceBridge>
MessagingBackendServiceBridge::CreateForTest(MessagingBackendService* service) {
  MessagingBackendServiceBridge* bridge =
      new MessagingBackendServiceBridge(service);
  return base::WrapUnique(bridge);
}

MessagingBackendServiceBridge::MessagingBackendServiceBridge(
    MessagingBackendService* service)
    : service_(service) {
  java_ref_.Reset(MessagingBackendServiceBridgeJni::create(
      jni_zero::AttachCurrentThread(), reinterpret_cast<intptr_t>(this)));

  service_->AddPersistentMessageObserver(this);
  service_->SetInstantMessageDelegate(this);
}

MessagingBackendServiceBridge::~MessagingBackendServiceBridge() {
  service_->SetInstantMessageDelegate(nullptr);
  service_->RemovePersistentMessageObserver(this);

  java_ref_->onNativeDestroyed(jni_zero::AttachCurrentThread());
}

jni_zero::ScopedJavaLocalRef<JMessagingBackendService>
MessagingBackendServiceBridge::GetJavaObject() {
  // MessagingBackendServiceBridge implements MessagingBackendService, and
  // generated mirror types are flat.
  return jni_zero::ScopedJavaLocalRef<JMessagingBackendService>(
      java_ref_.As<JMessagingBackendService>());
}

bool MessagingBackendServiceBridge::IsInitialized() {
  return service_->IsInitialized();
}

jni_zero::ScopedJavaLocalRef<JList<JPersistentMessage>>
MessagingBackendServiceBridge::GetMessagesForTab(
    JNIEnv* env,
    int32_t j_local_tab_id,
    const std::optional<std::string>& sync_tab_id_str,
    int32_t j_type) {
  auto type = static_cast<PersistentNotificationType>(j_type);

  if (j_local_tab_id != kInvalidTabId) {
    CHECK(!sync_tab_id_str);
    tab_groups::LocalTabID tab_id = tab_groups::FromJavaTabId(j_local_tab_id);
    auto messages = service_->GetMessagesForTab(tab_id, type);
    return PersistentMessagesToJava(env, messages);
  }
  if (sync_tab_id_str) {
    CHECK(j_local_tab_id == kInvalidTabId);
    base::Uuid sync_tab_id = base::Uuid::ParseLowercase(*sync_tab_id_str);
    auto messages = service_->GetMessagesForTab(sync_tab_id, type);
    return PersistentMessagesToJava(env, messages);
  }

  NOTREACHED();
}

jni_zero::ScopedJavaLocalRef<JList<JPersistentMessage>>
MessagingBackendServiceBridge::GetMessagesForGroup(
    JNIEnv* env,
    jni_zero::JavaRef<JLocalTabGroupId> j_local_group_id,
    const std::optional<std::string>& sync_group_id_str,
    int32_t j_type) {
  auto type = static_cast<PersistentNotificationType>(j_type);

  if (j_local_group_id) {
    CHECK(!sync_group_id_str);
    auto group_id =
        tab_groups::TabGroupSyncConversionsBridge::FromJavaTabGroupId(
            env, j_local_group_id);
    auto messages = service_->GetMessagesForGroup(group_id, type);
    return PersistentMessagesToJava(env, messages);
  }
  if (sync_group_id_str) {
    CHECK(!j_local_group_id);
    base::Uuid sync_group_id = base::Uuid::ParseLowercase(*sync_group_id_str);
    auto messages = service_->GetMessagesForGroup(sync_group_id, type);
    return PersistentMessagesToJava(env, messages);
  }

  NOTREACHED();
}

jni_zero::ScopedJavaLocalRef<JList<JPersistentMessage>>
MessagingBackendServiceBridge::GetMessages(JNIEnv* env, int32_t j_type) {
  auto type = static_cast<PersistentNotificationType>(j_type);
  auto messages = service_->GetMessages(type);
  return PersistentMessagesToJava(env, messages);
}

jni_zero::ScopedJavaLocalRef<JList<JActivityLogItem>>
MessagingBackendServiceBridge::GetActivityLog(
    JNIEnv* env,
    const std::string& collaboration_id) {
  ActivityLogQueryParams query_params;
  query_params.collaboration_id = data_sharing::GroupId(collaboration_id);
  auto activity_log_items = service_->GetActivityLog(query_params);
  return ActivityLogItemsToJava(env, activity_log_items);
}

void MessagingBackendServiceBridge::ClearDirtyTabMessagesForGroup(
    const std::string& collaboration_id) {
  service_->ClearDirtyTabMessagesForGroup(
      data_sharing::GroupId(collaboration_id));
}

void MessagingBackendServiceBridge::ClearPersistentMessage(
    const std::string& message_id_str,
    int32_t j_type) {
  auto type = static_cast<PersistentNotificationType>(j_type);
  service_->ClearPersistentMessage(base::Uuid::ParseLowercase(message_id_str),
                                   type);
}

void MessagingBackendServiceBridge::RunInstantaneousMessageSuccessCallback(
    int64_t j_callback,
    bool j_result) {
  CHECK(j_callback);
  std::unique_ptr<
      MessagingBackendService::InstantMessageDelegate::SuccessCallback>
      callback_ptr(
          reinterpret_cast<MessagingBackendService::InstantMessageDelegate::
                               SuccessCallback*>(j_callback));
  std::move(*callback_ptr).Run(j_result);
}

void MessagingBackendServiceBridge::OnMessagingBackendServiceInitialized() {
  if (java_ref_.is_null()) {
    return;
  }

  java_ref_->onMessagingBackendServiceInitialized(
      jni_zero::AttachCurrentThread());
}

void MessagingBackendServiceBridge::DisplayPersistentMessage(
    PersistentMessage message) {
  if (java_ref_.is_null()) {
    return;
  }
  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_ref_->displayPersistentMessage(env,
                                      PersistentMessageToJava(env, message));
}
void MessagingBackendServiceBridge::HidePersistentMessage(
    PersistentMessage message) {
  if (java_ref_.is_null()) {
    return;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_ref_->hidePersistentMessage(env, PersistentMessageToJava(env, message));
}

void MessagingBackendServiceBridge::DisplayInstantaneousMessage(
    InstantMessage message,
    InstantMessageDelegate::SuccessCallback success_callback) {
  if (java_ref_.is_null()) {
    // We definitely failed to display the message.
    std::move(success_callback).Run(false);
    return;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();

  // We expect Java to always call us back through
  // MessagingBackendServiceBridge::RunInstantaneousMessageSuccessCallback,
  // Copy |callback| on the heap to pass the pointer through JNI. This callback
  // will be deleted when it's run.
  CHECK(!success_callback.is_null());
  int64_t j_native_ptr = reinterpret_cast<int64_t>(
      new MessagingBackendService::InstantMessageDelegate::SuccessCallback(
          std::move(success_callback)));

  java_ref_->displayInstantaneousMessage(
      env, InstantMessageToJava(env, message), j_native_ptr);
}

void MessagingBackendServiceBridge::HideInstantaneousMessage(
    const std::set<base::Uuid>& message_ids) {
  if (java_ref_.is_null()) {
    return;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  java_ref_->hideInstantaneousMessage(
      env, base::ToVector(message_ids, &base::Uuid::AsLowercaseString));
}

}  // namespace collaboration::messaging::android

DEFINE_JNI(MessagingBackendServiceBridge)
