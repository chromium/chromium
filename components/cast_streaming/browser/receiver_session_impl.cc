// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/cast_streaming/browser/receiver_session_impl.h"

#include "base/task/sequenced_task_runner.h"
#include "components/cast_streaming/browser/cast_message_port_converter.h"
#include "components/cast_streaming/browser/public/receiver_config.h"
#include "components/cast_streaming/browser/public/socket_factory_getter.h"
#include "components/cast_streaming/common/public/features.h"
#include "media/base/audio_decoder_config.h"
#include "media/base/video_decoder_config.h"
#include "third_party/openscreen/src/cast/streaming/public/receiver_constraints.h"

namespace cast_streaming {

// static
std::unique_ptr<ReceiverSession> ReceiverSession::Create(
    ReceiverConfig av_constraints,
    ReceiverSession::MessagePortProvider message_port_provider,
    ReceiverSession::Client* client) {
  return std::make_unique<ReceiverSessionImpl>(
      std::move(av_constraints), std::move(message_port_provider), client);
}

ReceiverSessionImpl::ReceiverSessionImpl(
    ReceiverConfig av_constraints,
    ReceiverSession::MessagePortProvider message_port_provider,
    ReceiverSession::Client* client)
    : message_port_provider_(std::move(message_port_provider)),
      av_constraints_(std::move(av_constraints)),
      client_(client),
      weak_factory_(this) {
  // TODO(crbug.com/40771653): Validate the provided codecs against build flags.
  CHECK(message_port_provider_, base::NotFatalUntil::M163);
}

ReceiverSessionImpl::~ReceiverSessionImpl() = default;

void ReceiverSessionImpl::StartStreamingAsync(
    mojo::AssociatedRemote<mojom::DemuxerConnector> demuxer_connector) {
  CHECK(!IsCastRemotingEnabled(), base::NotFatalUntil::M163);
  StartStreamingAsyncInternal(std::move(demuxer_connector));
}

void ReceiverSessionImpl::StartStreamingAsync(
    mojo::AssociatedRemote<mojom::DemuxerConnector> demuxer_connector,
    mojo::AssociatedRemote<mojom::RendererController> renderer_controller) {
  CHECK(IsCastRemotingEnabled(), base::NotFatalUntil::M163);
  CHECK(!renderer_control_config_, base::NotFatalUntil::M163);
  external_renderer_controls_ =
      std::make_unique<RendererControllerImpl>(base::BindOnce(
          &ReceiverSessionImpl::OnMojoDisconnect, weak_factory_.GetWeakPtr()));
  renderer_control_config_.emplace(std::move(renderer_controller),
                                   external_renderer_controls_->Bind());

  StartStreamingAsyncInternal(std::move(demuxer_connector));
}

void ReceiverSessionImpl::StartStreamingAsyncInternal(
    mojo::AssociatedRemote<mojom::DemuxerConnector> demuxer_connector) {
  CHECK(SocketFactoryGetter::IsSet(), base::NotFatalUntil::M163);

  DVLOG(1) << __func__;
  demuxer_connector_ = std::move(demuxer_connector);

  demuxer_connector_->EnableReceiver(base::BindOnce(
      &ReceiverSessionImpl::OnReceiverEnabled, weak_factory_.GetWeakPtr()));
  demuxer_connector_.set_disconnect_handler(base::BindOnce(
      &ReceiverSessionImpl::OnMojoDisconnect, weak_factory_.GetWeakPtr()));
}

ReceiverSession::RendererController*
ReceiverSessionImpl::GetRendererControls() {
  CHECK(external_renderer_controls_, base::NotFatalUntil::M163);
  return external_renderer_controls_.get();
}

void ReceiverSessionImpl::OnReceiverEnabled() {
  DVLOG(1) << __func__;
  cast_streaming_session_.Start(this, std::move(renderer_control_config_),
                                std::move(av_constraints_),
                                std::move(message_port_provider_),
                                base::SequencedTaskRunner::GetCurrentDefault());
}

void ReceiverSessionImpl::OnSessionInitialization(
    StreamingInitializationInfo initialization_info,
    std::optional<mojo::ScopedDataPipeConsumerHandle> audio_pipe_consumer,
    std::optional<mojo::ScopedDataPipeConsumerHandle> video_pipe_consumer) {
  DVLOG(1) << __func__;
  CHECK_EQ(!!initialization_info.audio_stream_info, !!audio_pipe_consumer,
           base::NotFatalUntil::M163);
  CHECK_EQ(!!initialization_info.video_stream_info, !!video_pipe_consumer,
           base::NotFatalUntil::M163);
  CHECK(audio_pipe_consumer || video_pipe_consumer, base::NotFatalUntil::M163);

  mojom::AudioStreamInitializationInfoPtr audio_info;
  if (audio_pipe_consumer) {
    mojo::PendingRemote<mojom::AudioBufferRequester> audio_receiver;
    audio_demuxer_stream_data_provider_ =
        std::make_unique<AudioDemuxerStreamDataProvider>(
            audio_receiver.InitWithNewPipeAndPassReceiver(),
            cast_streaming_session_.GetAudioBufferRequester(),
            base::BindOnce(&ReceiverSessionImpl::OnMojoDisconnect,
                           weak_factory_.GetWeakPtr()),
            std::move(initialization_info.audio_stream_info->config));
    audio_demuxer_stream_data_provider_->SetClient(std::move(
        initialization_info.audio_stream_info->demuxer_stream_client));
    audio_info = mojom::AudioStreamInitializationInfo::New(
        std::move(audio_receiver),
        mojom::AudioStreamInfo::New(
            audio_demuxer_stream_data_provider_->config(),
            std::move(std::move(audio_pipe_consumer.value()))));
  }

  mojom::VideoStreamInitializationInfoPtr video_info;
  if (video_pipe_consumer) {
    mojo::PendingRemote<mojom::VideoBufferRequester> video_receiver;
    video_demuxer_stream_data_provider_ =
        std::make_unique<VideoDemuxerStreamDataProvider>(
            video_receiver.InitWithNewPipeAndPassReceiver(),
            cast_streaming_session_.GetVideoBufferRequester(),
            base::BindOnce(&ReceiverSessionImpl::OnMojoDisconnect,
                           weak_factory_.GetWeakPtr()),
            std::move(initialization_info.video_stream_info->config));
    video_demuxer_stream_data_provider_->SetClient(std::move(
        initialization_info.video_stream_info->demuxer_stream_client));
    video_info = mojom::VideoStreamInitializationInfo::New(
        std::move(video_receiver),
        mojom::VideoStreamInfo::New(
            video_demuxer_stream_data_provider_->config(),
            std::move(std::move(video_pipe_consumer.value()))));
  }

  demuxer_connector_->OnStreamsInitialized(std::move(audio_info),
                                           std::move(video_info));

  // Remoting senders start playback via RPC_R_STARTPLAYINGFROM. Preloading here
  // would issue RPC_DS_READUNTIL before the renderer enables the bitstream
  // converter.
  // NOTE: Skipping preload also skips the TryStartPlayback() fallback for
  // senders that omit StartPlayingFrom(), and RendererControlMultiplexer drops
  // StartPlayingFrom() arriving during a renegotiation Flush(). Deferring
  // StartPlayingFrom() or adding a post-setup fallback is left for a follow-up.
  if (!initialization_info.is_remoting) {
    PreloadBuffersAndStartPlayback();
  }
}

void ReceiverSessionImpl::OnAudioBufferReceived(
    media::mojom::DecoderBufferPtr buffer) {
  DVLOG(3) << __func__;
  CHECK(audio_demuxer_stream_data_provider_, base::NotFatalUntil::M163);
  audio_demuxer_stream_data_provider_->ProvideBuffer(std::move(buffer));
}

void ReceiverSessionImpl::OnVideoBufferReceived(
    media::mojom::DecoderBufferPtr buffer) {
  DVLOG(3) << __func__;
  CHECK(video_demuxer_stream_data_provider_, base::NotFatalUntil::M163);
  video_demuxer_stream_data_provider_->ProvideBuffer(std::move(buffer));
}

void ReceiverSessionImpl::OnSessionReinitializationPending() {
  if (audio_demuxer_stream_data_provider_) {
    audio_demuxer_stream_data_provider_->WaitForNewStreamInfo();
  }
  if (video_demuxer_stream_data_provider_) {
    video_demuxer_stream_data_provider_->WaitForNewStreamInfo();
  }
}

void ReceiverSessionImpl::OnSessionReinitialization(
    StreamingInitializationInfo initialization_info,
    std::optional<mojo::ScopedDataPipeConsumerHandle> audio_pipe_consumer,
    std::optional<mojo::ScopedDataPipeConsumerHandle> video_pipe_consumer) {
  DVLOG(1) << __func__;
  CHECK(audio_pipe_consumer || video_pipe_consumer, base::NotFatalUntil::M163);
  CHECK_EQ(!!audio_pipe_consumer, !!initialization_info.audio_stream_info,
           base::NotFatalUntil::M163);
  CHECK_EQ(!!video_pipe_consumer, !!initialization_info.video_stream_info,
           base::NotFatalUntil::M163);
  CHECK_EQ(!!audio_pipe_consumer, !!audio_demuxer_stream_data_provider_,
           base::NotFatalUntil::M163);
  CHECK_EQ(!!video_pipe_consumer, !!video_demuxer_stream_data_provider_,
           base::NotFatalUntil::M163);

  // Each offer creates new pipes and can change the stream clients even
  // when the decoder configs match.
  if (audio_pipe_consumer) {
    audio_demuxer_stream_data_provider_->SetClient(std::move(
        initialization_info.audio_stream_info->demuxer_stream_client));
    audio_demuxer_stream_data_provider_->OnNewStreamInfo(
        std::move(initialization_info.audio_stream_info->config),
        std::move(*audio_pipe_consumer));
  }

  if (video_pipe_consumer) {
    video_demuxer_stream_data_provider_->SetClient(std::move(
        initialization_info.video_stream_info->demuxer_stream_client));
    video_demuxer_stream_data_provider_->OnNewStreamInfo(
        std::move(initialization_info.video_stream_info->config),
        std::move(*video_pipe_consumer));
  }

  if (!initialization_info.is_remoting) {
    PreloadBuffersAndStartPlayback();
  }
}

void ReceiverSessionImpl::OnSessionEnded() {
  DVLOG(1) << __func__;

  // Tear down the Mojo connection.
  demuxer_connector_.reset();

  // Tear down all remaining Mojo objects if needed. This is necessary if the
  // Cast Streaming Session ending was initiated by the receiver component.
  audio_demuxer_stream_data_provider_.reset();
  video_demuxer_stream_data_provider_.reset();

  // NOTE: OnSessionEnded may be called multiple times, and the client may
  // destroy itself as part of invoking its OnStreamingSessionEnded() method.
  if (client_) {
    client_.ExtractAsDangling()->OnStreamingSessionEnded();
  }
}

void ReceiverSessionImpl::PreloadBuffersAndStartPlayback() {
  CHECK(audio_demuxer_stream_data_provider_ ||
            video_demuxer_stream_data_provider_,
        base::NotFatalUntil::M163);
  DVLOG(1) << __func__;

  if (audio_demuxer_stream_data_provider_) {
    audio_demuxer_stream_data_provider_->PreloadBuffer(
        cast_streaming_session_.GetAudioBufferPreloader());
  }

  if (video_demuxer_stream_data_provider_) {
    video_demuxer_stream_data_provider_->PreloadBuffer(
        cast_streaming_session_.GetVideoBufferPreloader());
  }
}

void ReceiverSessionImpl::OnMojoDisconnect() {
  DVLOG(1) << __func__;

  // Close the underlying connection. This should only occur if a mojo
  // disconnection occurs very early in the initialization of this component -
  // specifically, before the browser and renderer processes have successfully
  // connected via mojom::DemuxerConnector::EnableReceiver().
  if (message_port_provider_) {
    // Create this and immediately delete it to create the associated message
    // port and delete it without including the MessagePort header.
    CastMessagePortConverter::Create(std::move(message_port_provider_),
                                     base::OnceClosure());
  }

  // Close the Cast Streaming Session. OnSessionEnded() will be called as part
  // of the Session shutdown, which will tear down the Mojo connection.
  if (cast_streaming_session_.is_running()) {
    cast_streaming_session_.Stop();
  }

  // Tear down all remaining Mojo objects.
  audio_demuxer_stream_data_provider_.reset();
  video_demuxer_stream_data_provider_.reset();
}

ReceiverSessionImpl::RendererControllerImpl::RendererControllerImpl(
    base::OnceCallback<void()> on_mojo_disconnect)
    : on_mojo_disconnect_(std::move(on_mojo_disconnect)) {
  CHECK(on_mojo_disconnect_, base::NotFatalUntil::M163);
}

ReceiverSessionImpl::RendererControllerImpl::~RendererControllerImpl() =
    default;

bool ReceiverSessionImpl::RendererControllerImpl::IsValid() const {
  return renderer_controls_.is_bound() && renderer_controls_.is_connected();
}

void ReceiverSessionImpl::RendererControllerImpl::SetVolume(float volume) {
  CHECK(IsValid(), base::NotFatalUntil::M163);

  renderer_controls_->SetVolume(volume);
}

mojo::PendingReceiver<media::mojom::Renderer>
ReceiverSessionImpl::RendererControllerImpl::Bind() {
  auto receiver = renderer_controls_.BindNewPipeAndPassReceiver();
  renderer_controls_.set_disconnect_handler(std::move(on_mojo_disconnect_));
  return receiver;
}

}  // namespace cast_streaming
