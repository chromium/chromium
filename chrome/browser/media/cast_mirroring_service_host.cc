// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/media/cast_mirroring_service_host.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/ref_counted.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/media/cast_remoting_connector.h"
#include "chrome/browser/media/mirroring_service_process_watcher.h"
#include "chrome/browser/media/router/discovery/access_code/access_code_cast_feature.h"
#include "chrome/browser/media/router/media_router_feature.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/net/system_network_context_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/ui/tab_sharing/tab_sharing_ui.h"
#include "components/mirroring/browser/single_client_video_capture_host.h"
#include "components/mirroring/mojom/cast_message_channel.mojom.h"
#include "components/mirroring/mojom/mirroring_service.mojom.h"
#include "components/mirroring/mojom/session_observer.mojom.h"
#include "components/mirroring/mojom/session_parameters.mojom.h"
#include "content/public/browser/audio_service.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/desktop_streams_registry.h"
#include "content/public/browser/gpu_client.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/service_process_host.h"
#include "content/public/browser/video_capture_device_launcher.h"
#include "content/public/browser/web_contents.h"
#include "media/audio/audio_device_description.h"
#include "media/base/media_switches.h"
#include "media/capture/mojom/video_capture.mojom.h"
#include "media/capture/video_capture_types.h"
#include "media/mojo/mojom/audio_data_pipe.mojom.h"
#include "media/mojo/mojom/audio_input_stream.mojom.h"
#include "media/mojo/mojom/audio_processing.mojom.h"
#include "media/mojo/services/mojo_video_encoder_metrics_provider_service.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/socket_factory.mojom.h"
#include "services/viz/public/mojom/gpu.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "ui/display/display.h"
#include "ui/display/screen.h"
#include "url/origin.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/screen_capture_notification_ui.h"  // nogncheck
#include "chrome/grit/generated_resources.h"
#include "ui/base/l10n/l10n_util.h"
#endif

using content::BrowserThread;

namespace mirroring {

namespace {

using media::mojom::AudioInputStream;
using media::mojom::AudioInputStreamClient;
using media::mojom::AudioInputStreamObserver;

// Default resolution constraint.
constexpr gfx::Size kMaxResolution(1920, 1080);

// Command line arguments that should be passed to the mirroring service.
static const char* kPassthroughSwitches[]{
    switches::kCastStreamingForceDisableHardwareAv1,
    switches::kCastStreamingForceDisableHardwareH264,
    switches::kCastStreamingForceDisableHardwareHevc,
    switches::kCastStreamingForceDisableHardwareVp8,
    switches::kCastStreamingForceDisableHardwareVp9,
    switches::kCastStreamingForceEnableHardwareAv1,
    switches::kCastStreamingForceEnableHardwareH264,
    switches::kCastStreamingForceEnableHardwareHevc,
    switches::kCastStreamingForceEnableHardwareVp8,
    switches::kCastStreamingForceEnableHardwareVp9};

// The Audio Service's CreateLoopbackStream() API requires an observer, but
// CastMirroringServiceHost does not care about any of the events. The Audio
// Service closes the stream when the observer disconnects, which is used to
// revoke audio capture (see RevokeCaptureCapabilities()).
class NoopAudioInputStreamObserver final : public AudioInputStreamObserver {
 public:
  void DidStartRecording() final {}
};

blink::mojom::MediaStreamType ConvertVideoStreamType(
    content::DesktopMediaID::Type type) {
  switch (type) {
    case content::DesktopMediaID::TYPE_NONE:
      return blink::mojom::MediaStreamType::NO_SERVICE;
    case content::DesktopMediaID::TYPE_WEB_CONTENTS:
      return blink::mojom::MediaStreamType::GUM_TAB_VIDEO_CAPTURE;
    case content::DesktopMediaID::TYPE_SCREEN:
    case content::DesktopMediaID::TYPE_WINDOW:
      return blink::mojom::MediaStreamType::GUM_DESKTOP_VIDEO_CAPTURE;
  }

  // To suppress compiler warning on Windows.
  return blink::mojom::MediaStreamType::NO_SERVICE;
}

// Get the content::WebContents associated with the given |id|.
content::WebContents* GetContents(
    const content::WebContentsMediaCaptureId& id) {
  return content::WebContents::FromRenderFrameHost(
      content::RenderFrameHost::FromID(id.render_process_id,
                                       id.main_render_frame_id));
}

// Gets the profile associated with `web_contents`, if it exists. Else, gets the
// last used profile if it is loaded.
Profile* GetProfileOrLastUsedProfile(content::WebContents* web_contents) {
  if (web_contents) {
    return Profile::FromBrowserContext(web_contents->GetBrowserContext());
  }
  return ProfileManager::GetLastUsedProfileIfLoaded();
}

// Returns true if this user is allowed to use Access Codes & QR codes to
// discover cast devices, and AccessCodeCastTabSwitchingUI flag is enabled.
bool IsAccessCodeCastTabSwitchingUIEnabled(
    const content::WebContentsMediaCaptureId& id) {
  Profile* profile = GetProfileOrLastUsedProfile(GetContents(id));
  return media_router::IsAccessCodeCastTabSwitchingUiEnabled(profile);
}

// Returns the size of the primary display in pixels, or std::nullopt if it
// cannot be determined.
std::optional<gfx::Size> GetScreenResolution() {
  display::Screen* screen = display::Screen::Get();
  if (!screen) {
    DVLOG(1) << "Cannot get the Screen object.";
    return std::nullopt;
  }
  return screen->GetPrimaryDisplay().GetSizeInPixel();
}

}  // namespace

// Unlike a self-owned receiver, this lets the browser close the Mirroring
// Service's connection (and stop capture) at any time, regardless of whether
// the Mirroring Service cooperates. At most one connection is open at a time.
class CastMirroringServiceHost::VideoCaptureHostHolder {
 public:
  VideoCaptureHostHolder() = default;
  VideoCaptureHostHolder(const VideoCaptureHostHolder&) = delete;
  VideoCaptureHostHolder& operator=(const VideoCaptureHostHolder&) = delete;
  ~VideoCaptureHostHolder() = default;

