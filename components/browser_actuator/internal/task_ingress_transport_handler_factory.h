// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_BROWSER_ACTUATOR_INTERNAL_TASK_INGRESS_TRANSPORT_HANDLER_FACTORY_H_
#define COMPONENTS_BROWSER_ACTUATOR_INTERNAL_TASK_INGRESS_TRANSPORT_HANDLER_FACTORY_H_

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "components/stream_transport/public/buildflags.h"
#include "components/stream_transport/public/common.h"
#include "components/stream_transport/public/transport_handler_factory.h"

#if BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)
#include <optional>

#include "base/values.h"
#endif  // BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)

namespace browser_actuator {

class TaskIngressEventDelegate;

// Routes downstream `PayloadType::kTaskIngress` sessions to their corresponding
// `TaskIngressEventDelegate` (`BrowserActuatorTaskClientImpl`). Owned by the
// profile's task client factory bound into `AgentBrowserServiceImpl`.
//
// All methods must be called on the sequence that created this instance.
class TaskIngressTransportHandlerFactory
    : public stream_transport::TransportHandlerFactory {
 public:
  TaskIngressTransportHandlerFactory();
  TaskIngressTransportHandlerFactory(
      const TaskIngressTransportHandlerFactory&) = delete;
  TaskIngressTransportHandlerFactory& operator=(
      const TaskIngressTransportHandlerFactory&) = delete;
  ~TaskIngressTransportHandlerFactory() override;

  // stream_transport::TransportHandlerFactory:
  stream_transport::FactoryId GetFactoryId() const override;
  std::vector<stream_transport::PayloadType> GetSupportedPayloadTypes()
      const override;
  std::unique_ptr<stream_transport::TransportHandler> OnNewSession(
      stream_transport::TransportSession* session) override;
#if BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)
  std::optional<base::DictValue> DecodePayloadForDiagnostics(
      stream_transport::PayloadType payload_type,
      stream_transport::MessageDirection direction,
      std::string_view type_url,
      std::string_view serialized_payload) const override;
#endif  // BUILDFLAG(ENABLE_STREAM_TRANSPORT_PAYLOAD_DECODING)

  // Binds `session_id` to `client` prior to initiating or accepting a session.
  void RegisterSessionClient(std::string_view session_id,
                             base::WeakPtr<TaskIngressEventDelegate> client);

  // Removes the session binding when a task finishes, cancels, or fails.
  void UnregisterSessionClient(std::string_view session_id);

  // Tracks live clients so `DetachAllClients()` can notify them on shutdown.
  void TrackClient(base::WeakPtr<TaskIngressEventDelegate> client);

  // Detaches all tracked clients during profile service shutdown.
  void DetachAllClients();

  base::WeakPtr<TaskIngressTransportHandlerFactory> GetWeakPtr();

 private:
  SEQUENCE_CHECKER(sequence_checker_);

  base::flat_map<std::string, base::WeakPtr<TaskIngressEventDelegate>>
      session_clients_ GUARDED_BY_CONTEXT(sequence_checker_);
  std::vector<base::WeakPtr<TaskIngressEventDelegate>> tracked_clients_
      GUARDED_BY_CONTEXT(sequence_checker_);

  base::WeakPtrFactory<TaskIngressTransportHandlerFactory> weak_ptr_factory_{
      this};
};

}  // namespace browser_actuator

#endif  // COMPONENTS_BROWSER_ACTUATOR_INTERNAL_TASK_INGRESS_TRANSPORT_HANDLER_FACTORY_H_
