// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sharing_message/sharing_message_sender.h"

#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/check_is_test.h"
#include "base/feature_list.h"
#include "base/functional/callback_helpers.h"
#include "base/notreached.h"
#include "base/task/single_thread_task_runner.h"
#include "base/trace_event/trace_event.h"
#include "base/uuid.h"
#include "components/sharing_message/features.h"
#include "components/sharing_message/proto/sharing_message_type.pb.h"
#include "components/sharing_message/sharing_channel_sender.h"
#include "components/sharing_message/sharing_constants.h"
#include "components/sharing_message/sharing_metrics.h"
#include "components/sharing_message/sharing_utils.h"
#include "components/sync/base/data_type.h"
#include "components/sync/protocol/unencrypted_sharing_message.pb.h"
#include "components/sync/service/sync_service.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/device_name_util.h"
#include "components/sync_device_info/local_device_info_provider.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"

namespace {

bool MessageTypeExpectsAck(sharing_message::MessageType message_type) {
  switch (message_type) {
    case sharing_message::SEND_TAB_TO_SELF_PUSH_NOTIFICATION:
    case sharing_message::DESKTOP_TO_MOBILE_PROMO_PUSH_NOTIFICATION:
      return false;
    default:
      return true;
  }
}

components_sharing_message::SharingMessage CreateAckSharingMessage(
    std::string original_message_id,
    std::unique_ptr<components_sharing_message::ResponseMessage> response) {
  components_sharing_message::SharingMessage sharing_message;
  components_sharing_message::AckMessage* ack_message =
      sharing_message.mutable_ack_message();
  ack_message->set_original_message_id(std::move(original_message_id));
  if (response) {
    ack_message->set_allocated_response_message(response.release());
  }
  return sharing_message;
}

SharingChannelSender::SendMessageCallback WrapSendAckCallback(
    SharingMessageSender::SendAckCallback callback) {
  return base::BindOnce(
      [](SharingMessageSender::SendAckCallback callback,
         SharingSendMessageResult result, std::optional<std::string> message_id,
         SharingChannelType channel_type) { std::move(callback).Run(result); },
      std::move(callback));
}

// Dispatches `message` to `channel_sender` according to the `target` variant.
// `time_to_live` is ignored for `ServerChannelConfiguration` targets.
void SendMessageToChannel(
    SharingChannelSender& channel_sender,
    const sharing_message::PendingOutgoingMessage::SendTarget& target,
    base::TimeDelta time_to_live,
    components_sharing_message::SharingMessage message,
    SharingChannelSender::SendMessageCallback on_sent) {
  std::visit(
      absl::Overload{
          [&](const SharingTargetDeviceInfo& device) {
            channel_sender.SendFcmMessageToDevice(
                device, time_to_live, std::move(message), std::move(on_sent));
          },
          [&](const components_sharing_message::FCMChannelConfiguration&
                  fcm_channel) {
            channel_sender.SendMessageToFcmTarget(fcm_channel, time_to_live,
                                                  std::move(message),
                                                  std::move(on_sent));
          },
          [&](const components_sharing_message::ServerChannelConfiguration&
                  server_channel) {
            channel_sender.SendMessageToServerTarget(
                server_channel, std::move(message), std::move(on_sent));
          }},
      target);
}

}  // namespace

SharingMessageSender::SharingMessageSender(
    std::unique_ptr<SharingChannelSender> channel_sender,
    syncer::LocalDeviceInfoProvider* local_device_info_provider,
    syncer::SyncService* sync_service,
    syncer::SyncableService::StartSyncFlare start_sync_flare,
    scoped_refptr<base::SingleThreadTaskRunner> task_runner)
    : channel_sender_(std::move(channel_sender)),
      local_device_info_provider_(local_device_info_provider),
      sync_service_(sync_service),
      start_sync_flare_(std::move(start_sync_flare)),
      task_runner_(std::move(task_runner)) {
  // `sync_service_` can be null in tests (e.g. `MockSharingMessageSender`).
  if (sync_service_) {
    sync_service_observation_.Observe(sync_service_);
  } else {
    CHECK_IS_TEST();
  }
}

SharingMessageSender::~SharingMessageSender() = default;