  // Binds `receiver` to a new host capturing `device_id`, closing any
  // previously bound host first.
  void Bind(const std::string& device_id,
            blink::mojom::MediaStreamType type,
            mojo::PendingReceiver<media::mojom::VideoCaptureHost> receiver) {
    CHECK_CURRENTLY_ON(BrowserThread::IO, base::NotFatalUntil::M161);
    Reset();
    host_ = std::make_unique<SingleClientVideoCaptureHost>(
        device_id, type,
        base::BindRepeating(&content::VideoCaptureDeviceLauncher::
                                CreateDeviceLauncherFromMediaStreamManager));
    receiver_ =
        std::make_unique<mojo::Receiver<media::mojom::VideoCaptureHost>>(
            host_.get(), std::move(receiver));
    // Unretained is safe because `this` owns `receiver_`.
    receiver_->set_disconnect_handler(
        base::BindOnce(&VideoCaptureHostHolder::Reset, base::Unretained(this)));
  }

  // Closes the connection, if any. Destroying the host stops capture and
  // notifies the Mirroring Service's observer that capture has ended.
  void Reset() {
    CHECK_CURRENTLY_ON(BrowserThread::IO, base::NotFatalUntil::M161);
    receiver_.reset();
    host_.reset();
  }

  void Pause(const base::UnguessableToken& device_id,
             base::OnceClosure on_paused_callback) {
    CHECK_CURRENTLY_ON(BrowserThread::IO, base::NotFatalUntil::M161);
    if (host_) {
      host_->Pause(device_id);
      std::move(on_paused_callback).Run();
    }
  }

  void Resume(const base::UnguessableToken& device_id,
              const base::UnguessableToken& session_id,
              const media::VideoCaptureParams& params,
              base::OnceClosure on_resumed_callback) {
    CHECK_CURRENTLY_ON(BrowserThread::IO, base::NotFatalUntil::M161);
    if (host_) {
      host_->Resume(device_id, session_id, params);
      std::move(on_resumed_callback).Run();
    }
  }

