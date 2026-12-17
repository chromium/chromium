// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/browser_actuator/internal/task_ingress_transport_handler_factory.h"

#include <algorithm>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_map.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "components/browser_actuator/internal/task_ingress_transport_handler.h"
#include "components/stream_transport/public/buildflags.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/transport_session.h"

#if BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)
#include <optional>

#include "base/notreached.h"
#include "base/values.h"
#include "components/browser_actuator/internal/proto/task_ingress.pb.h"
#include "components/browser_actuator/internal/proto/task_ingress.to_value.h"
#include "components/browser_actuator/public/proto/auto_password_change.pb.h"  // nogncheck
#include "components/browser_actuator/public/proto/auto_password_change.to_value.h"
#endif  // BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)

namespace browser_actuator {

TaskIngressTransportHandlerFactory::TaskIngressTransportHandlerFactory() =
    default;

TaskIngressTransportHandlerFactory::~TaskIngressTransportHandlerFactory() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DetachAllClients();
}

stream_transport::FactoryId TaskIngressTransportHandlerFactory::GetFactoryId()
    const {
  return stream_transport::FactoryId::kTaskIngress;
}

std::vector<stream_transport::PayloadType>
TaskIngressTransportHandlerFactory::GetSupportedPayloadTypes() const {
  return {stream_transport::PayloadType::kTaskIngress};
}

std::unique_ptr<stream_transport::TransportHandler>
TaskIngressTransportHandlerFactory::OnNewSession(
    stream_transport::TransportSession* session) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!session) {
    return nullptr;
  }

  auto it = session_clients_.find(session->GetSessionId());
  if (it == session_clients_.end()) {
    return nullptr;
  }

  base::WeakPtr<TaskIngressEventDelegate> client = it->second;
  if (!client) {
    session_clients_.erase(it);
    return nullptr;
  }

  return std::make_unique<TaskIngressTransportHandler>(session,
                                                       std::move(client));
}

#if BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)
std::optional<base::DictValue>
TaskIngressTransportHandlerFactory::DecodePayloadForDiagnostics(
    stream_transport::PayloadType payload_type,
    stream_transport::MessageDirection direction, std::string_view type_url,
    std::string_view serialized_payload) const {
  if (payload_type != stream_transport::PayloadType::kTaskIngress) {
    return std::nullopt;
  }

  switch (direction) {
    case stream_transport::MessageDirection::kDownstream: {
      TaskIngressDownstreamPayload payload;
      if (!stream_transport::MatchesTypeUrl(type_url, payload.GetTypeName()) ||
          !payload.ParseFromString(serialized_payload)) {
        return std::nullopt;
      }
      return ToValue(payload).TakeDict();
    }
    case stream_transport::MessageDirection::kUpstream: {
      TaskIngressUpstreamPayload payload;
      if (!stream_transport::MatchesTypeUrl(type_url, payload.GetTypeName()) ||
          !payload.ParseFromString(serialized_payload)) {
        return std::nullopt;
      }
      base::DictValue dict = ToValue(payload).TakeDict();
      if (payload.has_start_task() &&
          payload.start_task().has_feature_payload() &&
          !payload.start_task().feature_payload().value().empty()) {
        const auto& feature_payload = payload.start_task().feature_payload();
        AutoPasswordChangeTaskPayload apc_payload;
        const bool is_apc =
            feature_payload.type_url().empty()
                ? payload.start_task().use_case() ==
                      TASK_USE_CASE_AUTO_PASSWORD_CHANGE
                : stream_transport::MatchesTypeUrl(feature_payload.type_url(),
                                                   apc_payload.GetTypeName());
        if (is_apc && apc_payload.ParseFromString(feature_payload.value())) {
          if (base::DictValue* feature_payload_dict =
                  dict.FindDictByDottedPath("start_task.feature_payload")) {
            feature_payload_dict->Set("value", ToValue(apc_payload).TakeDict());
          }
        }
      }
      return dict;
    }
  }
  NOTREACHED();
}
#endif  // BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)

void TaskIngressTransportHandlerFactory::RegisterSessionClient(
    std::string_view session_id,
    base::WeakPtr<TaskIngressEventDelegate> client) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!session_id.empty());
  if (!client) {
    return;
  }
  base::EraseIf(session_clients_, [](const auto& p) { return !p.second; });
  session_clients_.insert_or_assign(std::string(session_id), std::move(client));
}

void TaskIngressTransportHandlerFactory::UnregisterSessionClient(
    std::string_view session_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  session_clients_.erase(session_id);
}

void TaskIngressTransportHandlerFactory::TrackClient(
    base::WeakPtr<TaskIngressEventDelegate> client) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!client) {
    return;
  }
  std::erase_if(tracked_clients_, [](const auto& ptr) { return !ptr; });
  if (std::ranges::contains(tracked_clients_, client.get(),
                            &base::WeakPtr<TaskIngressEventDelegate>::get)) {
    return;
  }
  tracked_clients_.push_back(std::move(client));
}

void TaskIngressTransportHandlerFactory::DetachAllClients() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  weak_ptr_factory_.InvalidateWeakPtrs();
  session_clients_.clear();
  std::vector<base::WeakPtr<TaskIngressEventDelegate>> clients =
      std::exchange(tracked_clients_, {});
  for (auto& client : clients) {
    if (client) {
      client->DetachForShutdown();
    }
  }
}

base::WeakPtr<TaskIngressTransportHandlerFactory>
TaskIngressTransportHandlerFactory::GetWeakPtr() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return weak_ptr_factory_.GetWeakPtr();
}

}  // namespace browser_actuator