base::OnceClosure SharingMessageSender::SendMessageToDevice(
    const SharingTargetDeviceInfo& device,
    base::TimeDelta response_timeout,
    components_sharing_message::SharingMessage message,
    ResponseCallback callback) {
  return SendMessageToTarget(response_timeout, std::move(message), device,
                             std::move(callback));
}

base::OnceClosure SharingMessageSender::SendIosPushMessageToDevice(
    const SharingTargetDeviceInfo& device,
    sync_pb::UnencryptedSharingMessage message,
    ResponseCallback callback) {
  sharing_message::MessageType message_type =
      SharingPayloadCaseToMessageType(message.payload_case());
  int trace_id = GenerateSharingTraceId();
  std::string message_guid = base::Uuid::GenerateRandomV4().AsLowercaseString();

  TRACE_EVENT_BEGIN("sharing", "Sharing.SendMessage", perfetto::Track(trace_id),
                    "message_type", SharingMessageTypeToString(message_type));

  SentMessageMetadata metadata(std::move(callback), base::TimeTicks::Now(),
                               message_type, device.platform(), trace_id,
                               device.pulse_interval());
  metadata.channel_type = SharingChannelType::kIosPush;
  auto [it, inserted] =
      message_metadata_.insert_or_assign(message_guid, std::move(metadata));
  DCHECK(inserted);

  if (!sync_service_ || IsSyncDisabledForSharing(sync_service_)) {
    InvokeSendMessageCallback(message_guid,
                              SharingSendMessageResult::kInternalError,
                              /*response=*/nullptr);
    return base::NullCallback();
  }

  if (message_type == sharing_message::SEND_TAB_TO_SELF_PUSH_NOTIFICATION &&
      sync_service_->GetUserSettings()->IsUsingExplicitPassphrase()) {
    InvokeSendMessageCallback(message_guid,
                              SharingSendMessageResult::kInternalError,
                              /*response=*/nullptr);
    return base::NullCallback();
  }

  const syncer::DeviceInfo* local_device_info =
      local_device_info_provider_->GetLocalDeviceInfo();
  if (!local_device_info &&
      !base::FeatureList::IsEnabled(
          kSharingPostponeSendingUntilLocalDeviceInfoReady)) {
    InvokeSendMessageCallback(message_guid,
                              SharingSendMessageResult::kInternalError,
                              /*response=*/nullptr);
    return base::NullCallback();
  }

  // Start the timeout timer immediately so `kSharingMessageTTL` bounds how long
  // the iOS push message waits for `local_device_info_provider_`,
  // `sync_service_`, or commit completion.
  task_runner_->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&SharingMessageSender::OnMessageTimeout,
                     weak_ptr_factory_.GetWeakPtr(), message_guid),
      kSharingMessageTTL);

  SendOrQueueMessage(PendingOutgoingMessage::CreatePendingIosPushMessage(
                         message_guid, std::move(message), device),
                     local_device_info);

  return base::BindOnce(&SharingMessageSender::InvokeSendMessageCallback,
                        weak_ptr_factory_.GetWeakPtr(), message_guid,
                        SharingSendMessageResult::kCancelled, nullptr);
}

base::OnceClosure SharingMessageSender::SendMessageToServerTarget(
    const components_sharing_message::ServerChannelConfiguration&
        server_channel,
    base::TimeDelta response_timeout,
    components_sharing_message::SharingMessage message,
    ResponseCallback callback) {
  return SendMessageToTarget(response_timeout, std::move(message),
                             server_channel, std::move(callback));
}

void SharingMessageSender::SendAckMessageToFcmTarget(
    const components_sharing_message::FCMChannelConfiguration& fcm_channel,
    std::string original_message_id,
    std::unique_ptr<components_sharing_message::ResponseMessage> response,
    SendAckCallback callback) {
  SendAckMessageToTarget(fcm_channel, std::move(original_message_id),
                         std::move(response), std::move(callback));
}

void SharingMessageSender::SendAckMessageToServerTarget(
    const components_sharing_message::ServerChannelConfiguration&
        server_channel,
    std::string original_message_id,
    std::unique_ptr<components_sharing_message::ResponseMessage> response,
    SendAckCallback callback) {
  SendAckMessageToTarget(server_channel, std::move(original_message_id),
                         std::move(response), std::move(callback));
}