 private:
  // `receiver_` is declared after `host_` so it is destroyed first.
  std::unique_ptr<SingleClientVideoCaptureHost> host_;
  std::unique_ptr<mojo::Receiver<media::mojom::VideoCaptureHost>> receiver_;
};

CastMirroringServiceHost::CastMirroringServiceHost(
    content::DesktopMediaID source_media_id)
    : source_media_id_(source_media_id),
      gpu_client_(nullptr, base::OnTaskRunnerDeleter(nullptr)),
      tab_switching_ui_enabled_(IsAccessCodeCastTabSwitchingUIEnabled(
          source_media_id.web_contents_id)),
      video_capture_host_(content::GetIOThreadTaskRunner({})) {
  DETACH_FROM_SEQUENCE(sequence_checker_);
  // Observe the target WebContents for Tab mirroring.
  if (source_media_id_.type == content::DesktopMediaID::TYPE_WEB_CONTENTS)
    Observe(GetContents(source_media_id_.web_contents_id));
}

CastMirroringServiceHost::~CastMirroringServiceHost() {
  StopMirroringSession();
}

void CastMirroringServiceHost::Start(
    mojom::SessionParametersPtr session_params,
    mojo::PendingRemote<mojom::SessionObserver> observer,
    mojo::PendingRemote<mojom::CastMessageChannel> outbound_channel,
    mojo::PendingReceiver<mojom::CastMessageChannel> inbound_channel,
    const std::string& sink_name) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Start() should not be called in the middle of a mirroring session.
  if (mirroring_service_) {
    LOG(WARNING) << "Unexpected Start() call during an active"
                 << "mirroring session";
    return;
  }

  // Although the base::Features get propagated to the mirroring service, the
  // command line flags do not.
  const base::CommandLine& command_line =
      *base::CommandLine::ForCurrentProcess();
  std::vector<std::string> extra_switches;

  for (const char* passthrough_switch : kPassthroughSwitches) {
    if (command_line.HasSwitch(passthrough_switch)) {
      extra_switches.emplace_back(passthrough_switch);
    }
  }

  // Launch and connect to the Mirroring Service. The process will run until
  // |mirroring_service_| is reset.
  service_process_watcher_ = std::make_unique<MirroringServiceProcessWatcher>();
  content::ServiceProcessHost::Options options;
  options.WithDisplayName("Mirroring Service")
      .WithExtraCommandLineSwitches(extra_switches);
  content::ServiceProcessHost::Launch(
      mirroring_service_.BindNewPipeAndPassReceiver(),
      service_process_watcher_->Watch(options).Pass());
  mojo::PendingRemote<mojom::ResourceProvider> provider;
  resource_provider_receiver_.Bind(provider.InitWithNewPipeAndPassReceiver());
  mirroring_service_->Start(
      std::move(session_params), GetCaptureResolutionConstraint(),
      std::move(observer), std::move(provider), std::move(outbound_channel),
      std::move(inbound_channel));

  sink_name_ = base::UTF8ToUTF16(
      base::TrimWhitespaceASCII(sink_name, base::TrimPositions::TRIM_ALL));
  ShowCaptureIndicator();
}

std::optional<content::FrameTreeNodeId>
CastMirroringServiceHost::GetTabSourceId() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (web_contents()) {
    return web_contents()->GetPrimaryMainFrame()->GetFrameTreeNodeId();
  }
  return std::nullopt;
}

// static
content::DesktopMediaID CastMirroringServiceHost::BuildMediaIdForWebContents(
    content::WebContents* contents) {
  content::DesktopMediaID media_id;
  if (!contents) {
    return media_id;
  }
  media_id.type = content::DesktopMediaID::TYPE_WEB_CONTENTS;
  media_id.web_contents_id = content::WebContentsMediaCaptureId(
      contents->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID(),
      contents->GetPrimaryMainFrame()->GetRoutingID(),
      true /* disable_local_echo */);
  return media_id;
}

// static
gfx::Size CastMirroringServiceHost::GetCaptureResolutionConstraint() {
  std::optional<gfx::Size> screen_resolution = GetScreenResolution();
  if (screen_resolution) {
    return GetClampedResolution(screen_resolution.value());
  } else {
    return kMaxResolution;
  }
}

