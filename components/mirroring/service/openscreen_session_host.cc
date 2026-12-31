// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/mirroring/service/openscreen_session_host.h"

#include <algorithm>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "base/cpu.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/numerics/clamped_math.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/to_string.h"
#include "base/system/sys_info.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/default_tick_clock.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "build/build_config.h"
#include "components/mirroring/service/audio_capturing_callback.h"
#include "components/mirroring/service/captured_audio_input.h"
#include "components/mirroring/service/mirroring_features.h"
#include "components/mirroring/service/openscreen_rpc_dispatcher.h"
#include "components/mirroring/service/remoting_sender.h"
#include "components/mirroring/service/video_capture_client.h"
#include "components/openscreen_platform/network_util.h"
#include "components/openscreen_platform/socket_factory.h"
#include "gpu/config/gpu_feature_info.h"
#include "gpu/ipc/client/gpu_channel_host.h"
#include "media/audio/audio_input_device.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_capturer_source.h"
#include "media/base/audio_codecs.h"
#include "media/base/audio_parameters.h"
#include "media/base/media_switches.h"
#include "media/base/video_codecs.h"
#include "media/capture/video_capture_types.h"
#include "media/cast/common/openscreen_conversion_helpers.h"
#include "media/cast/common/packet.h"
#include "media/cast/encoding/encoding_support.h"
#include "media/cast/encoding/video_encoder.h"
#include "media/cast/openscreen/config_conversions.h"
#include "media/cast/sender/audio_sender.h"
#include "media/cast/sender/video_sender.h"
#include "media/gpu/gpu_video_accelerator_util.h"
#include "media/mojo/clients/mojo_video_encoder_metrics_provider.h"
#include "media/video/video_encode_accelerator.h"
#include "mojo/public/cpp/system/platform_handle.h"
#include "net/base/ip_endpoint.h"
#include "services/viz/public/cpp/gpu/gpu.h"
#include "third_party/openscreen/src/cast/streaming/public/answer_messages.h"
#include "third_party/openscreen/src/cast/streaming/public/capture_recommendations.h"
#include "third_party/openscreen/src/cast/streaming/public/environment.h"
#include "third_party/openscreen/src/cast/streaming/public/offer_messages.h"
#include "ui/gfx/geometry/size.h"

using media::cast::FrameEvent;
using media::cast::FrameSenderConfig;
using media::cast::OperationalStatus;
using media::cast::Packet;
using media::cast::PacketEvent;

using mirroring::mojom::SessionError;
using mirroring::mojom::SessionType;

namespace mirroring {

namespace {

// The time between updating the bandwidth estimates.
constexpr base::TimeDelta kBandwidthUpdateInterval = base::Milliseconds(500);

// The maximum time that Session will wait for Remoter to start Remoting. If
// timeout occurs, the session is terminated.
constexpr base::TimeDelta kStartRemotePlaybackTimeOut = base::Seconds(5);

constexpr char kLogPrefix[] = "OpenscreenSessionHost";

// Key in the GetMirroringStats() dictionary indicating that both sender and
// receiver support HEVC. Read by MirroringActivity to emit browser-side
// `.HevcEligible` histograms.
constexpr char kHevcEligibleStatsKey[] = "HEVC_ELIGIBLE";

// Note: listed in order of priority. Support must also be determined using
// the encoding_support logic.
constexpr std::array kSupportedVideoCodecs{
    media::VideoCodec::kHEVC, media::VideoCodec::kAV1, media::VideoCodec::kVP9,
    media::VideoCodec::kH264, media::VideoCodec::kVP8,
};

OpenscreenSessionHost::DscpOutcome GetDscpOutcome(
    const openscreen::cast::SenderSession::ConfiguredSenders& senders) {
  if (!base::FeatureList::IsEnabled(features::kCastStreamingDscp)) {
    return OpenscreenSessionHost::DscpOutcome::kDisabled;
  }
  if (!senders.dscp_mode) {
    return OpenscreenSessionHost::DscpOutcome::kNotMarked;
  }
  return senders.receiver_supports_dscp
             ? OpenscreenSessionHost::DscpOutcome::kMarkedWithReceiverSupport
             : OpenscreenSessionHost::DscpOutcome::kMarkedSansReceiverSupport;
}

int NumberOfEncodeThreads() {
  // Do not saturate CPU utilization just for encoding. On a lower-end system
  // with only 1 or 2 cores, use only one thread for encoding. On systems with
  // more cores, allow half of the cores to be used for encoding.
  return std::min(8, (base::SysInfo::NumberOfProcessors() + 1) / 2);
}

// Tunables for OpenscreenSessionHost::UpdateBandwidthEstimate(). See
// mirroring_features.h for a description of each value.
struct BandwidthBackoffParams {
  double good_network_citizen_factor;
  double min_backoff_factor;
  double max_backoff_factor;
  double fast_recovery_increase;
  double conservative_increase;
};

// Reads the bandwidth backoff params, clamping them to sane ranges so that a
// bad field trial config can't stop the bandwidth from ever recovering or
// backing off.
BandwidthBackoffParams GetBandwidthBackoffParams() {
  BandwidthBackoffParams params;
  params.good_network_citizen_factor = std::clamp(
      features::kCastStreamingGoodNetworkCitizenFactor.Get(), 0.1, 1.0);
  params.min_backoff_factor =
      std::clamp(features::kCastStreamingMinBackoffFactor.Get(), 0.1, 1.0);
  params.max_backoff_factor =
      std::clamp(features::kCastStreamingMaxBackoffFactor.Get(),
                 params.min_backoff_factor, 1.0);
  params.conservative_increase =
      std::clamp(features::kCastStreamingConservativeIncrease.Get(), 1.0, 4.0);
  params.fast_recovery_increase =
      std::clamp(features::kCastStreamingFastRecoveryIncrease.Get(),
                 params.conservative_increase, 4.0);
  return params;
}

// Returns how many of the video frames dropped so far count as a congestion
// signal.
int GetCongestionFrameDrops(const media::cast::VideoSender& video_sender) {
  switch (features::kCastStreamingCongestionSignal.Get()) {
    case features::CongestionSignal::kBeforeOrAfterEncoding:
      return video_sender.GetFramesDropped();
    case features::CongestionSignal::kBeforeEncoding:
      return video_sender.GetFramesDroppedBeforeEncoding();
    case features::CongestionSignal::kAfterEncoding:
      return video_sender.GetFramesDroppedAfterEncoding();
  }
  NOTREACHED();
}

const std::string ToString(const media::VideoCaptureParams& params) {
  return base::StringPrintf(
      "requested_format = %s, buffer_type = %d, resolution_policy = %d",
      media::VideoCaptureFormat::ToString(params.requested_format).c_str(),
      static_cast<int>(params.buffer_type),
      static_cast<int>(params.resolution_change_policy));
}

// Returns a message that can be reported alongside an error status. If not a
// reportable error, returns nullptr.
const char* AsErrorMessage(OperationalStatus status) {
  switch (status) {
    // Not errors.
    case OperationalStatus::STATUS_UNINITIALIZED:
    case OperationalStatus::STATUS_CODEC_REINIT_PENDING:
    case OperationalStatus::STATUS_INITIALIZED:
      return nullptr;

    case OperationalStatus::STATUS_INVALID_CONFIGURATION:
      return "Invalid encoder configuration.";

    case OperationalStatus::STATUS_UNSUPPORTED_CODEC:
      return "Unsupported codec.";

    case OperationalStatus::STATUS_CODEC_INIT_FAILED:
      return "Failed to initialize codec.";

    case OperationalStatus::STATUS_CODEC_RUNTIME_ERROR:
      return "Fatal error in codec runtime.";
  }
}

constexpr bool IsAnswerError(SessionError error) {
  switch (error) {
    case SessionError::ANSWER_TIME_OUT:
    case SessionError::ANSWER_NOT_OK:
    case SessionError::ANSWER_MISMATCHED_CAST_MODE:
    case SessionError::ANSWER_MISMATCHED_SSRC_LENGTH:
    case SessionError::ANSWER_SELECT_MULTIPLE_AUDIO:
    case SessionError::ANSWER_SELECT_MULTIPLE_VIDEO:
    case SessionError::ANSWER_SELECT_INVALID_INDEX:
    case SessionError::ANSWER_NO_AUDIO_OR_VIDEO:
      return true;
    case SessionError::AUDIO_CAPTURE_ERROR:
    case SessionError::VIDEO_CAPTURE_ERROR:
    case SessionError::RTP_STREAM_ERROR:
    case SessionError::ENCODING_ERROR:
    case SessionError::CAST_TRANSPORT_ERROR:
    case SessionError::OPENSCREEN_SESSION_ERROR:
    case SessionError::OPENSCREEN_SESSION_INACTIVITY_TIMEOUT:
    case SessionError::OPENSCREEN_MESSAGE_PARSE_ERROR:
      return false;
  }
}
}  // namespace

OpenscreenSessionHost::RemotingStreamData::RemotingStreamData(
    std::unique_ptr<openscreen::cast::Sender> audio_sender,
    std::unique_ptr<openscreen::cast::Sender> video_sender,
    std::optional<media::cast::FrameSenderConfig> audio_config,
    std::optional<media::cast::FrameSenderConfig> video_config)
    : audio_sender(std::move(audio_sender)),
      video_sender(std::move(video_sender)),
      audio_config(std::move(audio_config)),
      video_config(std::move(video_config)) {}
OpenscreenSessionHost::RemotingStreamData::~RemotingStreamData() = default;

OpenscreenSessionHost::OpenscreenSessionHost(
    mojom::SessionParametersPtr session_params,
    const gfx::Size& max_resolution,
    mojo::PendingRemote<mojom::SessionObserver> observer,
    mojo::PendingRemote<mojom::ResourceProvider> resource_provider,
    mojo::PendingRemote<mojom::CastMessageChannel> outbound_channel,
    mojo::PendingReceiver<mojom::CastMessageChannel> inbound_channel,
    scoped_refptr<base::SingleThreadTaskRunner> io_task_runner,
    base::OnceClosure deletion_cb)
    : session_params_(*session_params),
      observer_(std::move(observer)),
      resource_provider_(std::move(resource_provider)),
      message_port_(session_params_.source_id,
                    session_params_.destination_id,
                    std::move(outbound_channel),
                    std::move(inbound_channel)),
      logger_(kLogPrefix, observer_),
      mirror_settings_(session_params_.target_playout_delay),
      deletion_cb_(std::move(deletion_cb)) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(resource_provider_);