void SharingMessageSender::OnMessageSent(
    const std::string& message_guid,
    sharing_message::MessageType message_type,
    SharingSendMessageResult result,
    std::optional<std::string> message_id,
    SharingChannelType channel_type) {
  auto metadata_iter = message_metadata_.find(message_guid);
  DCHECK(metadata_iter != message_metadata_.end());
  TRACE_EVENT_END("sharing", /* Sharing.DoSendMessage */
                  perfetto::Track(metadata_iter->second.trace_id), "result",
                  SharingSendMessageResultToString(result));
  metadata_iter->second.channel_type = channel_type;
  // For unsuccessful responses or for messages that don't expect an Ack
  // response, record the result here.
  if (result != SharingSendMessageResult::kSuccessful ||
      !MessageTypeExpectsAck(message_type)) {
    InvokeSendMessageCallback(message_guid, result,
                              /*response=*/nullptr);
    return;
  }

  metadata_iter->second.is_waiting_for_ack = true;

  // Got a new message id, store it for later.
  message_guids_.emplace(*message_id, message_guid);

  // Check if we got the ack while waiting for the FCM response.
  auto cached_iter = cached_ack_response_messages_.find(*message_id);
  if (cached_iter != cached_ack_response_messages_.end()) {
    OnAckReceived(*message_id, std::move(cached_iter->second));
    cached_ack_response_messages_.erase(cached_iter);
  }
}

void SharingMessageSender::OnAckReceived(
    const std::string& message_id,
    std::unique_ptr<components_sharing_message::ResponseMessage> response) {
  TRACE_EVENT0("sharing", "SharingMessageSender::OnAckReceived");
  auto guid_iter = message_guids_.find(message_id);
  if (guid_iter == message_guids_.end()) {
    // We don't have the guid yet, store the response until we receive it.
    cached_ack_response_messages_.emplace(message_id, std::move(response));
    return;
  }

  std::string message_guid = std::move(guid_iter->second);
  message_guids_.erase(guid_iter);

  auto metadata_iter = message_metadata_.find(message_guid);
  DCHECK(metadata_iter != message_metadata_.end());

  InvokeSendMessageCallback(message_guid, SharingSendMessageResult::kSuccessful,
                            std::move(response));

  message_metadata_.erase(metadata_iter);
}

void SharingMessageSender::FailPendingMessages() {
  local_device_info_ready_subscription_ = {};
  std::vector<std::unique_ptr<PendingOutgoingMessage>> pending_messages =
      std::exchange(pending_outgoing_messages_, {});
  for (std::unique_ptr<PendingOutgoingMessage>& pending_message :
       pending_messages) {
    if (pending_message->IsAckMessage()) {
      pending_message->TakeAckCallback().Run(
          SharingSendMessageResult::kInternalError);
    } else {
      InvokeSendMessageCallback(pending_message->message_guid(),
                                SharingSendMessageResult::kInternalError,
                                /*response=*/nullptr);
    }
  }
}

void SharingMessageSender::OnStateChanged(syncer::SyncService* sync_service) {
  MaybeSendPendingMessages();
}

void SharingMessageSender::OnSyncShutdown(syncer::SyncService* sync_service) {
  sync_service_observation_.Reset();
  sync_service_ = nullptr;
  FailPendingMessages();
}

SharingChannelSender* SharingMessageSender::GetChannelSenderForTesting() const {
  return channel_sender_.get();
}

void SharingMessageSender::InvokeSendMessageCallback(
    const std::string& message_guid,
    SharingSendMessageResult result,
    std::unique_ptr<components_sharing_message::ResponseMessage> response) {
  auto iter = message_metadata_.find(message_guid);
  if (iter == message_metadata_.end() || !iter->second.callback) {
    return;
  }

  SentMessageMetadata& metadata = iter->second;

  std::move(metadata.callback).Run(result, std::move(response));

  LogSendSharingMessageResult(metadata.type, metadata.receiver_device_platform,
                              metadata.channel_type,
                              metadata.receiver_pulse_interval, result);
  TRACE_EVENT_END(
      "sharing",
      /* SharingMessageSender.SendMessage */ perfetto::Track(metadata.trace_id),
      "result", SharingSendMessageResultToString(result));
}