// static
std::string_view CastMirroringServiceHost::GetDesktopAudioLoopbackDeviceId() {
#if BUILDFLAG(IS_WIN)
  // On some Windows audio drivers, muting the default render endpoint also
  // silences the endpoint loopback capture, so the receiver gets no audio.
  // Capture without muting local playback instead.
  return base::FeatureList::IsEnabled(
             media_router::kCastDesktopMirroringKeepLocalAudio)
             ? media::AudioDeviceDescription::kLoopbackInputDeviceId
             : media::AudioDeviceDescription::kLoopbackWithMuteDeviceId;
#else
  return media::AudioDeviceDescription::kLoopbackWithMuteDeviceId;
#endif
}

// static
gfx::Size CastMirroringServiceHost::GetClampedResolution(
    gfx::Size screen_resolution) {
  // Use landscape mode dimensions for screens in portrait mode.
  if (screen_resolution.height() > screen_resolution.width()) {
    screen_resolution =
        gfx::Size(screen_resolution.height(), screen_resolution.width());
  }
  const int width_step = 160;
  const int height_step = 90;
  int clamped_width = 0;
  int clamped_height = 0;
  if (kMaxResolution.height() * screen_resolution.width() <
      kMaxResolution.width() * screen_resolution.height()) {
    clamped_width = std::min(kMaxResolution.width(), screen_resolution.width());
    clamped_width = clamped_width - (clamped_width % width_step);
    clamped_height = clamped_width * height_step / width_step;
  } else {
    clamped_height =
        std::min(kMaxResolution.height(), screen_resolution.height());
    clamped_height = clamped_height - (clamped_height % height_step);
    clamped_width = clamped_height * width_step / height_step;
  }

  clamped_width = std::max(clamped_width, width_step);
  clamped_height = std::max(clamped_height, height_step);
  return gfx::Size(clamped_width, clamped_height);
}

void CastMirroringServiceHost::BindGpu(
    mojo::PendingReceiver<viz::mojom::Gpu> receiver) {
  gpu_client_ = content::CreateGpuClient(
      std::move(receiver), viz::mojom::GpuClientType::kCastMirroring);
}

void CastMirroringServiceHost::GetVideoCaptureHost(
    mojo::PendingReceiver<media::mojom::VideoCaptureHost> receiver) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // IO thread tasks run in order, so a later RevokeCaptureCapabilities() always
  // closes this connection, even if it is posted before this one is bound.
  video_capture_host_.AsyncCall(&VideoCaptureHostHolder::Bind)
      .WithArgs(source_media_id_.ToString(),
                ConvertVideoStreamType(source_media_id_.type),
                std::move(receiver));
}

void CastMirroringServiceHost::GetVideoEncoderMetricsProvider(
    mojo::PendingReceiver<media::mojom::VideoEncoderMetricsProvider> receiver) {
  media::MojoVideoEncoderMetricsProviderService::Create(ukm::NoURLSourceId(),
                                                        std::move(receiver));
}

void CastMirroringServiceHost::GetSocketFactory(
    mojo::PendingReceiver<network::mojom::SocketFactory> receiver) {
  // TODO(crbug.com/593944995): The socket factory is bound to the system
  // NetworkContext and is not closed when the session stops.
  network::mojom::NetworkContext* context =
      g_browser_process->system_network_context_manager()->GetContext();
  if (context) {
    context->CreateSocketFactory(std::move(receiver));
  }
}