  openscreen_platform::EventTraceLoggingPlatform::GetInstance();

  mirror_settings_.SetMaxResolutionConstraints(max_resolution);
  initial_max_resolution_ = mirror_settings_.max_resolution();
  resource_provider_->GetSocketFactory(
      socket_factory_.BindNewPipeAndPassReceiver());

  // Access to the socket factory for Open Screen components is granted only
  // by our `resource_provider_`'s SocketFactory mojo interface.
  if (!openscreen_platform::SocketFactoryGetter::IsSet()) {
    set_socket_factory_proxy_ = true;

    // NOTE: use of `base::Unretained` is safe since we clear the getter on
    // destruction.
    openscreen_platform::SocketFactoryGetter::Set(base::BindRepeating(
        &OpenscreenSessionHost::GetSocketFactory, base::Unretained(this)));
  }

  // In order to access the mojo Network interface, all of the networking
  // related Open Screen tasks must be ran on the same sequence to avoid
  // checking errors.
  openscreen_task_runner_ = std::make_unique<openscreen_platform::TaskRunner>(
      base::SequencedTaskRunner::GetCurrentDefault());

  // The Open Screen environment should not be set up until after the network
  // context is set up.
  const openscreen::IPEndpoint local_endpoint =
      session_params_.receiver_address.IsIPv6()
          ? openscreen::IPEndpoint::kAnyV6()
          : openscreen::IPEndpoint::kAnyV4();
  openscreen_environment_ = std::make_unique<openscreen::cast::Environment>(
      openscreen::Clock::now, *openscreen_task_runner_, local_endpoint);

  if (session_params->type != mojom::SessionType::AUDIO_ONLY &&
      io_task_runner) {
    mojo::PendingRemote<viz::mojom::Gpu> remote_gpu;
    resource_provider_->BindGpu(remote_gpu.InitWithNewPipeAndPassReceiver());
    gpu_ = viz::Gpu::Create(std::move(remote_gpu), io_task_runner);
  }

  session_ = std::make_unique<openscreen::cast::SenderSession>(
      openscreen::cast::SenderSession::Configuration{
          .remote_address = media::cast::ToOpenscreenIPAddress(
              session_params_.receiver_address),
          .client = *this,
          .environment = openscreen_environment_.get(),
          .message_port = &message_port_,
          .message_source_id = session_params_.source_id,
          .message_destination_id = session_params_.destination_id,
          .enable_dscp =
              base::FeatureList::IsEnabled(features::kCastStreamingDscp),
          // The receiver's confirmation only covers its own RTCP packets, and
          // most receivers never send it, so mark our packets regardless.
          .dscp_marking =
              openscreen::cast::SenderSession::DscpMarking::kAlways});

  if (session_params_.enable_rtcp_reporting) {
    stats_client_ = std::make_unique<OpenscreenStatsClient>();
    session_->SetStatsClient(stats_client_.get());
  }

  // Use of `Unretained` is safe here since we own the update timer.
  bandwidth_update_timer_.Start(
      FROM_HERE, kBandwidthUpdateInterval,
      base::BindRepeating(static_cast<void (OpenscreenSessionHost::*)()>(
                              &OpenscreenSessionHost::UpdateBandwidthEstimate),
                          base::Unretained(this)));
}

OpenscreenSessionHost::~OpenscreenSessionHost() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  StopSession();

  // Tear down the cast environment now that the session has been stopped.
  cast_environment_.reset();

  // If we provided access to our socket factory proxy, we need to clear it.
  if (set_socket_factory_proxy_) {
    openscreen_platform::SocketFactoryGetter::Clear();
  }

  if (deletion_cb_) {
    std::move(deletion_cb_).Run();
  }
}

void OpenscreenSessionHost::AsyncInitialize(
    AsyncInitializedCallback initialized_cb) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  initialized_cb_ = std::move(initialized_cb);
  if (!gpu_) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&OpenscreenSessionHost::OnAsyncInitialized,
                       weak_factory_.GetWeakPtr(), SupportedProfiles{}));
    return;
  }

  gpu_->CreateVideoEncodeAcceleratorProvider(
      vea_provider_.BindNewPipeAndPassReceiver());
  vea_provider_->GetVideoEncodeAcceleratorSupportedProfiles(base::BindOnce(
      &OpenscreenSessionHost::OnAsyncInitialized, weak_factory_.GetWeakPtr()));
}

