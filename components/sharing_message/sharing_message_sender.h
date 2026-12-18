// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SHARING_MESSAGE_SHARING_MESSAGE_SENDER_H_
#define COMPONENTS_SHARING_MESSAGE_SHARING_MESSAGE_SENDER_H_

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "components/sharing_message/pending_outgoing_message.h"
#include "components/sharing_message/proto/sharing_message.pb.h"
#include "components/sharing_message/sharing_constants.h"
#include "components/sharing_message/sharing_target_device_info.h"
#include "components/sync/model/syncable_service.h"
#include "components/sync/service/sync_service_observer.h"

namespace sharing_message {
enum MessageType : int;
}  // namespace sharing_message

namespace syncer {
class DeviceInfo;
class LocalDeviceInfoProvider;
class SyncService;
}  // namespace syncer

namespace sync_pb {
class UnencryptedSharingMessage;
}  // namespace sync_pb

enum class SharingChannelType;
class SharingChannelSender;
enum class SharingDevicePlatform;
enum class SharingSendMessageResult;

class SharingMessageSender : public syncer::SyncServiceObserver {
 public:
  using ResponseCallback = base::OnceCallback<void(
      SharingSendMessageResult,
      std::unique_ptr<components_sharing_message::ResponseMessage>)>;
  using SendAckCallback = base::OnceCallback<void(SharingSendMessageResult)>;

  // `local_device_info_provider` and `sync_service` are retained and must
  // outlive this object (`sync_service` is also observed and may be destroyed
  // earlier if `OnSyncShutdown()` is called). Both must be non-null in
  // production (may be null in tests).
  SharingMessageSender(
      std::unique_ptr<SharingChannelSender> channel_sender,
      syncer::LocalDeviceInfoProvider* local_device_info_provider,
      syncer::SyncService* sync_service,
      syncer::SyncableService::StartSyncFlare start_sync_flare,
      scoped_refptr<base::SingleThreadTaskRunner> task_runner);
  SharingMessageSender(const SharingMessageSender&) = delete;
  SharingMessageSender& operator=(const SharingMessageSender&) = delete;
  ~SharingMessageSender() override;

  virtual base::OnceClosure SendMessageToDevice(
      const SharingTargetDeviceInfo& device,
      base::TimeDelta response_timeout,
      components_sharing_message::SharingMessage message,
      ResponseCallback callback);

  virtual base::OnceClosure SendIosPushMessageToDevice(
      const SharingTargetDeviceInfo& device,
      sync_pb::UnencryptedSharingMessage message,
      ResponseCallback callback);

  virtual base::OnceClosure SendMessageToServerTarget(
      const components_sharing_message::ServerChannelConfiguration&
          server_channel,
      base::TimeDelta response_timeout,
      components_sharing_message::SharingMessage message,
      ResponseCallback callback);

  // Sends an ack for `original_message_id` over `fcm_channel`.
  virtual void SendAckMessageToFcmTarget(
      const components_sharing_message::FCMChannelConfiguration& fcm_channel,
      std::string original_message_id,
      std::unique_ptr<components_sharing_message::ResponseMessage> response,
      SendAckCallback callback);

  // Sends an ack for `original_message_id` over `server_channel`.
  virtual void SendAckMessageToServerTarget(
      const components_sharing_message::ServerChannelConfiguration&
          server_channel,
      std::string original_message_id,
      std::unique_ptr<components_sharing_message::ResponseMessage> response,
      SendAckCallback callback);

  virtual void OnAckReceived(
      const std::string& message_id,
      std::unique_ptr<components_sharing_message::ResponseMessage> response);

  // Fails all pending messages with `SharingSendMessageResult::kInternalError`.
  virtual void FailPendingMessages();

  // syncer::SyncServiceObserver:
  void OnStateChanged(syncer::SyncService* sync_service) override;
  void OnSyncShutdown(syncer::SyncService* sync_service) override;

  // Returns SharingChannelSender for testing.
  SharingChannelSender* GetChannelSenderForTesting() const;

 private:
  struct SentMessageMetadata {
    SentMessageMetadata(ResponseCallback callback,
                        base::TimeTicks timestamp,
                        sharing_message::MessageType type,
                        SharingDevicePlatform receiver_device_platform,
                        int trace_id,
                        base::TimeDelta receiver_pulse_interval);
    SentMessageMetadata(SentMessageMetadata&& other);
    SentMessageMetadata& operator=(SentMessageMetadata&& other);
    ~SentMessageMetadata();

    ResponseCallback callback;
    base::TimeTicks timestamp;
    sharing_message::MessageType type;
    SharingDevicePlatform receiver_device_platform;
    int trace_id;
    SharingChannelType channel_type = SharingChannelType::kUnknown;
    base::TimeDelta receiver_pulse_interval;
    // Set to true once the message is successfully committed and awaiting an
    // ack.
    bool is_waiting_for_ack = false;
  };

