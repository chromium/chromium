// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SHARING_MESSAGE_SHARING_CHANNEL_SENDER_H_
#define COMPONENTS_SHARING_MESSAGE_SHARING_CHANNEL_SENDER_H_

#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "components/sharing_message/proto/sharing_message.pb.h"
#include "components/sharing_message/sharing_constants.h"
#include "components/sharing_message/sharing_send_message_result.h"
#include "components/sharing_message/sharing_target_device_info.h"
#include "components/sync/protocol/sharing_message_specifics.pb.h"
#include "components/sync/protocol/unencrypted_sharing_message.pb.h"
#include "components/sync_device_info/device_info.h"

namespace gcm {
class GCMDriver;
enum class GCMEncryptionResult;
}  // namespace gcm

namespace syncer {
class DeviceInfoTracker;
class LocalDeviceInfoProvider;
}  // namespace syncer

namespace sync_pb {
class SharingMessageCommitError;
}

enum class SharingChannelType;
class SharingMessageBridge;

// Responsible for sending Sharing messages over the available delivery
// channels (FCM and iOS/Chime push).
class SharingChannelSender {
 public:
  using SharingMessage = components_sharing_message::SharingMessage;
  using SendMessageCallback =
      base::OnceCallback<void(SharingSendMessageResult result,
                              std::optional<std::string> message_id,
                              SharingChannelType channel_type)>;

  SharingChannelSender(
      SharingMessageBridge* sharing_message_bridge,
      gcm::GCMDriver* gcm_driver,
      const syncer::DeviceInfoTracker* device_info_tracker,
      const syncer::LocalDeviceInfoProvider* local_device_info_provider);
  SharingChannelSender(const SharingChannelSender&) = delete;
  SharingChannelSender& operator=(const SharingChannelSender&) = delete;
  virtual ~SharingChannelSender();

  // Sends an encrypted |message| to |device|. |callback| will be invoked with
  // the send result.
  virtual void SendFcmMessageToDevice(const SharingTargetDeviceInfo& device,
                                      base::TimeDelta time_to_live,
                                      SharingMessage message,
                                      SendMessageCallback callback);

  // Sends an unencrypted |message| to |device| via iOS/Chime push. |callback|
  // will be invoked with the send result.
  virtual void SendIosPushMessageToDevice(
      const SharingTargetDeviceInfo& device,
      sync_pb::UnencryptedSharingMessage message,
      SendMessageCallback callback);

  // Sends a |message| to device identified by |fcm_configuration|, which
  // expires after |time_to_live| seconds. |callback| will be invoked with
  // message_id if asynchronous operation succeeded, or std::nullopt if
  // operation failed.
  virtual void SendMessageToFcmTarget(
      const components_sharing_message::FCMChannelConfiguration&
          fcm_configuration,
      base::TimeDelta time_to_live,
      SharingMessage message,
      SendMessageCallback callback);

  // Sends a |message| to device identified by |server_channel|, |callback| will
  // be invoked with message_id if asynchronous operation succeeded, or
  // std::nullopt if operation failed.
  virtual void SendMessageToServerTarget(
      const components_sharing_message::ServerChannelConfiguration&
          server_channel,
      SharingMessage message,
      SendMessageCallback callback);

  // Used to inject a fake SharingMessageBridge in integration tests.
  void SetSharingMessageBridgeForTesting(
      SharingMessageBridge* sharing_message_bridge);

 private:
  void EncryptMessage(sync_pb::SharingMessageSpecifics::ChannelConfiguration
                          channel_configuration,
                      const std::string& p256dh,
                      const std::string& auth_secret,
                      SharingMessage message,
                      SharingChannelType channel_type,
                      SendMessageCallback callback);

  void OnMessageEncrypted(sync_pb::SharingMessageSpecifics::ChannelConfiguration
                              channel_configuration,
                          SharingChannelType channel_type,
                          std::string message_id,
                          SendMessageCallback callback,
                          gcm::GCMEncryptionResult result,
                          std::string message);

  void OnMessageSentViaSync(SendMessageCallback callback,
                            const std::string& message_id,
                            SharingChannelType channel_type,
                            const sync_pb::SharingMessageCommitError& error);

  bool SetMessageSenderInfo(SharingMessage* message);

  // Returns whether `target_device_info` is opted in to receiving SendTab push
  // notifications.
  bool CanSendSendTabPushMessage(
      const syncer::DeviceInfo& target_device_info) const;

  raw_ptr<SharingMessageBridge> sharing_message_bridge_;
  const raw_ptr<gcm::GCMDriver, AcrossTasksDanglingUntriaged> gcm_driver_;
  const raw_ptr<const syncer::DeviceInfoTracker> device_info_tracker_;
  const raw_ptr<const syncer::LocalDeviceInfoProvider>
      local_device_info_provider_;

  base::WeakPtrFactory<SharingChannelSender> weak_ptr_factory_{this};
};

#endif  // COMPONENTS_SHARING_MESSAGE_SHARING_CHANNEL_SENDER_H_