void OpenscreenSessionHost::OnNegotiated(
    const openscreen::cast::SenderSession* session,
    openscreen::cast::SenderSession::ConfiguredSenders senders,
    Recommendations capture_recommendations) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const PendingOfferMode negotiated_mode =
      std::exchange(pending_offer_mode_, PendingOfferMode::kNone);
  const bool remoting_offer_cancelled =
      std::exchange(remoting_offer_cancelled_, false);
  offering_fallback_codecs_ = false;
  if (state_ == State::kStopped) {
    return;
  }

  if (negotiated_mode == PendingOfferMode::kRemoting &&
      remoting_offer_cancelled) {
    // The receiver accepted a remoting OFFER that the source cancelled while
    // it was in flight, so the receiver is in remoting mode. Drop the
    // remoting `senders` and negotiate mirroring again.
    StopStreaming();
    NegotiateMirroring();
    return;
  }

  base::UmaHistogramEnumeration("CastStreaming.Sender.Dscp.Outcome",
                                GetDscpOutcome(senders));

  const media::AudioCodec audio_codec =
      media::cast::ToAudioCodec(senders.audio_config.codec);
  const media::VideoCodec video_codec =
      media::cast::ToVideoCodec(senders.video_config.codec);

  std::optional<FrameSenderConfig> audio_config;
  if (last_offered_audio_config_ && senders.audio_sender) {
    base::UmaHistogramEnumeration("CastStreaming.Sender.Audio.NegotiatedCodec",
                                  audio_codec);
    if (!last_offered_audio_config_->is_remoting()) {
      CHECK_EQ(last_offered_audio_config_->audio_codec(), audio_codec);
    }
    audio_config = last_offered_audio_config_;
  }

  std::optional<FrameSenderConfig> video_config;
  if (senders.video_sender) {
    base::UmaHistogramEnumeration("CastStreaming.Sender.Video.NegotiatedCodec",
                                  video_codec);

    for (const FrameSenderConfig& config : last_offered_video_configs_) {
      // Since we only offer one configuration per codec, we can determine which
      // config was selected by simply checking its codec. For remoting, we
      // only offer one "unknown" config.
      if (config.video_codec() == video_codec || config.is_remoting()) {
        video_config = config;
        break;
      }
    }
    CHECK(video_config);

    // Ultimately used by the video encoder that executes on the video encode
    // thread to determine how many threads should be used to encode video
    // content.
    video_config->video_codec_params.value().number_of_encode_threads =
        NumberOfEncodeThreads();
  }

  // NOTE: the CastEnvironment and its associated threads should only be
  // instantiated once.
  const bool initially_starting_session = !cast_environment_;
  if (initially_starting_session) {
    auto audio_encode_thread = base::ThreadPool::CreateSingleThreadTaskRunner(
        {base::TaskPriority::USER_BLOCKING,
         base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN},
        base::SingleThreadTaskRunnerThreadMode::DEDICATED);
    auto video_encode_thread = base::ThreadPool::CreateSingleThreadTaskRunner(
        {base::TaskPriority::USER_BLOCKING,
         base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN,
         base::WithBaseSyncPrimitives(), base::MayBlock()},
        base::SingleThreadTaskRunnerThreadMode::DEDICATED);
    cast_environment_ = base::MakeRefCounted<media::cast::CastEnvironment>(
        *base::DefaultTickClock::GetInstance(),
        base::SingleThreadTaskRunner::GetCurrentDefault(),
        std::move(audio_encode_thread), std::move(video_encode_thread),
        std::move(deletion_cb_));
  }

  StopStreaming();

  if (negotiated_mode == PendingOfferMode::kRemoting) {
    state_ = State::kRemoting;
    CHECK(media_remoter_);
    CHECK(!audio_config || audio_config->is_remoting());
    CHECK(!video_config || video_config->is_remoting());

    remoting_stream_data_ = std::make_unique<RemotingStreamData>(
        std::move(senders.audio_sender), std::move(senders.video_sender),
        std::move(audio_config), std::move(video_config));
    media_remoter_->OnRemotingStarted();
    if (session_params_.is_remote_playback) {
      remote_playback_start_timer_.Stop();
    }
    return;
  }

  state_ = State::kMirroring;

  SetConstraints(capture_recommendations, audio_config, video_config);
  if (senders.audio_sender) {
    audio_sender_ = std::make_unique<media::cast::AudioSender>(
        cast_environment_, *audio_config,
        base::BindOnce(&OpenscreenSessionHost::OnAudioEncoderStatus,
                       weak_factory_.GetWeakPtr(), *audio_config),
        std::move(senders.audio_sender));
    CHECK(!audio_capturing_callback_);
    StartCapturingAudio();
  }

  if (senders.video_sender) {
    if (!first_mirroring_video_codec_) {
      first_mirroring_video_codec_ = video_codec;
    }

    mojo::PendingRemote<media::mojom::VideoEncoderMetricsProvider>
        metrics_provider_pending_remote;
    resource_provider_->GetVideoEncoderMetricsProvider(
        metrics_provider_pending_remote.InitWithNewPipeAndPassReceiver());

    // We cannot reasonably use a hardware encoder if there is no GPU, and can
    // attempt to fallback to software (if available).
    if (video_config->use_hardware_encoder && !gpu_) {
      video_config->use_hardware_encoder = false;
    }

    media::GpuVideoAcceleratorFactories* gpu_factories = nullptr;
    if (video_config->use_hardware_encoder) {
      gpu_factories_factory_ = MirroringGpuFactoriesFactory::Create(
          cast_environment_, *gpu_,
          base::BindPostTask(
              base::SingleThreadTaskRunner::GetCurrentDefault(),
              base::BindOnce(&OpenscreenSessionHost::OnGpuFactoryContextLost,
                             weak_factory_.GetWeakPtr(), *video_config)));
      if (gpu_factories_factory_.has_value()) {
        gpu_factories = &(gpu_factories_factory_.value()->GetInstance());
      } else {
        // The GPU channel could not be established, so fall back to software
        // encoding.
        video_config->use_hardware_encoder = false;
      }
    }

    auto video_encoder = media::cast::VideoEncoder::Create(
        cast_environment_, *video_config,
        base::MakeRefCounted<media::MojoVideoEncoderMetricsProviderFactory>(
            media::mojom::VideoEncoderUseCase::kCastMirroring,
            std::move(metrics_provider_pending_remote))
            ->CreateVideoEncoderMetricsProvider(),
        base::BindRepeating(&OpenscreenSessionHost::OnVideoEncoderStatus,
                            weak_factory_.GetWeakPtr(), *video_config),
        gpu_factories);

    auto video_sender = std::make_unique<media::cast::VideoSender>(
        std::move(video_encoder), cast_environment_, *video_config,
        std::move(senders.video_sender),
        base::BindRepeating(&OpenscreenSessionHost::SetTargetPlayoutDelay,
                            weak_factory_.GetWeakPtr()),
        base::BindRepeating(&OpenscreenSessionHost::ProcessFeedback,
                            weak_factory_.GetWeakPtr()),
        // This is safe since it is only called synchronously and we own
        // the video sender instance.
        base::BindRepeating(&OpenscreenSessionHost::GetVideoNetworkBandwidth,
                            base::Unretained(this)));
    RecordBandwidthMetrics();
    video_sender_ = std::move(video_sender);
    video_timestamp_offset_.reset();
    num_video_frames_dropped_ = 0;
    usable_bandwidth_before_backoff_ = 0;
    refresh_interval_ = mirror_settings_.refresh_interval();
    expecting_a_refresh_frame_ = false;
    if (refresh_interval_.is_positive()) {
      refresh_timer_.Start(FROM_HERE, refresh_interval_, this,
                           &OpenscreenSessionHost::OnRefreshTimerFired);
    }

    // Have a new video encoder, so it has not been initialized yet.
    has_video_encoder_been_initialized_ = false;

    logger_.LogInfo(base::StringPrintf(
        "Created video sender with refresh interval of %d ms",
        static_cast<int>(refresh_interval_.InMilliseconds())));

    // First, try pausing the capture client. This is necessary to update the
    // callback to use our new `video_sender_` instance.
    PauseCapturingVideo();

    // Then, try resuming capture. If it fails, then we need to start a new
    // capture client.
    if (!TryResumeCapturingVideo()) {
      StartCapturingVideo();
    }
  }

  if (media_remoter_) {
    if (switching_tab_source_) {
      media_remoter_->OnSourceChanged();
    }
    media_remoter_->OnReadyForRemoting();
  }

  switching_tab_source_ = false;

  if (initially_starting_session) {
    if (session_params_.is_remote_playback) {
      // Initialize `media_remoter_` without capabilities for Remote Playback
      // Media Source.
      openscreen::cast::RemotingCapabilities capabilities;
      InitMediaRemoter(capabilities);
      // Hold off video and audio streaming while waiting for the session to
      // switch to Remoting.
      PauseCapturingVideo();
      StopCapturingAudio();
      remote_playback_start_timer_.Start(
          FROM_HERE, kStartRemotePlaybackTimeOut,
          base::BindOnce(&OpenscreenSessionHost::OnRemotingStartTimeout,
                         weak_factory_.GetWeakPtr()));
    } else {
      // We should only request capabilities once, in order to avoid
      // instantiating the media remoter multiple times.
      session_->RequestCapabilities();
    }
    if (observer_) {
      observer_->DidStart();
    }
  }

  logger_.LogInfo(base::StringPrintf(
      "negotiated a new %s session. audio codec=%s, video codec=%s (%s)",
      (state_ == State::kRemoting ? "remoting" : "mirroring"),
      (audio_config ? media::GetCodecName(audio_config->audio_codec()).c_str()
                    : "none"),
      (video_config ? media::GetCodecName(video_config->video_codec()).c_str()
                    : "none"),
      (video_config
           ? (video_config->use_hardware_encoder ? "hardware" : "software")
           : "n/a")));
}

void OpenscreenSessionHost::OnCapabilitiesDetermined(
    const openscreen::cast::SenderSession* session,
    openscreen::cast::RemotingCapabilities capabilities) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK_EQ(session_.get(), session);

  // This method should only be called once, in order to avoid issues with
  // multiple media remoters getting instantiated and attempting to fulfill the
  // mojom interface. Generally speaking, receivers do not update their remoting
  // capabilities during a single session.
  CHECK(!media_remoter_);
  if (state_ == State::kStopped) {
    return;
  }

  receiver_hevc_support_ =
      std::ranges::contains(capabilities.video,
                            openscreen::cast::VideoCapability::kHevc)
          ? ReceiverHevcSupport::kSupported
          : ReceiverHevcSupport::kNotSupported;

  InitMediaRemoter(capabilities);
}