void SharingMessageSender::OnMessageTimeout(const std::string& message_guid) {
  std::map<std::string, SentMessageMetadata>::iterator iter =
      message_metadata_.find(message_guid);
  if (iter == message_metadata_.end() || !iter->second.callback) {
    return;
  }

  const SharingSendMessageResult result =
      iter->second.is_waiting_for_ack
          ? SharingSendMessageResult::kAckTimeout
          : SharingSendMessageResult::kCommitTimeout;
  InvokeSendMessageCallback(message_guid, result, /*response=*/nullptr);
}

base::OnceClosure SharingMessageSender::SendMessageToTarget(
    base::TimeDelta response_timeout,
    components_sharing_message::SharingMessage message,
    SendTarget target,
    ResponseCallback callback) {
  DCHECK(message.payload_case() !=
         components_sharing_message::SharingMessage::kAckMessage);

  const int trace_id = GenerateSharingTraceId();
  const sharing_message::MessageType message_type =
      SharingPayloadCaseToMessageType(message.payload_case());
  const std::string message_guid =
      base::Uuid::GenerateRandomV4().AsLowercaseString();

  TRACE_EVENT_BEGIN("sharing", "Sharing.SendMessage", perfetto::Track(trace_id),
                    "message_type", SharingMessageTypeToString(message_type));

  auto [it, inserted] = message_metadata_.insert_or_assign(
      message_guid, CreateSentMessageMetadata(std::move(callback), message_type,
                                              trace_id, target));
  DCHECK(inserted);

  // Fail immediately if Sync has shut down or is disabled/paused (e.g. a caller
  // sends after sign-out or an incoming FCM message triggers a reply while Sync
  // is unavailable) instead of queueing a message that cannot be delivered.
  if (!sync_service_ || IsSyncDisabledForSharing(sync_service_)) {
    InvokeSendMessageCallback(message_guid,
                              SharingSendMessageResult::kInternalError,
                              /*response=*/nullptr);
    return base::NullCallback();
  }

  const syncer::DeviceInfo* local_device_info =
      local_device_info_provider_->GetLocalDeviceInfo();
  if (!local_device_info &&
      !base::FeatureList::IsEnabled(
          kSharingPostponeSendingUntilLocalDeviceInfoReady)) {
    InvokeSendMessageCallback(message_guid,
                              SharingSendMessageResult::kInternalError,
                              /*response=*/nullptr);
    return base::NullCallback();
  }

  // Start the timeout timer immediately so `response_timeout` bounds the
  // caller's total wait time, including any time spent waiting for
  // `local_device_info_provider_` or `sync_service_` to initialize.
  task_runner_->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&SharingMessageSender::OnMessageTimeout,
                     weak_ptr_factory_.GetWeakPtr(), message_guid),
      response_timeout);

  SendOrQueueMessage(PendingOutgoingMessage::CreatePendingMessage(
                         message_guid, response_timeout, std::move(message),
                         std::move(target)),
                     local_device_info);

  return base::BindOnce(&SharingMessageSender::InvokeSendMessageCallback,
                        weak_ptr_factory_.GetWeakPtr(), message_guid,
                        SharingSendMessageResult::kCancelled, nullptr);
}

void SharingMessageSender::SendAckMessageToTarget(
    SendTarget target,
    std::string original_message_id,
    std::unique_ptr<components_sharing_message::ResponseMessage> response,
    SendAckCallback callback) {
  // Fail immediately if Sync has shut down or is disabled/paused (e.g. an
  // incoming FCM message arrives while Sync is unavailable).
  if (!sync_service_ || IsSyncDisabledForSharing(sync_service_)) {
    std::move(callback).Run(SharingSendMessageResult::kInternalError);
    return;
  }

  SendOrQueueMessage(PendingOutgoingMessage::CreatePendingAckMessage(
                         CreateAckSharingMessage(std::move(original_message_id),
                                                 std::move(response)),
                         std::move(target), std::move(callback)),
                     /*local_device_info=*/nullptr);
}

