// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/stream_transport/internal/transport_service_impl.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/types/expected.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/base/oauth_consumer_id.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/primary_account_change_event.h"
#include "components/stream_transport/internal/client_session_start_recorder.h"
#include "components/stream_transport/internal/client_session_starter.h"
#include "components/stream_transport/internal/features.h"
#include "components/stream_transport/internal/proto/transport_messages.pb.h"
#include "components/stream_transport/internal/session_id_util.h"
#include "components/stream_transport/internal/session_stream_recorder.h"
#include "components/stream_transport/internal/transport_channel_impl.h"
#include "components/stream_transport/internal/transport_session_impl.h"
#include "components/stream_transport/internal/transport_session_registry_impl.h"
#include "components/stream_transport/internal/upstream_message_client/upstream_message_client.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/proto_stream/message_stream_client.h"
#include "components/stream_transport/public/proto_stream/oauth_stream_connection_delegate.h"
#include "components/stream_transport/public/proto_stream/stream_client.h"
#include "components/stream_transport/public/proto_stream/stream_connection_delegate.h"
#include "components/stream_transport/public/transport_session.h"
#include "components/stream_transport/public/transport_session_registry.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "url/gurl.h"

namespace stream_transport {

namespace {

net::NetworkTrafficAnnotationTag GetTrafficAnnotation() {
  return net::DefineNetworkTrafficAnnotation("browser_actuator_transport", R"(
    semantics {
      sender: "Browser Actuator Service"
      description:
        "Transfers browser agent commands, execution results, page state, "
        "and screenshots between Chrome and Google servers. This allows "
        "Chrome to receive and execute automated browsing actions requested "
        "by the user, and report execution status, annotated page context, "
        "and tab state back to the servers."
      trigger:
        "Triggered when a signed-in user initiates an automated task or "
        "workflow from the Gemini App or assistant surface that delegates "
        "actions to Chrome on their device, after an explicit device opt-in "
        "dialog for the first query."
      data:
        "OAuth2 authentication token, current webpage URLs, annotated page "
        "context (DOM elements and text), screenshots of the tab, and "
        "action execution results or status."
      destination: GOOGLE_OWNED_SERVICE
      api_service_name: "autobrowse.pa.googleapis.com"
      internal {
        contacts {
          email: "chrome-agents-team@google.com"
        }
      }
      user_data {
        type: ACCESS_TOKEN
        type: SENSITIVE_URL
        type: USER_CONTENT
        type: WEB_CONTENT
        type: IMAGE
      }
      last_reviewed: "2026-08-25"
    }
    policy {
      cookies_allowed: NO
      setting:
        "Feature not launched and disabled by default. "
        "TODO(crbug.com/552478160) to create an explicit setting to toggle the "
        "browser actuator service"
      chrome_policy {
        # TODO(crbug.com/552478160): Add a feature-specific enterprise policy
        # once implemented.
        GenAiDefaultSettings {
          GenAiDefaultSettings: 2
        }
        GeminiSettings {
          GeminiSettings: 1
        }
      }
    })");
}

std::unique_ptr<MessageStreamClient> CreateStreamClient(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    signin::IdentityManager* identity_manager, GURL endpoint,
    std::unique_ptr<StreamConnectionDelegate> resume_delegate) {
  ProtoStreamClientConfig stream_config;
  stream_config.base_reconnection_time = kProtoStreamBaseReconnectionTime.Get();
  stream_config.max_reconnection_time = kProtoStreamMaxReconnectionTime.Get();
  stream_config.stall_timeout = kProtoStreamStallTimeout.Get();
  return CreateProtoStreamClient(
      std::move(url_loader_factory), std::move(endpoint),
      CreateOAuthStreamConnectionDelegate(
          std::move(resume_delegate), identity_manager,
          signin::OAuthConsumerId::kBrowserActuator,
          "StreamTransport.OAuth.TokenFetchLatency"),
      GetTrafficAnnotation(), stream_config);
}

}  // namespace

TransportServiceImpl::TransportServiceImpl(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    signin::IdentityManager* identity_manager, TransportServiceConfig config) {
  if (base::FeatureList::IsEnabled(kBrowserActuatorChannelEnabled)) {
    channel_ = std::make_unique<TransportChannelImpl>(
        std::make_unique<UpstreamMessageClient>(
            url_loader_factory, identity_manager,
            std::move(config.send_session_message_endpoint),
            GetTrafficAnnotation()),
        // Safe because `TransportServiceFactory` depends on
        // `IdentityManagerFactory`, so `identity_manager` outlives `channel_`.
        base::BindOnce(&CreateStreamClient, url_loader_factory,
                       base::Unretained(identity_manager),
                       std::move(config.watch_sessions_endpoint)));
    client_session_starter_ = std::make_unique<ClientSessionStarter>(
        channel_.get(), identity_manager);
  }

  // The internals page is the only consumer of the recorded session history,
  // so the embedder only asks for recording while that page is enabled. This
  // keeps the memory cost at zero for regular users.
  if (config.record_sessions) {
    const TransportHandlerFactoryRegistry* handler_registry =
        channel_ ? channel_->GetHandlerFactoryRegistry() : nullptr;
    session_stream_recorder_factory_ =
        std::make_unique<SessionStreamRecorderFactory>(handler_registry);
    client_session_start_recorder_ =
        std::make_unique<ClientSessionStartRecorder>(handler_registry);
  }

  // The channel is only created when the channel feature is on. When it is off
  // the recorders are still owned here, but there is nothing to observe.
  // The recorders observe the session registry and channel so stream sessions
  // and pre-graduation client-initiated starts are recorded independently.
  if (channel_) {
    TransportSessionRegistry* registry = channel_->GetSessionRegistry();
    if (session_stream_recorder_factory_) {
      if (registry) {
        registry->AddObserver(session_stream_recorder_factory_.get());
      }
      channel_->AddObserver(session_stream_recorder_factory_.get());
    }
    if (client_session_start_recorder_) {
      if (registry) {
        registry->AddObserver(client_session_start_recorder_.get());
      }
      channel_->AddObserver(client_session_start_recorder_.get());
    }
  }

  if (identity_manager) {
    identity_manager_observation_.Observe(identity_manager);
  }
}

TransportServiceImpl::~TransportServiceImpl() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Shutdown();
}