void OpenscreenSessionHost::OnError(
    const openscreen::cast::SenderSession* session,
    const openscreen::Error& error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  switch (error.code()) {
    case openscreen::Error::Code::kAnswerTimeout:
      ReportAndLogError(SessionError::ANSWER_TIME_OUT, error.ToString());
      return;

    case openscreen::Error::Code::kInvalidAnswer:
      ReportAndLogError(SessionError::ANSWER_NOT_OK, error.ToString());
      return;

    case openscreen::Error::Code::kNoStreamSelected: {
      const bool should_send_fallback_offer =
          pending_offer_mode_ == PendingOfferMode::kMirroring &&
          !offering_fallback_codecs_ &&
          base::FeatureList::IsEnabled(
              mirroring::features::kCastStreamingOfferHardwareFirst);
      if (should_send_fallback_offer) {
        logger_.LogInfo(
            "No stream selected for ideal, hardware-accelerated codecs. "
            "Attempting fallback to software codecs.");
        offering_fallback_codecs_ = true;
        NegotiateMirroring();
        return;
      }
      ReportAndLogError(SessionError::ANSWER_NO_AUDIO_OR_VIDEO,
                        error.ToString());
      return;
    }

    // If remoting is not supported, the session will continue but
    // OnCapabilitiesDetermined() will never be called and the media remoter
    // will not be set up. If this error occurs while attempting to start
    // remoting, report the error so that the session can fallback to
    // mirroring.
    case openscreen::Error::Code::kRemotingNotSupported:
      if (pending_offer_mode_ == PendingOfferMode::kRemoting) {
        ReportAndLogError(SessionError::ANSWER_NOT_OK, error.ToString());
        return;
      }
      logger_.LogInfo(base::StrCat(
          {"Remoting is disabled for this session. error=", error.ToString()}));
      return;

    case openscreen::Error::Code::kSessionInactivityTimeout:
      ReportAndLogError(SessionError::OPENSCREEN_SESSION_INACTIVITY_TIMEOUT,
                        error.ToString());
      return;

    case openscreen::Error::Code::kJsonParseError:
    case openscreen::Error::Code::kParseError:
    case openscreen::Error::Code::kUnknownMessageType:
    case openscreen::Error::Code::kCastV2InvalidMessage:
    case openscreen::Error::Code::kParameterInvalid:
      ReportAndLogError(SessionError::OPENSCREEN_MESSAGE_PARSE_ERROR,
                        error.ToString());
      return;

    // Default behavior is to report a generic Open Screen session error.
    default:
      ReportAndLogError(SessionError::OPENSCREEN_SESSION_ERROR,
                        error.ToString());
      return;
  }
}

void OpenscreenSessionHost::RequestRefreshFrame() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (video_capture_client_) {
    video_capture_client_->RequestRefreshFrame();
  }
}

void OpenscreenSessionHost::InsertVideoFrame(
    scoped_refptr<media::VideoFrame> video_frame) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  DCHECK(video_frame);
  if (!video_sender_) {
    return;
  }
  if (!video_frame->metadata().reference_time) {
    ReportAndLogError(SessionError::RTP_STREAM_ERROR,
                      "Missing REFERENCE_TIME.");
    return;
  }
  if (!video_timestamp_offset_) {
    video_timestamp_offset_ = video_frame->timestamp();
  }
  video_frame->set_timestamp(video_frame->timestamp() -
                             *video_timestamp_offset_);
  expecting_a_refresh_frame_ = false;
  if (video_frame_observer_for_testing_) {
    video_frame_observer_for_testing_.Run(*video_frame);
  }
  base::TimeTicks reference_time = *video_frame->metadata().reference_time;
  video_sender_->InsertRawVideoFrame(std::move(video_frame), reference_time);
  if (refresh_interval_.is_positive()) {
    refresh_timer_.Reset();
  }
}

void OpenscreenSessionHost::OnRefreshTimerFired() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (expecting_a_refresh_frame_) {
    refresh_timer_.Stop();
    return;
  }
  expecting_a_refresh_frame_ = true;
  RequestRefreshFrame();
}

// MediaRemoter::Client overrides.
void OpenscreenSessionHost::ConnectToRemotingSource(
    mojo::PendingRemote<media::mojom::Remoter> remoter,
    mojo::PendingReceiver<media::mojom::RemotingSource> receiver) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  resource_provider_->ConnectToRemotingSource(std::move(remoter),
                                              std::move(receiver));
}

void OpenscreenSessionHost::StartRemoting() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(media_remoter_);
  CHECK_EQ(State::kMirroring, state_);
  NegotiateRemoting();
}

void OpenscreenSessionHost::StopRemoting(
    media::mojom::RemotingStopReason reason) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  logger_.LogInfo(base::StrCat(
      {"media remoter stopped remoting. reason=", base::ToString(reason)}));
  if (state_ != State::kRemoting &&
      pending_offer_mode_ != PendingOfferMode::kRemoting) {
    return;
  }

  // A remoting OFFER that is in flight cannot be recalled. Keep mirroring and
  // wait: OnNegotiated() or ReportAndLogError() finishes the cancellation when
  // the receiver replies or the OFFER times out. Remote Playback has no
  // mirroring to keep, so it does not wait.
  if (pending_offer_mode_ == PendingOfferMode::kRemoting &&
      !session_params_.is_remote_playback) {
    remoting_offer_cancelled_ = true;
    if (observer_) {
      observer_->OnRemotingStateChanged(false);
    }
    return;
  }

  StopRemotingAndMaybeResumeMirroring();
}

std::unique_ptr<media::mojom::RemotingDataStreamSender>
OpenscreenSessionHost::CreateRemotingDataStreamSender(
    bool is_audio,
    mojo::ScopedDataPipeConsumerHandle pipe,
    mojo::PendingReceiver<media::mojom::RemotingDataStreamSender> receiver,
    base::OnceClosure error_callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!remoting_stream_data_) {
    return nullptr;
  }
  auto& config = is_audio ? remoting_stream_data_->audio_config
                          : remoting_stream_data_->video_config;
  auto& sender = is_audio ? remoting_stream_data_->audio_sender
                          : remoting_stream_data_->video_sender;

  if (!config || !config->is_remoting() || !sender) {
    return nullptr;
  }

  return std::make_unique<RemotingSender>(
      cast_environment_, std::move(sender), *config, std::move(pipe),
      std::move(receiver), std::move(error_callback));
}

void OpenscreenSessionHost::SwitchSourceTab() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // The session can stop on its own (e.g. on a capture error) before the
  // browser's switch request arrives. There is nothing to switch in that case.
  if (state_ == State::kStopped) {
    return;
  }

  if (observer_) {
    observer_->OnSourceChanged();
  }

  if (state_ == State::kRemoting ||
      pending_offer_mode_ == PendingOfferMode::kRemoting) {
    switching_tab_source_ = true;
    video_capture_client_.reset();
    media_remoter_->OnRemotingStopped(
        media::mojom::RemotingStopReason::LOCAL_PLAYBACK);
    StopRemotingAndMaybeResumeMirroring();
    return;
  }

  if (state_ != State::kMirroring) {
    // Still negotiating; capture will start with the new source.
    return;
  }

  // Switch video source tab.
  if (video_capture_client_) {
    mojo::PendingRemote<media::mojom::VideoCaptureHost> video_host;
    resource_provider_->GetVideoCaptureHost(
        video_host.InitWithNewPipeAndPassReceiver());
    video_capture_client_->SwitchVideoCaptureHost(std::move(video_host));
  }

  // Switch audio source tab. The browser closes the old tab's audio stream
  // when it switches the source, so the old capturer may already have queued a
  // capture error. Replace the capturer; StopCapturingAudio() drops any such
  // stale error.
  if (audio_input_device_) {
    StopCapturingAudio();
    StartCapturingAudio();
  }

  if (media_remoter_) {
    media_remoter_->OnSourceChanged();
  }
}

void OpenscreenSessionHost::OnAsyncInitialized(
    const SupportedProfiles& profiles) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  async_initialized_ = true;
  if (profiles.empty()) {
    // HW encoding is not supported.
    gpu_.reset();
  } else {
    supported_profiles_ = profiles;
  }

  CHECK_EQ(state_, State::kInitializing);
  state_ = State::kMirroring;

  NegotiateMirroring();
  if (!initialized_cb_.is_null()) {
    std::move(initialized_cb_).Run();
  }
}

void OpenscreenSessionHost::ReportAndLogError(SessionError error,
                                              std::string message) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  session_errors_.push_back(error);
  base::UmaHistogramEnumeration("MediaRouter.MirroringService.SessionError",
                                error);
  logger_.LogError(error, message);

  // An ANSWER error can only belong to the OFFER that is in flight. If that is
  // a remoting OFFER, the start of remoting failed. The remoter ignores the
  // failure if the source already cancelled the start.
  if (pending_offer_mode_ == PendingOfferMode::kRemoting &&
      IsAnswerError(error)) {
    media_remoter_->OnRemotingStartFailed();
    StopRemotingAndMaybeResumeMirroring();
    return;
  }

  // Report the error and stop this session.
  if (observer_) {
    observer_->OnError(error);
  }

  StopSession();
}

