// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cast_receiver/browser/streaming_runtime_application.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/stringprintf.h"
#include "components/cast/message_port/platform_message_port.h"
#include "components/cast_receiver/browser/public/embedder_application.h"
#include "components/cast_receiver/browser/public/message_port_service.h"
#include "components/cast_receiver/browser/streaming_input_observer.h"
#include "components/cast_receiver/browser/streaming_receiver_channel.h"
#include "components/cast_streaming/common/public/app_ids.h"
#include "components/cast_streaming/common/public/cast_streaming_url.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "ui/events/devices/device_data_manager.h"
#include "ui/gfx/geometry/rect.h"

namespace cast_receiver {
namespace {

constexpr char kCastTransportBindingName[] = "cast.__platform__.cast_transport";

constexpr char kStreamingPageUrlTemplate[] =
    "data:text/html;charset=UTF-8,<!DOCTYPE html><html><head><meta "
    "name='viewport' content='width=device-width,initial-scale=1.0,"
    "maximum-scale=1.0,user-scalable=no'><style>html,body,video{margin:0;"
    "padding:0;width:100%%;height:100%%;overflow:hidden;touch-action:none;"
    "user-select:none;-webkit-user-select:none;background-color:black;}"
    "</style></head><body><video "
    "style='display:block;width:100%%;height:100%%;object-fit:contain;' "
    "src='%s'></video><script>const p=(e)=>{e.preventDefault();};"
    "window.addEventListener('touchstart',p,{passive:false});"
    "window.addEventListener('touchmove',p,{passive:false});"
    "window.addEventListener('touchend',p,{passive:false});"
    "window.addEventListener('touchcancel',p,{passive:false});"
    "(() => {"
    "'use strict';"
    "let backPort = null;"
    "window.addEventListener('message', (event) => {"
    "if (event.isTrusted && event.source === null && event.origin === '' && "
    "event.data === 'init-back-port' && event.ports.length === 1) {"
    "if (backPort) { backPort.close(); }"
    "backPort = event.ports[0];"
    "}"
    "});"
    "window.addEventListener('keydown', (event) => {"
    "if (!event.isTrusted && !event.defaultPrevented && "
    "event.key === 'BrowserBack' && backPort) {"
    "event.preventDefault();"
    "backPort.postMessage('BrowserBack');"
    "}"
    "});"
    "})();"
    "</script></body></html>";

DisplayInfo::DisplayOrientation GetDisplayOrientation(
    display::Display::Rotation rotation) {
  switch (rotation) {
    case display::Display::ROTATE_90:
      return DisplayInfo::DEGREES_90;
    case display::Display::ROTATE_180:
      return DisplayInfo::DEGREES_180;
    case display::Display::ROTATE_270:
      return DisplayInfo::DEGREES_270;
    case display::Display::ROTATE_0:
      return DisplayInfo::DEGREES_0;
  }
  return DisplayInfo::DEGREES_0;
}

DisplayInfo GetDisplayInfo(content::WebContents* web_contents) {
  display::Display display;
  if (display::Screen* screen = display::Screen::Get()) {
    display = screen->GetDisplayNearestView(web_contents->GetNativeView());
  }
  const float scale = display.device_scale_factor() > 0.0f
                          ? display.device_scale_factor()
                          : 1.0f;

  const gfx::Size pixel_size = display.GetSizeInPixel();
  int width = pixel_size.width();
  int height = pixel_size.height();
  if (width <= 0 || height <= 0) {
    const gfx::Rect bounds = web_contents->GetContainerBounds();
    width = base::ClampRound(bounds.width() * scale);
    height = base::ClampRound(bounds.height() * scale);
  }
  if (width <= 0 || height <= 0) {
    width = 1920;
    height = 1080;
  }

  DisplayInfo display_info;
  display_info.set_width_px(width);
  display_info.set_height_px(height);
  display_info.set_orientation(GetDisplayOrientation(display.rotation()));
  display_info.set_dpi(base::ClampRound(160.0f * scale));
  display_info.set_resizable(false);
  return display_info;
}

}  // namespace

StreamingRuntimeApplication::StreamingRuntimeApplication(
    std::string cast_session_id,
    ApplicationConfig app_config,
    ApplicationClient& application_client)
    : RuntimeApplicationBase(std::move(cast_session_id),
                             std::move(app_config),
                             application_client) {}

StreamingRuntimeApplication::~StreamingRuntimeApplication() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  StopApplication(EmbedderApplication::ApplicationStopReason::kUserRequest,
                  net::OK);
}

void StreamingRuntimeApplication::OnStreamingSessionStarted() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  OnPageNavigationComplete();
}

void StreamingRuntimeApplication::OnError() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  LOG(WARNING) << "Streaming session for " << *this << " has hit an error!";
  StopApplication(EmbedderApplication::ApplicationStopReason::kRuntimeError,
                  net::ERR_FAILED);
}