void TransportServiceImpl::Shutdown() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  identity_manager_observation_.Reset();
  TearDownChannel();
  if (session_stream_recorder_factory_) {
    session_stream_recorder_factory_->Clear();
  }
  if (client_session_start_recorder_) {
    client_session_start_recorder_->Clear();
  }
}

void TransportServiceImpl::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (event_details.GetEventTypeFor(signin::ConsentLevel::kSignin) ==
      signin::PrimaryAccountChangeEvent::Type::kCleared) {
    ResetForAccountChange();
  }
}

void TransportServiceImpl::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  Shutdown();
}

void TransportServiceImpl::ResetForAccountChange() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (client_session_starter_) {
    client_session_starter_->AbortPendingStartsForAccountChange();
  }
  if (channel_) {
    channel_->ResetForAccountChange();
  }
  if (session_stream_recorder_factory_) {
    session_stream_recorder_factory_->Clear();
  }
  if (client_session_start_recorder_) {
    client_session_start_recorder_->Clear();
  }
}

void TransportServiceImpl::TearDownChannel() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (client_session_starter_) {
    auto starter = std::move(client_session_starter_);
    starter->Clear();
  }
  if (!channel_) {
    return;
  }
  // Stop observing before anything is destroyed. The registry and channel
  // store raw pointers and do not own the recorders, and the recorders hold
  // non-owning pointers to the channel's handler factory registry. Note:
  // `channel_` is created once in the constructor; if it is ever recreated
  // after teardown, the recorders must be updated with the new handler factory
  // registry.
  TransportSessionRegistry* registry = channel_->GetSessionRegistry();
  if (session_stream_recorder_factory_) {
    session_stream_recorder_factory_->SetHandlerFactoryRegistry(nullptr);
    if (registry) {
      registry->RemoveObserver(session_stream_recorder_factory_.get());
    }
    channel_->RemoveObserver(session_stream_recorder_factory_.get());
  }
  if (client_session_start_recorder_) {
    client_session_start_recorder_->SetHandlerFactoryRegistry(nullptr);
    if (registry) {
      registry->RemoveObserver(client_session_start_recorder_.get());
    }
    channel_->RemoveObserver(client_session_start_recorder_.get());
  }
  channel_.reset();
}

TransportChannel* TransportServiceImpl::GetChannel() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return channel_.get();
}

SessionStreamRecorderFactory* TransportServiceImpl::GetStreamRecorderFactory() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return session_stream_recorder_factory_.get();
}

ClientSessionStartRecorder*
TransportServiceImpl::GetClientSessionStartRecorder() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return client_session_start_recorder_.get();
}