void OpenscreenSessionHost::OnAudioCaptureError(
    media::AudioCapturerSource::ErrorCode code,
    std::string message) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (code == media::AudioCapturerSource::ErrorCode::kSystemPermissions &&
      session_params_.type == SessionType::AUDIO_AND_VIDEO &&
      state_ == State::kMirroring) {
    logger_.LogError(SessionError::AUDIO_CAPTURE_ERROR,
                     base::StrCat({"Audio capture permission denied; "
                                   "renegotiating as video-only. ",
                                   message}));
    session_params_.type = SessionType::VIDEO_ONLY;
    StopStreaming();
    if (pending_offer_mode_ == PendingOfferMode::kNone) {
      NegotiateMirroring();
    }
    return;
  }
  ReportAndLogError(SessionError::AUDIO_CAPTURE_ERROR, std::move(message));
}

void OpenscreenSessionHost::StopStreaming() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  logger_.LogInfo(
      base::StrCat({"stopped streaming. state=",
                    base::NumberToString(static_cast<int>(state_))}));

  if (!session_) {
    return;
  }

  StopCapturingAudio();
  PauseCapturingVideo();
  audio_sender_.reset();
  RecordBandwidthMetrics();
  if (video_sender_) {
    completed_video_metrics_.push_back(video_sender_->ComputeSessionMetrics());
  }
  // Both deletions run on the video thread. Queue the encoder's deletion
  // first since it holds a raw pointer to the GPU factories.
  video_sender_.reset();
  gpu_factories_factory_.reset();
  video_timestamp_offset_.reset();
  refresh_timer_.Stop();
  remoting_stream_data_.reset();
}

void OpenscreenSessionHost::StopSession() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  logger_.LogInfo(
      base::StrCat({"stopped session. state=",
                    base::NumberToString(static_cast<int>(state_))}));
  if (state_ == State::kStopped) {
    return;
  }

  state_ = State::kStopped;
  pending_offer_mode_ = PendingOfferMode::kNone;
  remoting_offer_cancelled_ = false;
  offering_fallback_codecs_ = false;
  StopStreaming();
  RecordHevcEligibleMetrics();

  bandwidth_update_timer_.Stop();

  // Notes on order: the media remoter needs to deregister itself from the
  // message dispatcher, which then needs to deregister from the resource
  // provider.
  media_remoter_.reset();
  rpc_dispatcher_.reset();
  video_capture_client_.reset();
  resource_provider_.reset();
  gpu_.reset();

  // The session must be reset after all references to it are removed.
  session_.reset();

  weak_factory_.InvalidateWeakPtrs();
  audio_capture_weak_factory_.InvalidateWeakPtrs();

  if (observer_) {
    observer_->DidStop();
    observer_.reset();
  }
}

void OpenscreenSessionHost::SetConstraints(
    const Recommendations& recommendations,
    std::optional<media::cast::FrameSenderConfig>& audio_config,
    std::optional<media::cast::FrameSenderConfig>& video_config) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const auto& audio = recommendations.audio;
  const auto& video = recommendations.video;

  if (video_config) {
    // We use pixels instead of comparing width and height to allow for
    // differences in aspect ratio.
    const uint64_t current_pixels = mirror_settings_.max_resolution().Area64();
    const uint64_t recommended_pixels =
        base::ClampMul(static_cast<uint64_t>(video.maximum.width),
                       static_cast<uint64_t>(video.maximum.height));
    // Prioritize the stricter of the sender's and receiver's constraints.
    if (recommended_pixels < current_pixels) {
      // The resolution constraints here are used to generate the
      // media::VideoCaptureParams below.
      mirror_settings_.SetMaxResolutionConstraints(
          gfx::Size(video.maximum.width, video.maximum.height));
    }
    video_config->min_bitrate =
        std::max(video_config->min_bitrate,
                 base::checked_cast<uint32_t>(video.bit_rate_limits.minimum));
    video_config->max_bitrate =
        std::min(video_config->max_bitrate,
                 base::checked_cast<uint32_t>(video.bit_rate_limits.maximum));
    video_config->start_bitrate =
        std::clamp(video_config->start_bitrate, video_config->min_bitrate,
                   video_config->max_bitrate);
    video_config->min_playout_delay =
        std::min(video_config->max_playout_delay,
                 base::Milliseconds(video.max_delay.count()));
    // Most Cast receivers (including Android TV and CastLite) omit both
    // `display` and `constraints` in `ANSWER`, leaving `recommendations.video`
    // at Open Screen's 30 FPS default even after accepting a 60 FPS stream
    // offer. Only clamp when the receiver reported non-default video
    // recommendations with a positive frame rate (ignoring omitted
    // `display.dimensions.frameRate`, which defaults to 0).
    const bool has_video_recommendations =
        video != openscreen::cast::capture_recommendations::Video{};
    const double recommended_frame_rate =
        static_cast<double>(video.maximum.frame_rate);
    if (has_video_recommendations && recommended_frame_rate > 0.0) {
      video_config->max_frame_rate =
          std::min(video_config->max_frame_rate, recommended_frame_rate);
      // Prioritize the stricter of the sender's and receiver's frame rate
      // constraints so video capture matches the negotiated sender and encoder
      // frame rate.
      mirror_settings_.set_max_frame_rate(std::min(
          mirror_settings_.max_frame_rate(), video_config->max_frame_rate));
    }

    // TODO(crbug.com/1363512): Remove support for sender side letterboxing.
    if (session_params_.force_letterboxing) {
      mirror_settings_.SetSenderSideLetterboxingEnabled(true);
    } else {
      // Enable sender-side letterboxing if the receiver specifically does not
      // opt-in to variable aspect ratio video.
      mirror_settings_.SetSenderSideLetterboxingEnabled(
          !video.supports_scaling);
    }
  }

  if (audio_config) {
    audio_config->min_bitrate =
        std::max(audio_config->min_bitrate,
                 base::checked_cast<uint32_t>(audio.bit_rate_limits.minimum));
    audio_config->max_bitrate =
        std::min(audio_config->max_bitrate,
                 base::checked_cast<uint32_t>(audio.bit_rate_limits.maximum));
    audio_config->start_bitrate =
        std::clamp(audio_config->start_bitrate, audio_config->min_bitrate,
                   audio_config->max_bitrate);
    audio_config->max_playout_delay =
        std::min(audio_config->max_playout_delay,
                 base::Milliseconds(audio.max_delay.count()));
    audio_config->min_playout_delay =
        std::min(audio_config->max_playout_delay,
                 base::Milliseconds(audio.max_delay.count()));
    // Currently, Chrome only supports stereo, so audio.max_channels is ignored.
  }
}

void OpenscreenSessionHost::CreateAudioStream(
    mojo::PendingRemote<mojom::AudioStreamCreatorClient> client,
    const media::AudioParameters& params,
    uint32_t shared_memory_count) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  resource_provider_->CreateAudioStream(std::move(client), params,
                                        shared_memory_count);
}

void OpenscreenSessionHost::OnAudioEncoderStatus(
    const FrameSenderConfig& config,
    OperationalStatus status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(config.is_audio());
  const char* error_message = AsErrorMessage(status);
  if (error_message) {
    ReportAndLogError(SessionError::ENCODING_ERROR, error_message);
  }
}

void OpenscreenSessionHost::OnVideoEncoderStatus(
    const FrameSenderConfig& config,
    OperationalStatus status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(config.is_video());
  switch (status) {
    case OperationalStatus::STATUS_UNINITIALIZED:
      break;

    case OperationalStatus::STATUS_CODEC_REINIT_PENDING:
      PauseCapturingVideo();
      break;

    case OperationalStatus::STATUS_INITIALIZED: {
      if (has_video_encoder_been_initialized_ && state_ != State::kStopped) {
        TryResumeCapturingVideo();
      }
      has_video_encoder_been_initialized_ = true;
      break;
    }

    default:
      // If we used a hardware encoder and it failed, try falling back to the
      // default 30 FPS before denylisting the codec. Hardware encoding at
      // 30 FPS is preferred over falling back to software at 60 FPS.
      if (config.use_hardware_encoder) {
        CHECK_EQ(state_, State::kMirroring);
        if (MaybeFallbackHardwareFrameRate(config, status)) {
          return;
        }
        MaybeDenylistHardwareCodecAndRenegotiate(config.video_codec());
        return;
      }

      ReportAndLogError(SessionError::ENCODING_ERROR, AsErrorMessage(status));
      break;
  }
}