void CastMirroringServiceHost::CreateAudioStream(
    mojo::PendingRemote<mojom::AudioStreamCreatorClient> requestor,
    const media::AudioParameters& params,
    uint32_t total_segments) {
  if (!audio_stream_factory_) {
    content::GetAudioService().BindStreamFactory(
        audio_stream_factory_.BindNewPipeAndPassReceiver());
  }

  if (source_media_id_.type == content::DesktopMediaID::TYPE_WEB_CONTENTS) {
    content::WebContents* const contents = web_contents();
    if (!contents) {
      VLOG(1) << "Failed to create audio stream: Invalid source.";
      return;
    }
    const base::UnguessableToken group_id = contents->GetAudioGroupId();

    // Fix for regression: https://crbug.com/40708932
    //
    // Muting of the browser tab's local audio output starts when the first
    // WebContents loopback capture stream is requested. The mute is held so
    // that switching audio capture on/off (between mirroring and remoting
    // modes) does not cause ~1 second blips of audio to bother the user. When
    // this CastMirroringServiceHost is destroyed, the "Muter" will go away,
    // restoring local audio output.
    //
    // There may be other browser features that also mute the same tab (before
    // or during mirroring). The Audio Service allows multiple Muters for the
    // same tab, and so the mute state will remain in-place if requested by
    // those other features.
    if (!web_contents_audio_muter_) {
      audio_stream_factory_->BindMuter(
          web_contents_audio_muter_.BindNewEndpointAndPassReceiver(), group_id);
    }

    CreateAudioStreamForTab(std::move(requestor), params, total_segments,
                            group_id);
  } else {
    CreateAudioStreamForDesktop(std::move(requestor), params, total_segments);
  }
}

void CastMirroringServiceHost::CreateAudioStreamForTab(
    mojo::PendingRemote<mojom::AudioStreamCreatorClient> requestor,
    const media::AudioParameters& params,
    uint32_t total_segments,
    const base::UnguessableToken& group_id) {
  // Stream control message pipes. The pipe endpoints will end up at the Audio
  // Service and the Mirroring Service, not here.
  mojo::MessagePipe pipe_to_audio_service;
  mojo::MessagePipe pipe_to_mirroring_service;

  // The Audio Service requires that something has to be bound to the receive
  // end of the observer message pipe or it will kill the stream. The observer
  // is kept in `audio_stream_observers_` so the stream can be revoked.
  mojo::MessagePipe observer_pipe;
  audio_stream_observers_.Add(std::make_unique<NoopAudioInputStreamObserver>(),
                              mojo::PendingReceiver<AudioInputStreamObserver>(
                                  std::move(observer_pipe.handle1)));

  // The following insane glob of code asks the Audio Service to create a
  // loopback stream using the |group_id| as the selector for the tab's audio
  // outputs. One end of the message pipes is passed to the Audio Service via
  // the CreateLoopbackStream() call. Then, when the reply comes back, the other
  // end of the message pipes is passed to the Mirroring Service (the
  // |requestor|), along with the audio data pipe.
  audio_stream_factory_->CreateLoopbackStream(
      mojo::PendingReceiver<AudioInputStream>(
          std::move(pipe_to_audio_service.handle1)),
      mojo::PendingRemote<AudioInputStreamClient>(
          std::move(pipe_to_mirroring_service.handle0), 0),
      mojo::PendingRemote<AudioInputStreamObserver>(
          std::move(observer_pipe.handle0), 0),
      params, total_segments, group_id,
      base::BindOnce(
          [](mojo::PendingRemote<mojom::AudioStreamCreatorClient> requestor,
             mojo::PendingRemote<AudioInputStream> stream,
             mojo::PendingReceiver<AudioInputStreamClient> client,
             media::mojom::ReadWriteAudioDataPipePtr data_pipe) {
            mojo::Remote<mojom::AudioStreamCreatorClient>(std::move(requestor))
                ->StreamCreated(std::move(stream), std::move(client),
                                std::move(data_pipe));
          },
          std::move(requestor),
          mojo::PendingRemote<AudioInputStream>(
              std::move(pipe_to_audio_service.handle0), 0),
          mojo::PendingReceiver<AudioInputStreamClient>(
              std::move(pipe_to_mirroring_service.handle1))));
}