void StreamingRuntimeApplication::Launch(StatusCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  CHECK(embedder_application().GetWebContents());
  SetContentPermissions(*embedder_application().GetWebContents());

  // Bind Cast Transport.
  auto* message_port_service = embedder_application().GetMessagePortService();
  CHECK(message_port_service);
  std::unique_ptr<cast_api_bindings::MessagePort> server_port;
  std::unique_ptr<cast_api_bindings::MessagePort> client_port;
  cast_api_bindings::CreatePlatformMessagePortPair(&client_port, &server_port);
  message_port_service->ConnectToPortAsync(kCastTransportBindingName,
                                           std::move(client_port));

  // If extended input is supported, wrap server_port in
  // StreamingReceiverChannel to intercept Exo bootstrap and input messages on
  // cast_transport.
  if (config().is_extended_input_supported) {
    LOG(INFO) << "Extended input is supported, setting up input channels.";

    content::WebContents* web_contents =
        embedder_application().GetWebContents();
    CHECK(web_contents);

    DisplayInfo display_info = GetDisplayInfo(web_contents);
    std::string serialized_display_info;
    if (display_info.SerializeToString(&serialized_display_info)) {
      last_serialized_display_info_ = std::move(serialized_display_info);
    }

    auto exo_channel = std::make_unique<StreamingReceiverChannel>(
        std::move(server_port), std::move(display_info),
        base::BindOnce(&StreamingRuntimeApplication::OnBootstrapComplete,
                       weak_factory_.GetWeakPtr()));
    streaming_receiver_channel_ = exo_channel->GetWeakPtr();
    server_port = std::move(exo_channel);
    display_observer_.emplace(this);
  }

  // Initialize the streaming receiver.
  receiver_session_client_ = std::make_unique<StreamingReceiverSessionClient>(
      task_runner(), application_client().network_context_getter(),
      std::move(server_port), embedder_application().GetWebContents(), this,
      embedder_application().GetStreamingConfigManager(),
      /* supports_audio= */ GetAppId() !=
          cast_streaming::GetIosAppStreamingAudioVideoAppId(),
      /* supports_video= */ true);
  receiver_session_client_->LaunchStreamingReceiverAsync();

  // Application is initialized now - we can load the URL.
  NavigateToPage(GURL(base::StringPrintf(
      kStreamingPageUrlTemplate,
      cast_streaming::GetCastStreamingMediaSourceUrl().spec().c_str())));

  // Signal that application is launching.
  std::move(callback).Run(OkStatus());
}

void StreamingRuntimeApplication::StopApplication(
    EmbedderApplication::ApplicationStopReason stop_reason,
    net::Error net_error_code) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!receiver_session_client_) {
    DLOG(WARNING) << "Streaming session never started prior to " << *this
                  << " stop.";
  }

  display_observer_.reset();
  last_serialized_display_info_.reset();
  streaming_input_observer_.reset();
  streaming_input_capabilities_observer_.reset();
  streaming_receiver_channel_ = nullptr;
  receiver_session_client_.reset();
  RuntimeApplicationBase::StopApplication(stop_reason, net_error_code);
}

bool StreamingRuntimeApplication::IsStreamingApplication() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return true;
}

void StreamingRuntimeApplication::OnInputEvent(
    const cast_receiver::InputEvent& event) {
  if (streaming_receiver_channel_) {
    streaming_receiver_channel_->SendInputEvent(event);
  }
}

void StreamingRuntimeApplication::OnInputCapabilitiesChanged(
    const cast_receiver::InputCapabilities& caps) {
  if (streaming_receiver_channel_) {
    streaming_receiver_channel_->SendInputCapabilities(caps);
  }
}

void StreamingRuntimeApplication::OnDisplayMetricsChanged(
    const display::Display& display,
    uint32_t changed_metrics) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (changed_metrics &
      (display::DisplayObserver::DISPLAY_METRIC_BOUNDS |
       display::DisplayObserver::DISPLAY_METRIC_DEVICE_SCALE_FACTOR |
       display::DisplayObserver::DISPLAY_METRIC_ROTATION)) {
    UpdateDisplayInfo();
  }
}

void StreamingRuntimeApplication::UpdateDisplayInfo() {
  if (!streaming_receiver_channel_) {
    return;
  }
  content::WebContents* web_contents = embedder_application().GetWebContents();
  if (!web_contents) {
    return;
  }
  DisplayInfo display_info = GetDisplayInfo(web_contents);
  std::string serialized;
  if (display_info.SerializeToString(&serialized)) {
    if (!last_serialized_display_info_ ||
        serialized != *last_serialized_display_info_) {
      last_serialized_display_info_ = std::move(serialized);
      streaming_receiver_channel_->SendDisplayInfo(display_info);
    }
  }
}

void StreamingRuntimeApplication::OnBootstrapComplete(
    ExoBootstrapMessage request) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DVLOG(1) << "Bootstrap complete";

  // Instantiate observers if input is supported.
  if (config().is_extended_input_supported) {
    LOG(INFO) << "Extended input is supported, setting up input observers.";

    streaming_input_observer_ = std::make_unique<StreamingInputObserver>(
        embedder_application().GetWebContents(),
        base::BindRepeating(&StreamingRuntimeApplication::OnInputEvent,
                            weak_factory_.GetWeakPtr()));

    if (ui::DeviceDataManager::HasInstance()) {
      streaming_input_capabilities_observer_ =
          std::make_unique<StreamingInputCapabilitiesObserver>(
              ui::DeviceDataManager::GetInstance(),
              base::BindRepeating(
                  &StreamingRuntimeApplication::OnInputCapabilitiesChanged,
                  weak_factory_.GetWeakPtr()));
    } else {
      LOG(INFO) << "DeviceDataManager instance is unavailable. "
                   "StreamingInputCapabilitiesObserver will not be created.";
    }
  }
}

}  // namespace cast_receiver