void OpenscreenSessionHost::OnGpuFactoryContextLost(
    const media::cast::FrameSenderConfig& config) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // If we used a hardware encoder and it failed, denylist it for the rest
  // of the browsing session and try renegotiating.
  CHECK(config.use_hardware_encoder);
  CHECK_EQ(state_, State::kMirroring);

  base::UmaHistogramEnumeration(
      "MediaRouter.MirroringService.GpuFactoryContextLost",
      config.video_codec());

  MaybeDenylistHardwareCodecAndRenegotiate(config.video_codec());
}

void OpenscreenSessionHost::SetTargetPlayoutDelay(
    base::TimeDelta playout_delay) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  bool playout_delay_was_updated = false;
  if (audio_sender_ &&
      audio_sender_->GetTargetPlayoutDelay() != playout_delay) {
    audio_sender_->SetTargetPlayoutDelay(playout_delay);
    playout_delay_was_updated = true;
  }

  if (video_sender_ &&
      video_sender_->GetTargetPlayoutDelay() != playout_delay) {
    video_sender_->SetTargetPlayoutDelay(playout_delay);
    playout_delay_was_updated = true;
  }

  if (playout_delay_was_updated) {
    logger_.LogInfo(base::StrCat(
        {"Updated target playout delay to ",
         base::NumberToString(playout_delay.InMilliseconds()), "ms"}));
  }
}

void OpenscreenSessionHost::ProcessFeedback(
    const media::VideoCaptureFeedback& feedback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (video_capture_client_) {
    video_capture_client_->ProcessFeedback(feedback);
  }
}

int OpenscreenSessionHost::GetEstimatedNetworkBandwidthForTesting() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return session_ ? session_->GetEstimatedNetworkBandwidth() : 0;
}

uint32_t OpenscreenSessionHost::GetVideoNetworkBandwidthForTesting() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return GetVideoNetworkBandwidth();
}

uint32_t OpenscreenSessionHost::GetVideoEncoderBitrateForTesting() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return video_sender_ ? video_sender_->GetEncoderBitrate() : 0;
}

std::optional<int> OpenscreenSessionHost::GetVideoFramesDroppedForTesting()
    const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!video_sender_) {
    return std::nullopt;
  }
  return video_sender_->GetFramesDropped();
}

std::optional<int>
OpenscreenSessionHost::GetVideoFramesDroppedByEncoderForTesting() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!video_sender_) {
    return std::nullopt;
  }
  return video_sender_->GetFramesDroppedByEncoder();
}

void OpenscreenSessionHost::SetVideoFrameObserverForTesting(
    VideoFrameObserver observer) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  video_frame_observer_for_testing_ = std::move(observer);
}

uint32_t OpenscreenSessionHost::GetVideoNetworkBandwidth() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (audio_sender_) {
    const uint32_t audio_bitrate = audio_sender_->GetEncoderBitrate();
    return usable_bandwidth_ > audio_bitrate ? usable_bandwidth_ - audio_bitrate
                                             : 0;
  }
  return usable_bandwidth_;
}

void OpenscreenSessionHost::UpdateBandwidthEstimate() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  UpdateBandwidthEstimate(session_->GetEstimatedNetworkBandwidth());
}

void OpenscreenSessionHost::UpdateBandwidthEstimate(
    const int bandwidth_estimate) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!video_sender_) {
    return;
  }
  if (first_video_bandwidth_update_time_.is_null()) {
    first_video_bandwidth_update_time_ = base::TimeTicks::Now();
  }

  const int current_frames_dropped = GetCongestionFrameDrops(*video_sender_);
  // `current_frames_dropped` is cumulative for the lifetime of `video_sender_`,
  // so `!is_congested` means zero frames were dropped since the last update.
  CHECK_GE(current_frames_dropped, num_video_frames_dropped_);
  const bool is_congested = current_frames_dropped > num_video_frames_dropped_;
  num_video_frames_dropped_ = current_frames_dropped;

  // Nothing to do yet.
  if (bandwidth_estimate <= 0) {
    return;
  }

  const BandwidthBackoffParams params = GetBandwidthBackoffParams();

  // Don't ever try to use *all* of the network bandwidth! However, don't go
  // below the absolute minimum requirement either.
  const uint32_t usable_bandwidth = std::max<uint32_t>(
      params.good_network_citizen_factor * bandwidth_estimate,
      kMinRequiredBitrate);

  const uint32_t prev_usable_bandwidth = usable_bandwidth_;
  const bool was_recovering =
      usable_bandwidth_ < usable_bandwidth_before_backoff_;
  const bool gradual_backoff_enabled = base::FeatureList::IsEnabled(
      features::kCastStreamingGradualBandwidthBackoff);
  if (gradual_backoff_enabled) {
    UpdateBandwidthGradualBackoff(is_congested, usable_bandwidth);
  } else {
    UpdateBandwidthLegacy(is_congested, usable_bandwidth);
  }

  if (usable_bandwidth_ < prev_usable_bandwidth) {
    ++num_bandwidth_reductions_;
  }

  if (VLOG_IS_ON(2)) {
    const char* mode = "holding";
    if (is_congested && usable_bandwidth_ <= prev_usable_bandwidth) {
      mode = "backing off";
    } else if (usable_bandwidth_ > prev_usable_bandwidth) {
      mode = (gradual_backoff_enabled && was_recovering) ? "recovering"
                                                         : "post-recovery";
    }
    const double factor =
        prev_usable_bandwidth > 0
            ? static_cast<double>(usable_bandwidth_) / prev_usable_bandwidth
            : 1.0;

    VLOG(2) << ": updated available bandwidth to " << usable_bandwidth_ << "/"
            << bandwidth_estimate << " ("
            << static_cast<int>(static_cast<float>(usable_bandwidth_) * 100 /
                                bandwidth_estimate)
            << "%, experiment="
            << (gradual_backoff_enabled ? "GradualBandwidthBackoff" : "Legacy")
            << ", mode=" << mode << ", factor=" << factor << ").";
  }
}

void OpenscreenSessionHost::UpdateBandwidthLegacy(bool is_congested,
                                                  uint32_t usable_bandwidth) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const double conservative_increase =
      std::clamp(features::kCastStreamingConservativeIncrease.Get(), 1.0, 4.0);

  // Legacy behavior: increase conservatively, but snap straight down to the
  // estimate when video frames are being dropped.
  if (usable_bandwidth > usable_bandwidth_) {
    usable_bandwidth_ = std::min<uint32_t>(
        usable_bandwidth_ * conservative_increase, usable_bandwidth);
  } else if (is_congested) {
    CHECK_LE(usable_bandwidth, usable_bandwidth_);
    usable_bandwidth_ = usable_bandwidth;
  }
  // Otherwise (`!is_congested && usable_bandwidth <= usable_bandwidth_`), leave
  // `usable_bandwidth_` unchanged. Open Screen's bandwidth estimate is based on
  // the current send rate, which drops during idle or static-screen periods
  // even when the network is not congested. Without frame drops, a lower
  // estimate does not indicate congestion and must not reduce the usable
  // bandwidth.
}

void OpenscreenSessionHost::UpdateBandwidthGradualBackoff(
    bool is_congested,
    uint32_t usable_bandwidth) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const BandwidthBackoffParams params = GetBandwidthBackoffParams();

  if (is_congested) {
    // The bandwidth estimate is based on what is currently being sent, so a
    // low estimate is not, on its own, evidence of congestion. For example,
    // while the screen is static very little data is sent. Only reduce the
    // usable bandwidth when video frames are being dropped.
    //
    // Back off multiplicatively, toward the estimate, rather than snapping to
    // it: a single dropped frame should not discard most of the bandwidth.
    // By default, each update reduces the usable bandwidth by between 15% and
    // 50%.
    const uint32_t backed_off_bandwidth = std::clamp<uint32_t>(
        usable_bandwidth, usable_bandwidth_ * params.min_backoff_factor,
        usable_bandwidth_ * params.max_backoff_factor);

    // Remember the level that was in use before backing off, so it can be
    // quickly recovered once the congestion clears. If congestion happens
    // again while recovering, the previous level was not sustainable, so only
    // recover up to the current level.
    usable_bandwidth_before_backoff_ = usable_bandwidth_;
    usable_bandwidth_ =
        std::max<uint32_t>(backed_off_bandwidth, kMinRequiredBitrate);
    CHECK_LE(usable_bandwidth_, usable_bandwidth_before_backoff_);
  } else if (usable_bandwidth > usable_bandwidth_) {
    // Quickly recover to the level that was in use before the last backoff,
    // and then continue to increase conservatively.
    const bool is_recovering =
        usable_bandwidth_ < usable_bandwidth_before_backoff_;
    uint32_t increased_bandwidth =
        usable_bandwidth_ * (is_recovering ? params.fast_recovery_increase
                                           : params.conservative_increase);
    if (is_recovering) {
      increased_bandwidth = std::min(
          increased_bandwidth,
          std::max<uint32_t>(usable_bandwidth_before_backoff_,
                             usable_bandwidth_ * params.conservative_increase));
    }
    usable_bandwidth_ = std::min(increased_bandwidth, usable_bandwidth);
  }
  // Otherwise (`!is_congested && usable_bandwidth <= usable_bandwidth_`), leave
  // `usable_bandwidth_` unchanged: without frame drops, a lower estimate (such
  // as during a static screen when little data is sent) is not evidence of
  // congestion.
}

