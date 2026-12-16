// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/chrome_actuation_transport_handler_factory.h"

#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "chrome/browser/actor/actor_enterprise_policy_checker.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actuation_flow_logger.h"
#include "chrome/browser/actor/transport/actor_keyed_service_adapter.h"
#include "chrome/browser/actor/transport/tab_context_item_uploader.h"
#include "chrome/browser/actor/transport/yield_screenshot_capturer.h"
#include "chrome/browser/browser_actuator/browser_actuator_log_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sync/tab_context_sync_service_factory.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/transport/actuation_transport_handler.h"
#include "components/browser_actuator/public/browser_actuator_log_service.h"
#include "components/stream_transport/public/buildflags.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/transport_session.h"

#if BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)
#include <optional>
#include <string_view>
#include <type_traits>

#include "base/values.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/actor/transport/proto/actuation_transport.to_value.h"
#endif  // BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)

namespace actor {
#if BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)
namespace {

// TODO(crbug.com/590586946): Remove once `credit_card_opaque_token` is
// annotated with `[debug_redact = true]` in `actions_data.proto`.
void RedactSensitiveActuationFields(base::DictValue& dict) {
  base::ListValue* actions =
      dict.FindListByDottedPath("perform_actions.actions");
  if (!actions) {
    return;
  }
  for (base::Value& action_val : *actions) {
    base::DictValue* action = action_val.GetIfDict();
    if (!action) {
      continue;
    }
    if (base::DictValue* form_filling =
            action->FindDict("attempt_form_filling");
        form_filling && form_filling->contains("credit_card_opaque_token")) {
      static constexpr char kRedactedValue[] = "<redacted>";
      form_filling->Set("credit_card_opaque_token", kRedactedValue);
    }
  }
}

template <typename ProtoType>
std::optional<base::DictValue> DecodeActuationProto(
    std::string_view type_url,
    std::string_view serialized_payload) {
  if (!stream_transport::MatchesTypeUrl(
          type_url, ProtoType::default_instance().GetTypeName())) {
    return std::nullopt;
  }
  ProtoType message;
  if (!message.ParseFromString(serialized_payload)) {
    return std::nullopt;
  }
  base::DictValue dict = proto::ToValue(message).TakeDict();
  if constexpr (std::is_same_v<ProtoType, proto::ServerToBrowserPayload>) {
    RedactSensitiveActuationFields(dict);
  }
  return dict;
}

}  // namespace
#endif  // BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)

ChromeActuationTransportHandlerFactory::ChromeActuationTransportHandlerFactory(
    ActorKeyedService* actor_keyed_service)
    : actor_keyed_service_(actor_keyed_service) {
  CHECK(actor_keyed_service_);
  enterprise_policy_checker_ = std::make_unique<ActorEnterprisePolicyChecker>(
      actor_keyed_service_->GetProfile());
}

ChromeActuationTransportHandlerFactory::
    ~ChromeActuationTransportHandlerFactory() = default;

stream_transport::FactoryId
ChromeActuationTransportHandlerFactory::GetFactoryId() const {
  return stream_transport::FactoryId::kActuation;
}

std::vector<stream_transport::PayloadType>
ChromeActuationTransportHandlerFactory::GetSupportedPayloadTypes() const {
  return {stream_transport::PayloadType::kActuation};
}

std::unique_ptr<stream_transport::TransportHandler>
ChromeActuationTransportHandlerFactory::OnNewSession(
    stream_transport::TransportSession* session) {
  CHECK(session);
  Profile* profile = actor_keyed_service_->GetProfile();
  std::unique_ptr<TabContextItemUploader> tab_context_item_uploader;
  if ((base::FeatureList::IsEnabled(kActorTransportCredentialSelectionYield) ||
       base::FeatureList::IsEnabled(kActorYieldScreenshotUpload)) &&
      TabContextItemUploader::IsFeatureEnabled()) {
    tab_context_item_uploader = std::make_unique<TabContextItemUploader>(
        TabContextSyncServiceFactory::GetForProfile(profile));
  }
  // Looks up the log service only when a session arrives, so that the log
  // service is not created for profiles that never open a session.
  ActuationFlowLogger::FlowSink flow_log_sink;
  if (profile) {
    if (browser_actuator::BrowserActuatorLogService* log_service =
            browser_actuator::BrowserActuatorLogServiceFactory::GetForProfile(
                profile)) {
      // `base::Unretained` is safe: `ActorKeyedServiceFactory` depends on
      // `BrowserActuatorLogServiceFactory`, and `ActorKeyedService::Shutdown()`
      // unregisters this factory, which destroys every handler it created,
      // before the log service shuts down.
      flow_log_sink = base::BindRepeating(
          &browser_actuator::BrowserActuatorLogService::RecordFlows,
          base::Unretained(log_service));
    }
  }
  return std::make_unique<ActuationTransportHandler>(
      session,
      std::make_unique<ActorKeyedServiceAdapter>(
          actor_keyed_service_, enterprise_policy_checker_.get(),
          std::string(session->GetSessionId()), std::move(flow_log_sink),
          std::move(tab_context_item_uploader)));
}

#if BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)
std::optional<base::DictValue>
ChromeActuationTransportHandlerFactory::DecodePayloadForDiagnostics(
    stream_transport::PayloadType payload_type,
    stream_transport::MessageDirection direction,
    std::string_view type_url,
    std::string_view serialized_payload) const {
  if (payload_type != stream_transport::PayloadType::kActuation) {
    return std::nullopt;
  }
  switch (direction) {
    case stream_transport::MessageDirection::kDownstream:
      return DecodeActuationProto<proto::ServerToBrowserPayload>(
          type_url, serialized_payload);
    case stream_transport::MessageDirection::kUpstream:
      return DecodeActuationProto<proto::BrowserToServerPayload>(
          type_url, serialized_payload);
  }
  return std::nullopt;
}
#endif  // BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)

}  // namespace actor