  using PendingOutgoingMessage = sharing_message::PendingOutgoingMessage;
  using SendTarget = PendingOutgoingMessage::SendTarget;

  void OnMessageSent(const std::string& message_guid,
                     sharing_message::MessageType message_type,
                     SharingSendMessageResult result,
                     std::optional<std::string> message_id,
                     SharingChannelType channel_type);

  void InvokeSendMessageCallback(
      const std::string& message_guid,
      SharingSendMessageResult result,
      std::unique_ptr<components_sharing_message::ResponseMessage> response);

  // Invokes the send callback with `kAckTimeout` if the message was already
  // committed and awaiting an ack, or `kCommitTimeout` otherwise.
  void OnMessageTimeout(const std::string& message_guid);

  base::OnceClosure SendMessageToTarget(
      base::TimeDelta response_timeout,
      components_sharing_message::SharingMessage message,
      SendTarget target,
      ResponseCallback callback);

  // Builds an ack `PendingOutgoingMessage` and sends or queues it depending on
  // `sync_service_` state.
  void SendAckMessageToTarget(
      SendTarget target,
      std::string original_message_id,
      std::unique_ptr<components_sharing_message::ResponseMessage> response,
      SendAckCallback callback);

  // Sends `pending_message` immediately if `SHARING_MESSAGE` sync is active and
  // (for non-ack messages) `local_device_info` is non-null; otherwise queues
  // it. For non-ack messages, `local_device_info` must be the current result of
  // `local_device_info_provider_->GetLocalDeviceInfo()` (ignored for ack
  // messages).
  void SendOrQueueMessage(
      std::unique_ptr<PendingOutgoingMessage> pending_message,
      const syncer::DeviceInfo* local_device_info);

  // Delegates ack and iOS push messages to `DoSendAckMessage()` and
  // `DoSendIosPushMessage()`; otherwise populates sender device metadata from
  // non-null `local_device_info` and dispatches `pending_message` to
  // `channel_sender_`.
  void DoSendMessage(std::unique_ptr<PendingOutgoingMessage> pending_message,
                     const syncer::DeviceInfo* local_device_info);

  // Dispatches an ack `pending_message` to `channel_sender_`.
  void DoSendAckMessage(
      std::unique_ptr<PendingOutgoingMessage> pending_message);

  // Re-checks the SendTab explicit passphrase restriction and dispatches an
  // iOS push `pending_message` to `channel_sender_`.
  void DoSendIosPushMessage(
      std::unique_ptr<PendingOutgoingMessage> pending_message,
      const syncer::DeviceInfo& local_device_info,
      const SentMessageMetadata& metadata);

  // Invoked when `local_device_info_provider_` finishes initializing.
  void OnLocalDeviceInfoInitialized();

  // Sends or fails queued messages whose readiness conditions are now met.
  void MaybeSendPendingMessages();

  // Triggers `start_sync_flare_` once if present to kick off deferred Sync
  // startup.
  void MaybeRunStartSyncFlare();

  static SentMessageMetadata CreateSentMessageMetadata(
      ResponseCallback callback,
      sharing_message::MessageType message_type,
      int trace_id,
      const SendTarget& target);

  std::unique_ptr<SharingChannelSender> channel_sender_;

  raw_ptr<syncer::LocalDeviceInfoProvider> local_device_info_provider_;
  raw_ptr<syncer::SyncService> sync_service_;
  syncer::SyncableService::StartSyncFlare start_sync_flare_;

  scoped_refptr<base::SingleThreadTaskRunner> task_runner_;

  base::ScopedObservation<syncer::SyncService, syncer::SyncServiceObserver>
      sync_service_observation_{this};
  // Subscription for `local_device_info_provider_` initialization when
  // outgoing messages are waiting to be sent.
  base::CallbackListSubscription local_device_info_ready_subscription_;
  // Outgoing regular, iOS push, and ack messages queued while waiting for
  // `local_device_info_provider_` and/or `SHARING_MESSAGE` sync to initialize.
  std::vector<std::unique_ptr<PendingOutgoingMessage>>
      pending_outgoing_messages_;

  // Map of random GUID to SentMessageMetadata.
  std::map<std::string, SentMessageMetadata> message_metadata_;
  // Map of FCM message_id to random GUID.
  std::map<std::string, std::string> message_guids_;
  // Map of FCM message_id to received ACK response messages.
  std::map<std::string,
           std::unique_ptr<components_sharing_message::ResponseMessage>>
      cached_ack_response_messages_;

  base::WeakPtrFactory<SharingMessageSender> weak_ptr_factory_{this};
};

#endif  // COMPONENTS_SHARING_MESSAGE_SHARING_MESSAGE_SENDER_H_