void SharingMessageSender::SendOrQueueMessage(
    std::unique_ptr<PendingOutgoingMessage> pending_message,
    const syncer::DeviceInfo* local_device_info) {
  CHECK(pending_message);
  CHECK(sync_service_);
  CHECK(!IsSyncDisabledForSharing(sync_service_));

  // Ack messages do not require local `DeviceInfo` data and do not need to wait
  // for it.
  const bool waiting_for_local_device_info =
      !pending_message->IsAckMessage() && !local_device_info;
  const bool waiting_for_sync =
      !sync_service_->GetActiveDataTypes().Has(syncer::SHARING_MESSAGE);
  if (!waiting_for_local_device_info && !waiting_for_sync) {
    DoSendMessage(std::move(pending_message), local_device_info);
    return;
  }

  pending_outgoing_messages_.push_back(std::move(pending_message));
  if (waiting_for_local_device_info && !local_device_info_ready_subscription_) {
    local_device_info_ready_subscription_ =
        local_device_info_provider_->RegisterOnInitializedCallback(
            base::BindRepeating(
                &SharingMessageSender::OnLocalDeviceInfoInitialized,
                weak_ptr_factory_.GetWeakPtr()));
  }
  if (waiting_for_sync) {
    MaybeRunStartSyncFlare();
  }
}

void SharingMessageSender::DoSendMessage(
    std::unique_ptr<PendingOutgoingMessage> pending_message,
    const syncer::DeviceInfo* local_device_info) {
  CHECK(pending_message);

  if (pending_message->IsAckMessage()) {
    DoSendAckMessage(std::move(pending_message));
    return;
  }

  CHECK(local_device_info);

  auto metadata_iter = message_metadata_.find(pending_message->message_guid());
  if (metadata_iter == message_metadata_.end() ||
      !metadata_iter->second.callback) {
    // The message was already cancelled or timed out while queued.
    return;
  }

  if (pending_message->IsIosPushMessage()) {
    DoSendIosPushMessage(std::move(pending_message), *local_device_info,
                         metadata_iter->second);
    return;
  }

  TRACE_EVENT_BEGIN("sharing", "Sharing.DoSendMessage",
                    perfetto::Track(metadata_iter->second.trace_id));

  const base::TimeDelta time_to_live = pending_message->time_to_live();
  const SendTarget target = pending_message->target();
  SharingChannelSender::SendMessageCallback on_sent = base::BindOnce(
      &SharingMessageSender::OnMessageSent, weak_ptr_factory_.GetWeakPtr(),
      pending_message->message_guid(), metadata_iter->second.type);
  components_sharing_message::SharingMessage message =
      PendingOutgoingMessage::TakeMessage(std::move(pending_message));
  message.set_sender_guid(local_device_info->guid());
  message.set_sender_device_name(
      syncer::GetDeviceDisplayName(local_device_info));

  SendMessageToChannel(*channel_sender_, target, time_to_live,
                       std::move(message), std::move(on_sent));
}

void SharingMessageSender::DoSendAckMessage(
    std::unique_ptr<PendingOutgoingMessage> pending_message) {
  CHECK(pending_message);
  CHECK(pending_message->IsAckMessage());

  const base::TimeDelta time_to_live = pending_message->time_to_live();
  const SendTarget target = pending_message->target();
  SharingChannelSender::SendMessageCallback on_sent =
      WrapSendAckCallback(pending_message->TakeAckCallback());
  SendMessageToChannel(
      *channel_sender_, target, time_to_live,
      PendingOutgoingMessage::TakeMessage(std::move(pending_message)),
      std::move(on_sent));
}

void SharingMessageSender::DoSendIosPushMessage(
    std::unique_ptr<PendingOutgoingMessage> pending_message,
    const syncer::DeviceInfo& local_device_info,
    const SentMessageMetadata& metadata) {
  CHECK(pending_message);
  CHECK(pending_message->IsIosPushMessage());

  if (metadata.type == sharing_message::SEND_TAB_TO_SELF_PUSH_NOTIFICATION) {
    CHECK(sync_service_);
    if (sync_service_->GetUserSettings()->IsUsingExplicitPassphrase()) {
      // Re-check explicit passphrase now that Sync is active, since
      // `IsUsingExplicitPassphrase()` returns false while passphrase state is
      // still unknown during Sync startup.
      InvokeSendMessageCallback(pending_message->message_guid(),
                                SharingSendMessageResult::kInternalError,
                                /*response=*/nullptr);
      return;
    }
  }

  TRACE_EVENT_BEGIN("sharing", "Sharing.DoSendMessage",
                    perfetto::Track(metadata.trace_id));

  const SharingTargetDeviceInfo target_device =
      std::get<SharingTargetDeviceInfo>(pending_message->target());
  SharingChannelSender::SendMessageCallback on_sent = base::BindOnce(
      &SharingMessageSender::OnMessageSent, weak_ptr_factory_.GetWeakPtr(),
      pending_message->message_guid(), metadata.type);
  sync_pb::UnencryptedSharingMessage message =
      PendingOutgoingMessage::TakeIosPushMessage(std::move(pending_message));
  message.set_sender_guid(local_device_info.guid());
  message.set_sender_device_name(
      syncer::GetDeviceDisplayName(&local_device_info));
  channel_sender_->SendIosPushMessageToDevice(target_device, std::move(message),
                                              std::move(on_sent));
}