void CastMirroringServiceHost::CreateAudioStreamForDesktop(
    mojo::PendingRemote<mojom::AudioStreamCreatorClient> requestor,
    const media::AudioParameters& params,
    uint32_t total_segments) {
  // Stream control message pipes. The pipe endpoints will end up at the Audio
  // Service and the Mirroring Service, not here.
  mojo::MessagePipe pipe_to_audio_service;
  mojo::MessagePipe pipe_to_mirroring_service;

  const std::string loopback_id(GetDesktopAudioLoopbackDeviceId());

  // The Audio Service closes the stream when the observer disconnects, so
  // keeping it in `audio_stream_observers_` lets the stream be revoked.
  mojo::PendingRemote<AudioInputStreamObserver> observer;
  audio_stream_observers_.Add(std::make_unique<NoopAudioInputStreamObserver>(),
                              observer.InitWithNewPipeAndPassReceiver());

  // This does the mostly the same thing as the similar insane glob of code in
  // the CreateAudioStreamForTab() method. Here, system-wide audio is requested
  // from the platform, and so the CreateInputStream() API is used instead of
  // CreateLoopbackStream(). CreateInputStream() is more complex, having a
  // number of optional parameters that people seem to just keep adding more of
  // over time, with little consideration for maintainable code structure, and
  // add to the fun we're having here.
  //
  // See if you can spot all 7 unused fields! :P
  audio_stream_factory_->CreateInputStream(
      mojo::PendingReceiver<AudioInputStream>(
          std::move(pipe_to_audio_service.handle1)),
      mojo::PendingRemote<AudioInputStreamClient>(
          std::move(pipe_to_mirroring_service.handle0), 0),
      std::move(observer), mojo::NullRemote(), loopback_id, params,
      base::UnguessableToken::Create(), total_segments, false, nullptr,
      base::BindOnce(
          [](mojo::PendingRemote<mojom::AudioStreamCreatorClient> requestor,
             mojo::PendingRemote<AudioInputStream> stream,
             mojo::PendingReceiver<AudioInputStreamClient> client,
             media::mojom::ReadWriteAudioDataPipePtr data_pipe, bool,
             const std::optional<base::UnguessableToken>&) {
            mojo::Remote<mojom::AudioStreamCreatorClient>(std::move(requestor))
                ->StreamCreated(std::move(stream), std::move(client),
                                std::move(data_pipe));
          },
          std::move(requestor),
          mojo::PendingRemote<AudioInputStream>(
              std::move(pipe_to_audio_service.handle0), 0),
          mojo::PendingReceiver<AudioInputStreamClient>(
              std::move(pipe_to_mirroring_service.handle1))));
}

void CastMirroringServiceHost::ConnectToRemotingSource(
    mojo::PendingRemote<media::mojom::Remoter> remoter,
    mojo::PendingReceiver<media::mojom::RemotingSource> receiver) {
  if (source_media_id_.type == content::DesktopMediaID::TYPE_WEB_CONTENTS) {
    content::WebContents* source_contents = web_contents();
    if (source_contents) {
      CastRemotingConnector::Get(source_contents)
          ->ConnectWithMediaRemoter(std::move(remoter), std::move(receiver));
    }
  }
}

void CastMirroringServiceHost::WebContentsDestroyed() {
  StopMirroringSession();
}

void CastMirroringServiceHost::StopMirroringSession() {
  // Close the ResourceProvider so the Mirroring Service can't request new
  // capture connections or audio streams after the session stops.
  resource_provider_receiver_.reset();
  RevokeCaptureCapabilities();
  mirroring_service_.reset();
  // Closing `mirroring_service_` asks the process to exit. Kill it if it is
  // still running after a short delay.
  if (service_process_watcher_) {
    MirroringServiceProcessWatcher::OnSessionStopped(
        std::move(service_process_watcher_));
  }
  web_contents_audio_muter_.reset();
  audio_stream_factory_.reset();
  gpu_client_.reset();
}

void CastMirroringServiceHost::RevokeCaptureCapabilities() {
  video_capture_host_.AsyncCall(&VideoCaptureHostHolder::Reset);
  audio_stream_observers_.Clear();
}