TransportSession* TransportServiceImpl::CreateSession(
    std::string_view session_id, InitIngressSource ingress_source) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  TransportChannel* channel = GetChannel();
  if (channel && channel->GetSessionRegistry()) {
    return channel->GetSessionRegistry()->CreateSession(session_id,
                                                        ingress_source);
  }
  return nullptr;
}

TransportSession* TransportServiceImpl::GetSession(
    std::string_view session_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  TransportChannel* channel = GetChannel();
  if (channel && channel->GetSessionRegistry()) {
    return channel->GetSessionRegistry()->GetSession(session_id);
  }
  return nullptr;
}

std::optional<std::string> TransportServiceImpl::ValidateSessionAndEvictIdle(
    std::string_view session_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!IsValidSessionId(session_id)) {
    DLOG(WARNING) << "Rejecting session operation with invalid session_id "
                     "(length="
                  << session_id.size() << ", expected UTF-8 of length [1, "
                  << kMaxSessionIdLength << "])";
    return std::nullopt;
  }
  // Copy `session_id` before `EvictIdleSessions()` so callers aliasing an
  // existing `TransportSession::GetSessionId()` view stay valid across
  // eviction.
  std::string owned_session_id(session_id);
  if (!HasReadyChannelAndAccount()) {
    return std::nullopt;
  }
  channel_->session_registry()->EvictIdleSessions();
  if (!HasReadyChannelAndAccount()) {
    return std::nullopt;
  }
  return owned_session_id;
}

bool TransportServiceImpl::HasReadyChannelAndAccount() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!channel_) {
    return false;
  }
  const signin::IdentityManager* identity_manager =
      identity_manager_observation_.GetSource();
  return identity_manager &&
         identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin);
}

TransportSession* TransportServiceImpl::WakeSession(
    std::string_view session_id,
    InitIngressSource ingress_source) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_NE(ingress_source, InitIngressSource::kLocalChromeIngest);
  std::optional<std::string> maybe_session_id =
      ValidateSessionAndEvictIdle(session_id);
  if (!maybe_session_id) {
    return nullptr;
  }
  const std::string& owned_session_id = *maybe_session_id;
  auto is_session_registered =
      [this, &owned_session_id](const TransportSessionImpl* session) {
        return session && channel_ &&
               channel_->session_registry()->GetSessionImpl(owned_session_id) ==
                   session;
      };
  if (TransportSessionImpl* existing_session =
          channel_->session_registry()->GetSessionImpl(owned_session_id)) {
    return existing_session;
  }
  TransportSessionImpl* session = channel_->session_registry()->CreateSession(
      owned_session_id, ingress_source);
  if (!is_session_registered(session)) {
    return nullptr;
  }
  base::WeakPtr<TransportSessionImpl> weak_session = session->GetWeakPtr();
  browser_actuator::ControlCommand command;
  command.mutable_start_session();
  weak_session->OnWakeMessage(PayloadType::kControl,
                              command.SerializeAsString());
  return is_session_registered(weak_session.get()) ? weak_session.get()
                                                   : nullptr;
}

void TransportServiceImpl::ReconnectSession(std::string_view session_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<std::string> maybe_session_id =
      ValidateSessionAndEvictIdle(session_id);
  if (!maybe_session_id) {
    return;
  }
  const std::string& owned_session_id = *maybe_session_id;
  if (TransportSessionImpl* existing_session =
          channel_->session_registry()->GetSessionImpl(owned_session_id)) {
    base::WeakPtr<TransportSessionImpl> weak_session =
        existing_session->GetWeakPtr();
    weak_session->OnReconnectWake();
    if (weak_session && HasReadyChannelAndAccount() &&
        channel_->session_registry()->GetSessionImpl(owned_session_id) ==
            weak_session.get()) {
      channel_->ReconnectStream();
    }
    return;
  }
  browser_actuator::ControlCommand close_command;
  close_command.mutable_close_session();
  channel_->SendUnregisteredUpstreamMessage(
      owned_session_id, /*client_sequence_number=*/0, PayloadType::kControl,
      close_command);
}

TransportSession* TransportServiceImpl::StartClientSession(
    std::string_view session_id, PayloadType payload_type,
    const google::protobuf::MessageLite& message,
    StartClientSessionCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!client_session_starter_) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            std::move(callback),
            base::unexpected(StartClientSessionError::kChannelUnavailable)));
    return nullptr;
  }
  return client_session_starter_->StartClientSession(
      session_id, payload_type, message, std::move(callback));
}

}  // namespace stream_transport
