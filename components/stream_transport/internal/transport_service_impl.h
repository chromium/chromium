// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_STREAM_TRANSPORT_INTERNAL_TRANSPORT_SERVICE_IMPL_H_
#define COMPONENTS_STREAM_TRANSPORT_INTERNAL_TRANSPORT_SERVICE_IMPL_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/memory/scoped_refptr.h"
#include "base/scoped_observation.h"
#include "base/sequence_checker.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/stream_transport/public/transport_service.h"
#include "url/gurl.h"

namespace network {
class SharedURLLoaderFactory;
}  // namespace network

namespace google::protobuf {
class MessageLite;
}  // namespace google::protobuf

namespace stream_transport {

class ClientSessionStartRecorder;
class ClientSessionStarter;
class SessionStreamRecorderFactory;
class TransportChannelImpl;

class TransportServiceImpl : public TransportService,
                             public signin::IdentityManager::Observer {
 public:
  // `identity_manager` must outlive this service; `TransportServiceFactory`
  // depends on `IdentityManagerFactory` to guarantee that.
  TransportServiceImpl(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      signin::IdentityManager* identity_manager,
      TransportServiceConfig config);
  ~TransportServiceImpl() override;

  TransportServiceImpl(const TransportServiceImpl&) = delete;
  TransportServiceImpl& operator=(const TransportServiceImpl&) = delete;

  // KeyedService:
  void Shutdown() override;

  // TransportService:
  TransportChannel* GetChannel() override;
  TransportSession* CreateSession(std::string_view session_id,
                                  InitIngressSource ingress_source) override;
  TransportSession* GetSession(std::string_view session_id) override;
  TransportSession* WakeSession(std::string_view session_id,
                                InitIngressSource ingress_source) override;
  void ReconnectSession(std::string_view session_id) override;
  TransportSession* StartClientSession(
      std::string_view session_id,
      PayloadType payload_type,
      const google::protobuf::MessageLite& message,
      StartClientSessionCallback callback) override;
  SessionStreamRecorderFactory* GetStreamRecorderFactory() override;
  ClientSessionStartRecorder* GetClientSessionStartRecorder() override;

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;

 private:
  std::optional<std::string> ValidateSessionAndEvictIdle(
      std::string_view session_id);
  bool HasReadyChannelAndAccount() const;
  void ResetForAccountChange();
  void TearDownChannel();

  SEQUENCE_CHECKER(sequence_checker_);

  // Declared before `channel_` on purpose. C++ destroys members in reverse
  // declaration order, so `channel_` -- and the session registry it owns, which
  // holds raw observer pointers to `session_stream_recorder_factory_` and
  // `client_session_start_recorder_` -- is torn down first.
  std::unique_ptr<SessionStreamRecorderFactory>
      session_stream_recorder_factory_;
  std::unique_ptr<ClientSessionStartRecorder> client_session_start_recorder_;

  std::unique_ptr<TransportChannelImpl> channel_;
  std::unique_ptr<ClientSessionStarter> client_session_starter_;

  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
};

}  // namespace stream_transport

#endif  // COMPONENTS_STREAM_TRANSPORT_INTERNAL_TRANSPORT_SERVICE_IMPL_H_