void CastMirroringServiceHost::ShowCaptureIndicator() {
#if BUILDFLAG(IS_CHROMEOS)
  if (source_media_id_.type == content::DesktopMediaID::TYPE_SCREEN ||
      source_media_id_.type == content::DesktopMediaID::TYPE_WINDOW) {
    ShowDesktopCaptureNotification();
    return;
  }
#endif

  if (source_media_id_.type != content::DesktopMediaID::TYPE_WEB_CONTENTS ||
      !web_contents()) {
    return;
  }

  blink::mojom::StreamDevices devices;
  const blink::mojom::MediaStreamType stream_type =
      ConvertVideoStreamType(source_media_id_.type);
  blink::MediaStreamDevice device = blink::MediaStreamDevice(
      stream_type, source_media_id_.ToString(), /* name */ std::string());
  if (blink::IsAudioInputMediaType(stream_type))
    devices.audio_device = device;
  else if (blink::IsVideoInputMediaType(stream_type))
    devices.video_device = device;
  CHECK(devices.audio_device.has_value() || devices.video_device.has_value(),
        base::NotFatalUntil::M161);

  if (tab_switching_ui_enabled_) {
    ShowTabSharingUI(devices);
    return;
  }

  media_stream_ui_ = MediaCaptureDevicesDispatcher::GetInstance()
                         ->GetMediaStreamCaptureIndicator()
                         ->RegisterMediaStream(web_contents(), devices);
  media_stream_ui_->OnStarted(
      /*stop_callback=*/base::DoNothing(),
      content::MediaStreamUI::SourceCallback(),
      /*label=*/std::string(), /*screen_capture_ids=*/{},
      content::MediaStreamUI::StateChangeCallback());
}

#if BUILDFLAG(IS_CHROMEOS)
void CastMirroringServiceHost::ShowDesktopCaptureNotification() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (desktop_capture_notification_ui_) {
    return;
  }

  // On ChromeOS, ScreenCaptureNotificationUI notifies ash's SystemTrayNotifier
  // of the screen access. Among other things, this lets
  // ash::ScreenSwitchCheckController warn the user before switching to another
  // user in a multi-profile session, and stops all screen access sessions
  // (running `stop_callback` below) when the active user changes.
  desktop_capture_notification_ui_ = ScreenCaptureNotificationUI::Create(
      l10n_util::GetStringUTF16(IDS_MEDIA_ROUTER_CASTING_DESKTOP),
      /*capturing_web_contents=*/nullptr);
  desktop_capture_notification_ui_->OnStarted(
      base::BindOnce(&CastMirroringServiceHost::OnDesktopCaptureStopRequested,
                     weak_factory_for_ui_.GetWeakPtr()),
      content::MediaStreamUI::SourceCallback(),
      /*media_ids=*/{source_media_id_});
}

void CastMirroringServiceHost::OnDesktopCaptureStopRequested() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  StopMirroringSession();

  // Destroying the notification UI notifies ash that screen access has
  // stopped, which (currently) stops *all* screen access sessions. Release it
  // now rather than when this object is destroyed, so that it cannot later
  // stop unrelated sessions started in the meantime (e.g. by the new active
  // user after a multi-profile user switch).
  //
  // This callback is run from within ash::SystemTrayNotifier's
  // NotifyScreenAccessStop() loop over its observers. Destroying the UI calls
  // NotifyScreenAccessStop() again, and that observer list does not allow
  // reentrancy, so the UI must not be destroyed synchronously.
  if (desktop_capture_notification_ui_) {
    base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(
        FROM_HERE, std::move(desktop_capture_notification_ui_));
  }
}
#endif  // BUILDFLAG(IS_CHROMEOS)