void SharingMessageSender::OnLocalDeviceInfoInitialized() {
  CHECK(local_device_info_provider_->GetLocalDeviceInfo());
  local_device_info_ready_subscription_ = {};
  MaybeSendPendingMessages();
}

void SharingMessageSender::MaybeSendPendingMessages() {
  if (pending_outgoing_messages_.empty()) {
    return;
  }

  if (!sync_service_ || IsSyncDisabledForSharing(sync_service_)) {
    FailPendingMessages();
    return;
  }

  if (!sync_service_->GetActiveDataTypes().Has(syncer::SHARING_MESSAGE)) {
    return;
  }

  const syncer::DeviceInfo* local_device_info =
      local_device_info_provider_->GetLocalDeviceInfo();
  if (local_device_info) {
    local_device_info_ready_subscription_ = {};
  }

  std::vector<std::unique_ptr<PendingOutgoingMessage>> pending_messages =
      std::exchange(pending_outgoing_messages_, {});
  for (std::unique_ptr<PendingOutgoingMessage>& pending_message :
       pending_messages) {
    // Non-ack messages need local `DeviceInfo` to populate sender metadata; ack
    // messages reply directly to the sender's channel and can be sent once Sync
    // is active.
    if (!pending_message->IsAckMessage() && !local_device_info) {
      pending_outgoing_messages_.push_back(std::move(pending_message));
      continue;
    }
    DoSendMessage(std::move(pending_message), local_device_info);
  }
}

void SharingMessageSender::MaybeRunStartSyncFlare() {
  if (start_sync_flare_) {
    start_sync_flare_.Run(syncer::SHARING_MESSAGE);
    start_sync_flare_.Reset();
  }
}

SharingMessageSender::SentMessageMetadata
SharingMessageSender::CreateSentMessageMetadata(
    ResponseCallback callback,
    sharing_message::MessageType message_type,
    int trace_id,
    const SendTarget& target) {
  struct TargetData {
    SharingDevicePlatform receiver_device_platform;
    base::TimeDelta receiver_pulse_interval;
  };

  TargetData target_data = std::visit(
      absl::Overload{
          [](const SharingTargetDeviceInfo& device) -> TargetData {
            return {device.platform(), device.pulse_interval()};
          },
          [](const components_sharing_message::FCMChannelConfiguration&)
              -> TargetData {
            // `FCMChannelConfiguration` targets are only used for ack messages,
            // which do not record `SentMessageMetadata`.
            NOTREACHED();
          },
          [](const components_sharing_message::ServerChannelConfiguration&
                 server_channel) -> TargetData {
            return {SharingDevicePlatform::kServer, base::TimeDelta()};
          }},
      target);

  return SentMessageMetadata(std::move(callback), base::TimeTicks::Now(),
                             message_type, target_data.receiver_device_platform,
                             trace_id, target_data.receiver_pulse_interval);
}

SharingMessageSender::SentMessageMetadata::SentMessageMetadata(
    ResponseCallback callback,
    base::TimeTicks timestamp,
    sharing_message::MessageType type,
    SharingDevicePlatform receiver_device_platform,
    int trace_id,
    base::TimeDelta receiver_pulse_interval)
    : callback(std::move(callback)),
      timestamp(timestamp),
      type(type),
      receiver_device_platform(receiver_device_platform),
      trace_id(trace_id),
      receiver_pulse_interval(receiver_pulse_interval) {}

SharingMessageSender::SentMessageMetadata::SentMessageMetadata(
    SentMessageMetadata&& other) = default;

SharingMessageSender::SentMessageMetadata&
SharingMessageSender::SentMessageMetadata::operator=(
    SentMessageMetadata&& other) = default;

SharingMessageSender::SentMessageMetadata::~SentMessageMetadata() = default;
