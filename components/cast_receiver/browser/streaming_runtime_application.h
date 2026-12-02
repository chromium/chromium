// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CAST_RECEIVER_BROWSER_STREAMING_RUNTIME_APPLICATION_H_
#define COMPONENTS_CAST_RECEIVER_BROWSER_STREAMING_RUNTIME_APPLICATION_H_

#include <stdint.h>

#include <optional>
#include <string>

#include "base/memory/raw_ptr.h"
#include "components/cast_receiver/browser/public/application_config.h"
#include "components/cast_receiver/browser/runtime_application_base.h"
#include "components/cast_receiver/browser/streaming_input_capabilities_observer.h"
#include "components/cast_receiver/browser/streaming_receiver_channel.h"
#include "components/cast_receiver/browser/streaming_receiver_session_client.h"
#include "components/cast_receiver/proto/input_event.pb.h"
#include "net/base/net_errors.h"
#include "services/network/public/cpp/network_context_getter.h"
#include "ui/display/display_observer.h"

namespace cast_receiver {

class ApplicationClient;
class MessagePortService;
class StreamingInputObserver;
class StreamingReceiverChannel;

class StreamingRuntimeApplication final
    : public RuntimeApplicationBase,
      public StreamingReceiverSessionClient::Handler,
      public display::DisplayObserver {
 public:
  // |application_client| is expected to exist for the lifetime of this
  // instance.
  StreamingRuntimeApplication(std::string cast_session_id,
                              ApplicationConfig app_config,
                              ApplicationClient& application_client);
  ~StreamingRuntimeApplication() override;

  StreamingRuntimeApplication(StreamingRuntimeApplication& other) = delete;
  StreamingRuntimeApplication& operator=(StreamingRuntimeApplication& other) =
      delete;

 private:
  // RuntimeApplicationBase implementation:
  void Launch(StatusCallback callback) override;
  void StopApplication(EmbedderApplication::ApplicationStopReason stop_reason,
                       net::Error net_error_code) override;
  bool IsStreamingApplication() const override;

  // StreamingReceiverSessionClient::Handler implementation:
  void OnStreamingSessionStarted() override;
  void OnError() override;

  // display::DisplayObserver implementation:
  void OnDisplayMetricsChanged(const display::Display& display,
                               uint32_t changed_metrics) override;

  void OnBootstrapComplete(ExoBootstrapMessage request);
  void UpdateDisplayInfo();

  // Returns the network context used by |receiver_session_client_|.
  const network::NetworkContextGetter network_context_getter_;

  // Handles communication with other MessagePort endpoints.
  std::unique_ptr<MessagePortService> message_port_service_;

  // Object responsible for maintaining the lifetime of the streaming session.
  std::unique_ptr<StreamingReceiverSessionClient> receiver_session_client_;

  base::WeakPtr<StreamingReceiverChannel> streaming_receiver_channel_;

  std::unique_ptr<StreamingInputObserver> streaming_input_observer_;
  std::unique_ptr<StreamingInputCapabilitiesObserver>
      streaming_input_capabilities_observer_;
  std::optional<display::ScopedOptionalDisplayObserver> display_observer_;
  // Serialized `DisplayInfo` last sent to the sender, used to deduplicate
  // unchanged display metric updates.
  std::optional<std::string> last_serialized_display_info_;

  void OnInputEvent(const cast_receiver::InputEvent& event);
  void OnInputCapabilitiesChanged(const cast_receiver::InputCapabilities& caps);

  SEQUENCE_CHECKER(sequence_checker_);
  base::WeakPtrFactory<StreamingRuntimeApplication> weak_factory_{this};
};

}  // namespace cast_receiver

#endif  // COMPONENTS_CAST_RECEIVER_BROWSER_STREAMING_RUNTIME_APPLICATION_H_