void CastMirroringServiceHost::ShowTabSharingUI(
    const blink::mojom::StreamDevices& devices) {
  CHECK(tab_switching_ui_enabled_, base::NotFatalUntil::M161);

  // Callbacks that were supplied to the existing `media_stream_ui_` are no
  // longer applicable. This is important as some implementations
  // (TabSharingUIViews) always run the callback when destroyed. However at the
  // point the UI is replaced while casting is ongoing, invalidating ensures
  // that casting is not terminated.
  // TODO(crbug.com/1394268): Remove the need for manual invalidation.
  weak_factory_for_ui_.InvalidateWeakPtrs();

  content::GlobalRenderFrameHostId capturer_id =
      web_contents()->GetPrimaryMainFrame()->GetGlobalId();

  std::unique_ptr<MediaStreamUI> notification_ui =
      TabSharingUI::Create(capturer_id, source_media_id_, sink_name_,
                           /*app_preferred_current_tab=*/false,
                           TabSharingInfoBarDelegate::TabShareType::CAST,
                           /*captured_surface_control_active=*/false);

  media_stream_ui_ = MediaCaptureDevicesDispatcher::GetInstance()
                         ->GetMediaStreamCaptureIndicator()
                         ->RegisterMediaStream(web_contents(), devices,
                                               std::move(notification_ui));

  media_stream_ui_->OnStarted(
      base::BindRepeating(&CastMirroringServiceHost::WebContentsDestroyed,
                          weak_factory_for_ui_.GetWeakPtr()),
      base::BindRepeating(&CastMirroringServiceHost::SwitchMirroringSourceTab,
                          weak_factory_for_ui_.GetWeakPtr()),
      /*label=*/std::string(), /*screen_capture_ids=*/{},
      content::MediaStreamUI::StateChangeCallback());
}

void CastMirroringServiceHost::SwitchMirroringSourceTab(
    const content::DesktopMediaID& media_id,
    bool captured_surface_control_active) {
  DCHECK(!captured_surface_control_active) << "CSC not supported for casting.";

  source_media_id_ = media_id;
  source_media_id_.web_contents_id.disable_local_echo = true;

  // Observe the target WebContents for tab mirroring.
  CHECK_EQ(source_media_id_.type, content::DesktopMediaID::TYPE_WEB_CONTENTS,
           base::NotFatalUntil::M161);
  Observe(GetContents(source_media_id_.web_contents_id));

  ShowCaptureIndicator();
  web_contents_audio_muter_.reset();

  mirroring_service_->SwitchMirroringSourceTab();

  // Close the Mirroring Service's video and audio capture connections for the
  // old source, so that it can't keep capturing the old source if it is
  // compromised. This happens in the same task as the switch, before any new
  // connection for the new source can be requested. The switch request is sent
  // first so the Mirroring Service normally tears down the old capture itself
  // before it learns that the connections were closed, rather than treating
  // the closed audio stream as a fatal error.
  RevokeCaptureCapabilities();
}

void CastMirroringServiceHost::DestroyOffscreenTab() {
  offscreen_tab_.reset();
}

void CastMirroringServiceHost::OpenOffscreenTab(
    content::BrowserContext* context,
    const GURL& presentation_url,
    const std::string& presentation_id) {
  CHECK(!offscreen_tab_, base::NotFatalUntil::M161);
  // Unretained is safe because `this` owns `offscreen_tab_`, which owns the
  // callback.
  offscreen_tab_ = std::make_unique<OffscreenTab>(
      base::BindOnce(&CastMirroringServiceHost::DestroyOffscreenTab,
                     base::Unretained(this)),
      context);
  offscreen_tab_->Start(presentation_url, GetCaptureResolutionConstraint(),
                        presentation_id);
  source_media_id_ = BuildMediaIdForWebContents(offscreen_tab_->web_contents());
  CHECK_EQ(content::DesktopMediaID::TYPE_WEB_CONTENTS, source_media_id_.type,
           base::NotFatalUntil::M161);
  Observe(offscreen_tab_->web_contents());
}

void CastMirroringServiceHost::Pause(base::OnceClosure on_paused_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  video_capture_host_.AsyncCall(&VideoCaptureHostHolder::Pause)
      .WithArgs(ignored_token_, std::move(on_paused_callback));
}

void CastMirroringServiceHost::Resume(base::OnceClosure on_resumed_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  video_capture_host_.AsyncCall(&VideoCaptureHostHolder::Resume)
      .WithArgs(ignored_token_, ignored_token_, ignored_params_,
                std::move(on_resumed_callback));
}

void CastMirroringServiceHost::GetMirroringStats(
    base::OnceCallback<void(const base::Value)> json_stats_cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!mirroring_service_.is_bound()) {
    std::move(json_stats_cb).Run(base::Value());
    return;
  }

  mirroring_service_->GetMirroringStats(std::move(json_stats_cb));
}

}  // namespace mirroring
