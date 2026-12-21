// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_COLLABORATION_INTERNAL_ANDROID_MESSAGING_MESSAGING_BACKEND_SERVICE_BRIDGE_H_
#define COMPONENTS_COLLABORATION_INTERNAL_ANDROID_MESSAGING_MESSAGING_BACKEND_SERVICE_BRIDGE_H_

#include <optional>
#include <set>
#include <string>

#include "base/supports_user_data.h"
#include "base/uuid.h"
#include "components/collaboration/internal/android/messaging/conversion_utils.h"
#include "components/collaboration/internal/messaging_jni_headers/MessagingBackendServiceBridge_shared_jni.h"
#include "components/collaboration/public/messaging/messaging_backend_service.h"
#include "components/collaboration/public/messaging_jni/MessagingBackendService_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace collaboration::messaging::android {

// Java bridge class responsible for marshalling calls between the C++
// MessagingBackendService to the Java MessagingBackendService shim layer.  This
// class and the Java class have no business logic and handle conversions and
// call marshalling.
class MessagingBackendServiceBridge
    : public MessagingBackendService::PersistentMessageObserver,
      public MessagingBackendService::InstantMessageDelegate,
      public base::SupportsUserData::Data {
 public:
  // Returns the Java object that can be used as a Java proxy for the passed in
  // MessagingBackendService.
  static jni_zero::ScopedJavaLocalRef<JMessagingBackendService>
  GetBridgeForMessagingBackendService(MessagingBackendService* service);

  static std::unique_ptr<MessagingBackendServiceBridge> CreateForTest(
      MessagingBackendService* service);

  MessagingBackendServiceBridge(const MessagingBackendServiceBridge&) = delete;
  MessagingBackendServiceBridge& operator=(
      const MessagingBackendServiceBridge&) = delete;

  ~MessagingBackendServiceBridge() override;

  // Returns the companion Java object for this bridge.
  jni_zero::ScopedJavaLocalRef<JMessagingBackendService> GetJavaObject();

  // Methods called from Java via JNI.
  bool IsInitialized(JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<jobject> GetMessagesForTab(
      JNIEnv* env,
      int32_t j_local_tab_id,
      const std::optional<std::string>& sync_tab_id,
      int32_t j_type);
  jni_zero::ScopedJavaLocalRef<jobject> GetMessagesForGroup(
      JNIEnv* env,
      jni_zero::JavaRef<JLocalTabGroupId> j_local_group_id,
      const std::optional<std::string>& sync_group_id,
      int32_t j_type);
  jni_zero::ScopedJavaLocalRef<jobject> GetMessages(JNIEnv* env,
                                                    int32_t j_type);
  jni_zero::ScopedJavaLocalRef<jobject> GetActivityLog(
      JNIEnv* env,
      const std::string& collaboration_id);
  void ClearDirtyTabMessagesForGroup(JNIEnv* env,
                                     const std::string& collaboration_id);
  void ClearPersistentMessage(JNIEnv* env,
                              const std::string& message_id,
                              int32_t j_type);

  void RunInstantaneousMessageSuccessCallback(JNIEnv* env,
                                              int64_t j_callback,
                                              bool j_result);

 private:
  friend class MessagingBackendServiceBridgeTest;
  explicit MessagingBackendServiceBridge(MessagingBackendService* service);

  // MessagingBackendService::PersistentMessageObserver implementation.
  void OnMessagingBackendServiceInitialized() override;
  void DisplayPersistentMessage(PersistentMessage message) override;
  void HidePersistentMessage(PersistentMessage message) override;

  // MessagingBackendService::InstantMessageDelegate implementation.
  void DisplayInstantaneousMessage(
      InstantMessage message,
      InstantMessageDelegate::SuccessCallback success_callback) override;
  void HideInstantaneousMessage(
      const std::set<base::Uuid>& message_ids) override;

  raw_ptr<MessagingBackendService> service_;

  // A reference to the Java counterpart of this class.  See
  // MessagingBackendService.java.
  jni_zero::ScopedJavaGlobalRef<jobject> java_ref_;
};

}  // namespace collaboration::messaging::android

#endif  // COMPONENTS_COLLABORATION_INTERNAL_ANDROID_MESSAGING_MESSAGING_BACKEND_SERVICE_BRIDGE_H_