void OpenscreenSessionHost::RecordBandwidthMetrics() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!first_video_bandwidth_update_time_.is_null()) {
    const base::TimeDelta duration =
        base::TimeTicks::Now() - first_video_bandwidth_update_time_;
    // A rate over a short period is too noisy to be useful.
    if (duration >= base::Minutes(1)) {
      constexpr int kMaxReductionsPerMinute =
          base::Minutes(1) / kBandwidthUpdateInterval;
      base::UmaHistogramCustomCounts(
          "CastStreaming.Sender.Video.BandwidthReductionsPerMinute",
          base::ClampRound(num_bandwidth_reductions_ /
                           (duration / base::Minutes(1))),
          1, kMaxReductionsPerMinute + 1, 50);
    }
  }
  first_video_bandwidth_update_time_ = base::TimeTicks();
  num_bandwidth_reductions_ = 0;
}

void OpenscreenSessionHost::NegotiateMirroring() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  last_offered_audio_config_ = std::nullopt;
  last_offered_video_configs_.clear();
  std::vector<openscreen::cast::AudioCaptureConfig> audio_configs;
  std::vector<openscreen::cast::VideoCaptureConfig> video_configs;

  if (session_params_.type != SessionType::VIDEO_ONLY) {
    last_offered_audio_config_ =
        mirror_settings_.GetAudioConfig(media::AudioCodec::kOpus);

    audio_configs.push_back(
        ToOpenscreenAudioConfig(*last_offered_audio_config_));
  }

  if (session_params_.type != SessionType::AUDIO_ONLY) {
    bool offered_hardware_codec = false;
    // First, check if hardware encoders are available and should be offered.
    for (auto codec : kSupportedVideoCodecs) {
      auto config = mirror_settings_.GetVideoConfig(codec);
      gfx::Size resolution = mirror_settings_.max_resolution();
      double frame_rate = config.max_frame_rate;

      if (media::cast::encoding_support::IsHardwareEnabled(
              codec, supported_profiles_, resolution)) {
        config.use_hardware_encoder = true;
        config.video_codec_params.value().codec_parameter =
            media::cast::encoding_support::GetCodecParameterString(
                codec, resolution, frame_rate);
        last_offered_video_configs_.push_back(config);
        video_configs.push_back(ToOpenscreenVideoConfig(config));
        offered_hardware_codec = true;
      }
    }

    const bool should_offer_software =
        !base::FeatureList::IsEnabled(
            mirroring::features::kCastStreamingOfferHardwareFirst) ||
        offering_fallback_codecs_ || !offered_hardware_codec;

    if (should_offer_software) {
      for (auto codec : kSupportedVideoCodecs) {
        auto config = mirror_settings_.GetVideoConfig(codec);
        gfx::Size resolution = mirror_settings_.max_resolution();
        double frame_rate = config.max_frame_rate;

        if (!media::cast::encoding_support::IsHardwareEnabled(
                codec, supported_profiles_, resolution) &&
            media::cast::encoding_support::IsSoftwareEnabled(codec)) {
          config.video_codec_params.value().codec_parameter =
              media::cast::encoding_support::GetCodecParameterString(
                  codec, resolution, frame_rate);
          last_offered_video_configs_.push_back(config);
          video_configs.push_back(ToOpenscreenVideoConfig(config));
        }
      }
    }
  }

  CHECK(!audio_configs.empty() || !video_configs.empty());
  pending_offer_mode_ = PendingOfferMode::kMirroring;
  session_->Negotiate(audio_configs, video_configs);

  if (observer_) {
    observer_->OnRemotingStateChanged(false);
  }
}

void OpenscreenSessionHost::NegotiateRemoting() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  FrameSenderConfig audio_config =
      mirror_settings_.GetAudioConfig(media::AudioCodec::kUnknown);

  FrameSenderConfig video_config =
      mirror_settings_.GetVideoConfig(media::VideoCodec::kUnknown);

  last_offered_audio_config_ = audio_config;
  last_offered_video_configs_ = {video_config};
  pending_offer_mode_ = PendingOfferMode::kRemoting;
  remoting_offer_cancelled_ = false;

  session_->NegotiateRemoting(ToOpenscreenAudioConfig(audio_config),
                              ToOpenscreenVideoConfig(video_config));

  if (observer_) {
    observer_->OnRemotingStateChanged(true);
  }
}

void OpenscreenSessionHost::StopRemotingAndMaybeResumeMirroring() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Only called while remoting or while a remoting OFFER is in flight.
  CHECK(state_ == State::kRemoting ||
        pending_offer_mode_ == PendingOfferMode::kRemoting);
  pending_offer_mode_ = PendingOfferMode::kNone;
  remoting_offer_cancelled_ = false;

  // Stop session instead of switching to mirroring when in Remote Playback
  // mode.
  if (session_params_.is_remote_playback) {
    StopSession();
    return;
  }

  // If a remoting OFFER failed before OnNegotiated() transitioned `state_` to
  // `kRemoting`, mirroring is still active as long as its senders were not
  // torn down (e.g. by a tab switch or hardware encoder error).
  if (state_ == State::kMirroring && !switching_tab_source_ &&
      (audio_sender_ || video_sender_)) {
    if (observer_) {
      observer_->OnRemotingStateChanged(false);
    }
    media_remoter_->OnReadyForRemoting();
    return;
  }

  StopStreaming();
  state_ = State::kMirroring;
  NegotiateMirroring();
}

void OpenscreenSessionHost::InitMediaRemoter(
    const openscreen::cast::RemotingCapabilities& capabilities) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  rpc_dispatcher_ =
      std::make_unique<OpenscreenRpcDispatcher>(session_->session_messenger());
  media_remoter_ = std::make_unique<MediaRemoter>(
      *this,
      media::cast::ToRemotingSinkMetadata(
          capabilities, session_params_.receiver_friendly_name),
      *rpc_dispatcher_);
}

void OpenscreenSessionHost::OnRemotingStartTimeout() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (state_ == State::kRemoting) {
    return;
  }
  StopSession();
}

void OpenscreenSessionHost::StartCapturingAudio() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(!audio_capturing_callback_);
  CHECK(!audio_input_device_);

  auto encode_callback = audio_sender_->GetAsynchronousEncodeCallback();
  if (encode_callback.is_null()) {
    ReportAndLogError(SessionError::ENCODING_ERROR,
                      "Audio encoder could not be initialized.");
    return;
  }

  audio_capturing_callback_ = std::make_unique<AudioCapturingCallback>(
      std::move(encode_callback),
      base::BindPostTaskToCurrentDefault(
          base::BindOnce(&OpenscreenSessionHost::OnAudioCaptureError,
                         audio_capture_weak_factory_.GetWeakPtr())),
      observer_);

  audio_input_device_ = base::MakeRefCounted<media::AudioInputDevice>(
      std::make_unique<CapturedAudioInput>(
          base::BindRepeating(&OpenscreenSessionHost::CreateAudioStream,
                              base::Unretained(this)),
          observer_),
      media::AudioInputDevice::Purpose::kLoopback,
      media::AudioInputDevice::DeadStreamDetection::kEnabled);

  audio_input_device_->Initialize(mirror_settings_.GetAudioCaptureParams(),
                                  audio_capturing_callback_.get());
  audio_input_device_->Start();
}

void OpenscreenSessionHost::StopCapturingAudio() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (audio_input_device_) {
    audio_input_device_->Stop();
    audio_input_device_.reset();
  }
  audio_capturing_callback_.reset();
  // Drop any capture error already queued by the stopped capturer. Its stream
  // may have been closed by the browser (e.g. when it revokes capture of the
  // old source on a tab switch), which must not tear down the session.
  audio_capture_weak_factory_.InvalidateWeakPtrs();
}

media::VideoCaptureParams OpenscreenSessionHost::GetVideoCaptureParams() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  media::VideoCaptureParams capture_params =
      mirror_settings_.GetVideoCaptureParams();
  if (video_sender_) {
    const double sender_max_frame_rate = video_sender_->GetMaxFrameRate();
    if (sender_max_frame_rate > 0.0) {
      capture_params.requested_format.frame_rate =
          std::min(capture_params.requested_format.frame_rate,
                   static_cast<float>(sender_max_frame_rate));
    }
  }
  return capture_params;
}

void OpenscreenSessionHost::StartCapturingVideo() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  mojo::PendingRemote<media::mojom::VideoCaptureHost> video_host;
  resource_provider_->GetVideoCaptureHost(
      video_host.InitWithNewPipeAndPassReceiver());
  const media::VideoCaptureParams capture_params = GetVideoCaptureParams();
  video_capture_client_ = std::make_unique<VideoCaptureClient>(
      capture_params, std::move(video_host));
  logger_.LogInfo(base::StrCat(
      {"Starting VideoCaptureHost with params ", ToString(capture_params)}));

  video_capture_client_->Start(
      base::BindRepeating(&OpenscreenSessionHost::InsertVideoFrame,
                          weak_factory_.GetWeakPtr()),
      base::BindOnce(&OpenscreenSessionHost::ReportAndLogError,
                     weak_factory_.GetWeakPtr(),
                     SessionError::VIDEO_CAPTURE_ERROR,
                     "VideoCaptureClient reported an error."));
}

void OpenscreenSessionHost::PauseCapturingVideo() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (video_capture_client_) {
    video_capture_client_->Pause();
  }
}

bool OpenscreenSessionHost::TryResumeCapturingVideo() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!video_capture_client_ || !video_sender_ ||
      !video_capture_client_->CanResume()) {
    return false;
  }

  // We may be able to reuse the existing client if it has the exact same
  // capture params.
  const media::VideoCaptureParams capture_params = GetVideoCaptureParams();
  if (video_capture_client_->params() == capture_params) {
    logger_.LogInfo(
        base::StrCat({"Reusing existing VideoCaptureHost with params ",
                      ToString(capture_params)}));
    video_capture_client_->Resume(base::BindRepeating(
        &OpenscreenSessionHost::InsertVideoFrame, weak_factory_.GetWeakPtr()));
    return true;
  }
  return false;
}

network::mojom::SocketFactory* OpenscreenSessionHost::GetSocketFactory() {
  return socket_factory_.get();
}

base::DictValue OpenscreenSessionHost::GetMirroringStats() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::DictValue stats =
      stats_client_ ? stats_client_->GetStats() : base::DictValue();

  if (video_sender_) {
    base::DictValue video_stats;
    video_stats.Set("TARGET_BITRATE",
                    video_sender_->GetEncoderBitrate() / 1000.0);
    video_stats.Set("ENCODER_UTILIZATION",
                    video_sender_->GetEncoderUtilization() * 100.0);
    video_stats.Set("LOSSINESS", video_sender_->GetLossiness() * 100.0);
    video_stats.Set("FRAMES_INSERTED", video_sender_->GetFramesInserted());
    video_stats.Set("FRAMES_DROPPED", video_sender_->GetFramesDropped());
    stats.EnsureDict("video")->Merge(std::move(video_stats));
  }

  if (audio_sender_) {
    base::DictValue audio_stats;
    audio_stats.Set("FRAMES_INSERTED", audio_sender_->GetFramesInserted());
    audio_stats.Set("FRAMES_DROPPED", audio_sender_->GetFramesDropped());
    stats.EnsureDict("audio")->Merge(std::move(audio_stats));
  }

  if (async_initialized_ && session_params_.type != SessionType::AUDIO_ONLY &&
      GetHevcEligibility() == HevcEligibility::kEligible) {
    stats.Set(kHevcEligibleStatsKey, true);
  }

  return stats;
}

void OpenscreenSessionHost::SetSenderStatsForTest(
    const openscreen::cast::SenderStats& test_stats) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  stats_client_->OnStatisticsUpdated(test_stats);
}

bool OpenscreenSessionHost::MaybeFallbackHardwareFrameRate(
    const FrameSenderConfig& config,
    OperationalStatus status) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  constexpr double kDefaultMaxFrameRate =
      static_cast<double>(media::cast::kDefaultMaxFrameRate);
  if (!video_sender_ ||
      video_sender_->GetMaxFrameRate() <= kDefaultMaxFrameRate) {
    return false;
  }

  const char* error_message = AsErrorMessage(status);
  CHECK(error_message);
  logger_.LogInfo(base::StringPrintf(
      "Hardware %s encoder failed at %.0f FPS (%s). Lowering to %d FPS "
      "hardware encoding in-place.",
      media::GetCodecName(config.video_codec()).c_str(),
      video_sender_->GetMaxFrameRate(), error_message,
      static_cast<int>(media::cast::kDefaultMaxFrameRate)));
  video_sender_->SetMaxFrameRate(kDefaultMaxFrameRate);
  if (video_capture_client_) {
    video_capture_client_->RestartWithParams(
        GetVideoCaptureParams(),
        base::BindRepeating(&OpenscreenSessionHost::InsertVideoFrame,
                            weak_factory_.GetWeakPtr()));
  }
  base::UmaHistogramEnumeration(
      "MediaRouter.MirroringService.LoweredHardwareFrameRate",
      config.video_codec());
  return true;
}

void OpenscreenSessionHost::MaybeDenylistHardwareCodecAndRenegotiate(
    media::VideoCodec codec) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Only denylist and restart negotiation for this hardware codec once.
  if (!media::cast::encoding_support::IsHardwareDenyListed(codec)) {
    media::cast::encoding_support::DenyListHardwareCodec(codec);
    disabled_hardware_codecs_.push_back(codec);
    StopStreaming();
    if (state_ == State::kMirroring &&
        pending_offer_mode_ != PendingOfferMode::kRemoting) {
      NegotiateMirroring();
    }
    base::UmaHistogramEnumeration(
        "MediaRouter.MirroringService."
        "DisabledHardwareCodecAndRenegotiated",
        codec);
  }
}

OpenscreenSessionHost::HevcEligibility
OpenscreenSessionHost::GetHevcEligibility() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!media::cast::encoding_support::IsHardwareCapable(
          media::VideoCodec::kHEVC, supported_profiles_,
          initial_max_resolution_)) {
    return HevcEligibility::kNoHwEncoder;
  }
  switch (receiver_hevc_support_) {
    case ReceiverHevcSupport::kUnknown:
      return HevcEligibility::kReceiverUnknown;
    case ReceiverHevcSupport::kNotSupported:
      return HevcEligibility::kReceiverNoHevc;
    case ReceiverHevcSupport::kSupported:
      return HevcEligibility::kEligible;
  }
}

void OpenscreenSessionHost::RecordHevcEligibleMetrics() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!async_initialized_ || session_params_.type == SessionType::AUDIO_ONLY) {
    return;
  }

  const HevcEligibility eligibility = GetHevcEligibility();
  base::UmaHistogramEnumeration("CastStreaming.Sender.Video.HevcEligibility",
                                eligibility);
  if (eligibility != HevcEligibility::kEligible) {
    return;
  }

  if (first_mirroring_video_codec_) {
    base::UmaHistogramEnumeration(
        "CastStreaming.Sender.Video.NegotiatedCodec.HevcEligible",
        *first_mirroring_video_codec_);
  }

  for (const auto& metrics : completed_video_metrics_) {
    base::UmaHistogramPercentage(
        "CastStreaming.Sender.Video.PercentDroppedFrames.HevcEligible",
        metrics.percent_dropped_frames);
    if (metrics.is_hardware_encoder &&
        metrics.average_encoder_utilization_percent) {
      base::UmaHistogramExactLinear(
          "CastStreaming.Sender.Video.AverageEncoderUtilization.Hardware."
          "HevcEligible",
          *metrics.average_encoder_utilization_percent,
          media::cast::VideoSender::kMaxEncoderUtilizationPercent + 1);
    }
    if (metrics.average_target_bitrate_kbps) {
      base::UmaHistogramCounts100000(
          "CastStreaming.Sender.Video.AverageTargetBitrate.HevcEligible",
          *metrics.average_target_bitrate_kbps);
    }
  }

  for (const SessionError error : session_errors_) {
    base::UmaHistogramEnumeration(
        "MediaRouter.MirroringService.SessionError.HevcEligible", error);
  }

  for (const media::VideoCodec codec : disabled_hardware_codecs_) {
    base::UmaHistogramEnumeration(
        "MediaRouter.MirroringService."
        "DisabledHardwareCodecAndRenegotiated.HevcEligible",
        codec);
  }
}

}  // namespace mirroring
