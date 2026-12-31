// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/mirroring/service/openscreen_session_host.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/mirroring/service/audio_capturing_callback.h"
#include "components/mirroring/service/fake_socket_factory.h"
#include "components/mirroring/service/fake_video_capture_host.h"
#include "components/mirroring/service/mirror_settings.h"
#include "components/mirroring/service/mirroring_features.h"
#include "components/mirroring/service/video_capture_client.h"
#include "media/base/audio_capturer_source.h"
#include "media/base/audio_codecs.h"
#include "media/base/media_switches.h"
#include "media/base/video_codecs.h"
#include "media/cast/cast_config.h"
#include "media/cast/common/openscreen_conversion_helpers.h"
#include "media/cast/encoding/encoding_support.h"
#include "media/cast/sender/audio_sender.h"
#include "media/cast/sender/video_sender.h"
#include "media/cast/test/openscreen_test_helpers.h"
#include "media/cast/test/utility/default_config.h"
#include "media/media_buildflags.h"
#include "media/mojo/mojom/audio_data_pipe.mojom.h"
#include "media/mojo/mojom/audio_input_stream.mojom.h"
#include "media/video/video_decode_accelerator.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/ip_address.h"
#include "net/base/net_errors.h"
#include "services/network/public/mojom/clear_data_filter.mojom.h"
#include "services/viz/public/cpp/gpu/gpu.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/openscreen/src/cast/streaming/message_fields.h"
#include "third_party/openscreen/src/cast/streaming/public/offer_messages.h"
#include "third_party/openscreen/src/cast/streaming/remoting_capabilities.h"
#include "third_party/openscreen/src/cast/streaming/sender_message.h"
#include "third_party/openscreen/src/cast/streaming/ssrc.h"
#include "third_party/openscreen/src/util/json/json_serialization.h"
#include "third_party/openscreen/src/util/json/json_value.h"

using media::cast::FrameSenderConfig;
using media::cast::MockSender;
using media::mojom::RemotingSinkMetadata;
using media::mojom::RemotingSinkMetadataPtr;
using media::mojom::RemotingStartFailReason;
using media::mojom::RemotingStopReason;
using mirroring::mojom::SessionError;
using mirroring::mojom::SessionType;
using openscreen::ErrorOr;
using openscreen::cast::Offer;
using openscreen::cast::SenderMessage;
using openscreen::cast::VideoStream;
using ::testing::_;
using ::testing::AtLeast;
using ::testing::InvokeWithoutArgs;
using ::testing::Mock;
using ::testing::NiceMock;

namespace mirroring {

namespace {

constexpr gfx::Size kVideoFrameSize(160, 120);

const openscreen::cast::Answer kAnswerWithConstraints{
    1234,
    // Send indexes and SSRCs are set later.
    {},
    {},
    openscreen::cast::Constraints{
        openscreen::cast::AudioConstraints{44100, 2, 32000, 960000,
                                           std::chrono::milliseconds(4000)},
        openscreen::cast::VideoConstraints{
            40000.0, openscreen::cast::Dimensions{320, 480, {30, 1}},
            openscreen::cast::Dimensions{1920, 1080, {60, 1}}, 300000,
            144000000, std::chrono::milliseconds(4000)}},
    openscreen::cast::DisplayDescription{
        openscreen::cast::Dimensions{1280, 720, {60, 1}},
        openscreen::cast::AspectRatio{16, 9},
        openscreen::cast::AspectRatioConstraint::kFixed,
    },
};

class MockRemotingSource : public media::mojom::RemotingSource {
 public:
  MockRemotingSource() = default;
  ~MockRemotingSource() override = default;

  void Bind(mojo::PendingReceiver<media::mojom::RemotingSource> receiver) {
    receiver_.Bind(std::move(receiver));
  }

  void reset_on_disconnect() {
    receiver_.set_disconnect_handler(
        base::BindOnce(&MockRemotingSource::reset, weak_factory_.GetWeakPtr()));
  }

  void reset() { receiver_.reset(); }

  MOCK_METHOD0(OnSinkGone, void());
  MOCK_METHOD0(OnStarted, void());
  MOCK_METHOD1(OnStartFailed, void(RemotingStartFailReason));
  MOCK_METHOD1(OnMessageFromSink, void(const std::vector<uint8_t>&));
  MOCK_METHOD1(OnStopped, void(RemotingStopReason));
  MOCK_METHOD1(OnSinkAvailable, void(const RemotingSinkMetadata&));
  void OnSinkAvailable(RemotingSinkMetadataPtr metadata) override {
    OnSinkAvailable(*metadata);
  }

 private:
  mojo::Receiver<media::mojom::RemotingSource> receiver_{this};
  base::WeakPtrFactory<MockRemotingSource> weak_factory_{this};
};

openscreen::json::Value ParseJson(std::string_view document) {
  EXPECT_FALSE(document.empty());
  ErrorOr<openscreen::json::Value> parsed = openscreen::json::Parse(document);
  EXPECT_TRUE(parsed.is_value()) << parsed.error();
  return parsed.is_value() ? std::move(parsed.value())
                           : openscreen::json::Value();
}

openscreen::cast::SenderStats ConstructDefaultSenderStats() {
  return openscreen::cast::SenderStats{
      .audio_statistics = openscreen::cast::SenderStats::StatisticsList(),
      .audio_histograms = openscreen::cast::SenderStats::HistogramsList(),
      .video_statistics = openscreen::cast::SenderStats::StatisticsList(),
      .video_histograms = openscreen::cast::SenderStats::HistogramsList()};
}

class FakeVideoSender : public media::cast::VideoSender {
 public:
  FakeVideoSender() = default;
  ~FakeVideoSender() override = default;

  void InsertRawVideoFrame(scoped_refptr<media::VideoFrame> video_frame,
                           base::TimeTicks reference_time) override {
    inserted_frame_timestamps_.push_back(video_frame->timestamp());
  }

  int GetFramesDroppedBeforeEncoding() const override {
    return frames_dropped_before_encoding_;
  }
  int GetFramesDroppedAfterEncoding() const override {
    return frames_dropped_after_encoding_;
  }

  // Sets the number of frames dropped before encoding.
  void set_frames_dropped(int count) {
    frames_dropped_before_encoding_ = count;
  }
  void set_frames_dropped_after_encoding(int count) {
    frames_dropped_after_encoding_ = count;
  }

  const std::vector<base::TimeDelta>& inserted_frame_timestamps() const {
    return inserted_frame_timestamps_;
  }

  SessionMetrics ComputeSessionMetrics() override {
    if (session_metrics_) {
      return *session_metrics_;
    }
    return VideoSender::ComputeSessionMetrics();
  }

  void set_session_metrics(SessionMetrics metrics) {
    session_metrics_ = metrics;
  }

 private:
  int frames_dropped_before_encoding_ = 0;
  int frames_dropped_after_encoding_ = 0;
  std::vector<base::TimeDelta> inserted_frame_timestamps_;
  std::optional<SessionMetrics> session_metrics_;
};

// Returns the expected usable bandwidth before any estimate is available. This
// depends on the configured maximum video bitrate, so tests use it instead of a
// hard-coded value.
uint32_t GetInitialBandwidth() {
  return std::min<uint32_t>(kDefaultBitrate,
                            MirrorSettings::GetMaxVideoBitrate());
}

}  // namespace

class OpenscreenSessionHostTest : public mojom::ResourceProvider,
                                  public mojom::SessionObserver,
                                  public mojom::CastMessageChannel,
                                  public ::testing::Test {
 public:
  OpenscreenSessionHostTest() = default;
  OpenscreenSessionHostTest(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features)
      : scoped_feature_list_(enabled_features, disabled_features) {}

  OpenscreenSessionHostTest(const OpenscreenSessionHostTest&) = delete;
  OpenscreenSessionHostTest& operator=(const OpenscreenSessionHostTest&) =
      delete;

  void SetUp() override {
    media::cast::encoding_support::ClearHardwareCodecDenyListForTesting();
  }

  void TearDown() override {
    media::cast::encoding_support::ClearHardwareCodecDenyListForTesting();
  }

  void OnSessionHostDeletion() {
    ASSERT_TRUE(session_host_deletion_cb_);
    if (session_host_deletion_cb_) {
      std::move(session_host_deletion_cb_).Run();
    }
  }

  ~OpenscreenSessionHostTest() override {
    // We may have already deleted the session host if the session was stopped.
    if (session_host_) {
      DeleteSessionHost();
    }
    media::cast::encoding_support::ClearHardwareCodecDenyListForTesting();
  }

 protected:
  void PauseCapturingVideo() { session_host().PauseCapturingVideo(); }

  bool TryResumeCapturingVideo() {
    return session_host().TryResumeCapturingVideo();
  }

  MirrorSettings* mirror_settings() { return &session_host_->mirror_settings_; }

  // mojom::SessionObserver implementation.
  MOCK_METHOD(void, OnError, (SessionError));
  MOCK_METHOD(void, DidStart, ());
  MOCK_METHOD(void, DidStop, ());
  void LogInfoMessage(const std::string&) override {}
  MOCK_METHOD(void, LogErrorMessage, (const std::string&));
  MOCK_METHOD(void, OnSourceChanged, ());
  MOCK_METHOD(void, OnRemotingStateChanged, (bool is_remoting));

  MOCK_METHOD(void, OnGetVideoCaptureHost, ());
  MOCK_METHOD(void, OnGetSocketFactory, ());
  MOCK_METHOD(void, OnCreateAudioStream, ());
  MOCK_METHOD(void, OnConnectToRemotingSource, ());

  // Called when an outbound message is sent.
  MOCK_METHOD(void, OnOutboundMessage, (SenderMessage::Type type));

  MOCK_METHOD(void, OnInitialized, ());

  // mojom::CastMessageChannel implementation (outbound messages).
  void OnMessage(mojom::CastMessagePtr message) override {
    EXPECT_TRUE(message->message_namespace == mojom::kWebRtcNamespace ||
                message->message_namespace == mojom::kRemotingNamespace);

    const openscreen::json::Value json_value =
        ParseJson(message->json_format_data);

    ErrorOr<SenderMessage> parsed_message = SenderMessage::Parse(json_value);
    EXPECT_TRUE(parsed_message);
    last_sent_offer_ = parsed_message.value();
    if (parsed_message.value().type == SenderMessage::Type::kOffer) {
      EXPECT_GT(parsed_message.value().sequence_number, 0);
      const auto offer = std::get<Offer>(parsed_message.value().body);

      for (const openscreen::cast::AudioStream& stream : offer.audio_streams) {
        EXPECT_EQ(
            base::Milliseconds(
                std::chrono::milliseconds(stream.stream.target_delay).count()),
            target_playout_delay_);
      }
      for (const VideoStream& stream : offer.video_streams) {
        EXPECT_EQ(
            base::Milliseconds(
                std::chrono::milliseconds(stream.stream.target_delay).count()),
            target_playout_delay_);
      }
    } else if (parsed_message.value().type ==
               SenderMessage::Type::kGetCapabilities) {
      EXPECT_GT(parsed_message.value().sequence_number, 0);
    }

    OnOutboundMessage(parsed_message.value().type);
    if (run_loop_quit_closure_) {
      std::move(run_loop_quit_closure_).Run();
    }
  }

  // mojom::ResourceProvider overrides.
  void BindGpu(mojo::PendingReceiver<viz::mojom::Gpu> receiver) override {}
  void GetVideoCaptureHost(
      mojo::PendingReceiver<media::mojom::VideoCaptureHost> receiver) override {
    video_host_ =
        std::make_unique<NiceMock<FakeVideoCaptureHost>>(std::move(receiver));
    OnGetVideoCaptureHost();
  }

  void GetVideoEncoderMetricsProvider(
      mojo::PendingReceiver<media::mojom::VideoEncoderMetricsProvider> receiver)
      override {}

  void GetSocketFactory(
      mojo::PendingReceiver<network::mojom::SocketFactory> receiver) override {
    socket_factory_ =
        std::make_unique<NiceMock<MockSocketFactory>>(std::move(receiver));
    OnGetSocketFactory();
  }

  void CreateAudioStream(
      mojo::PendingRemote<mojom::AudioStreamCreatorClient> client,
      const media::AudioParameters& params,
      uint32_t total_segments) override {
    audio_stream_creator_client_ = std::move(client);
    OnCreateAudioStream();
  }

  void FailAudioStreamCreation(
      std::optional<media::mojom::InputStreamErrorCode> error_code) {
    ASSERT_TRUE(audio_stream_creator_client_);
    mojo::PendingRemote<media::mojom::AudioInputStream> stream_remote;
    std::ignore = stream_remote.InitWithNewPipeAndPassReceiver();
    mojo::Remote<media::mojom::AudioInputStreamClient> client_remote;
    mojo::PendingReceiver<media::mojom::AudioInputStreamClient>
        client_receiver = client_remote.BindNewPipeAndPassReceiver();
    if (error_code.has_value()) {
      client_remote->OnError(*error_code);
    }
    client_remote.reset();
    mojo::Remote<mojom::AudioStreamCreatorClient>(
        std::move(audio_stream_creator_client_))
        ->StreamCreated(std::move(stream_remote), std::move(client_receiver),
                        /*data_pipe=*/nullptr);
  }

  void ConnectToRemotingSource(
      mojo::PendingRemote<media::mojom::Remoter> remoter,
      mojo::PendingReceiver<media::mojom::RemotingSource> receiver) override {
    remoter_.Bind(std::move(remoter));
    remoter_.reset_on_disconnect();
    remoting_source_.Bind(std::move(receiver));
    remoting_source_.reset_on_disconnect();
    OnConnectToRemotingSource();
  }

  void GenerateAndReplyWithAnswer() {
    ASSERT_TRUE(session_host_);
    ASSERT_TRUE(last_sent_offer_);

    const Offer& offer = std::get<Offer>(last_sent_offer_->body);
    openscreen::cast::Answer answer =
        answer_ ? *answer_ : openscreen::cast::Answer{.udp_port = 1234};
    answer.send_indexes.clear();
    answer.ssrcs.clear();

    if (!offer.audio_streams.empty()) {
      answer.send_indexes.push_back(offer.audio_streams[0].stream.index);
      answer.ssrcs.push_back(next_receiver_ssrc_++);
    }

    if (!offer.video_streams.empty()) {
      answer.send_indexes.push_back(offer.video_streams[0].stream.index);
      answer.ssrcs.push_back(next_receiver_ssrc_++);
    }

    if (confirm_dscp_in_answer_) {
      answer.receiver_rtcp_dscp = answer.send_indexes;
    }

    openscreen::cast::ReceiverMessage receiver_message{
        .type = openscreen::cast::ReceiverMessage::Type::kAnswer,
        .sequence_number = last_sent_offer_->sequence_number,
        .valid = true,
        .body = std::move(answer)};
    const openscreen::json::Value message_json =
        receiver_message.ToJson().value();
    ErrorOr<std::string> message_string =
        openscreen::json::Stringify(message_json);
    ASSERT_TRUE(message_string);

    mojom::CastMessagePtr message = mojom::CastMessage::New(
        openscreen::cast::kCastWebrtcNamespace, message_string.value());
    inbound_channel_->OnMessage(std::move(message));
  }

  OpenscreenSessionHost::AsyncInitializedCallback MakeOnInitializedCallback() {
    return base::BindOnce(&OpenscreenSessionHostTest::OnInitialized,
                          base::Unretained(this));
  }

  // Create a mirroring session. Expect to send OFFER message.
  void CreateSession(SessionType session_type,
                     bool is_remote_playback = false,
                     bool enable_rtcp_reporting = false) {
    session_type_ = session_type;
    is_remote_playback_ = is_remote_playback;
    mojom::SessionParametersPtr session_params =
        mojom::SessionParameters::New();
    session_params->type = session_type_;
    session_params->receiver_address = receiver_endpoint_.address();
    session_params->receiver_friendly_name = "Chromecast Ultra";
    session_params->source_id = "sender-123";
    session_params->destination_id = "receiver-456";
    if (target_playout_delay_ != kDefaultPlayoutDelay) {
      session_params->target_playout_delay = target_playout_delay_;
    }
    if (force_letterboxing_) {
      session_params->force_letterboxing = true;
    }
    if (enable_rtcp_reporting) {
      session_params->enable_rtcp_reporting = true;
    }
    session_params->is_remote_playback = is_remote_playback_;
    cast_mode_ = "mirroring";
    mojo::PendingRemote<mojom::ResourceProvider> resource_provider_remote;
    mojo::PendingRemote<mojom::SessionObserver> session_observer_remote;
    mojo::PendingRemote<mojom::CastMessageChannel> outbound_channel_remote;
    resource_provider_receiver_.Bind(
        resource_provider_remote.InitWithNewPipeAndPassReceiver());
    session_observer_receiver_.Bind(
        session_observer_remote.InitWithNewPipeAndPassReceiver());
    outbound_channel_receiver_.Bind(
        outbound_channel_remote.InitWithNewPipeAndPassReceiver());
    // Expect to send OFFER message when session is created.
    EXPECT_CALL(*this, OnGetSocketFactory());
    EXPECT_CALL(*this, OnError(_)).Times(0);
    EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer));
    EXPECT_CALL(*this, OnInitialized());
    EXPECT_CALL(*this, OnRemotingStateChanged(false));
    session_host_ = std::make_unique<OpenscreenSessionHost>(
        std::move(session_params), gfx::Size(1920, 1080),
        std::move(session_observer_remote), std::move(resource_provider_remote),
        std::move(outbound_channel_remote),
        inbound_channel_.BindNewPipeAndPassReceiver(), nullptr,
        // NOTE: unretained used is safe since we wait for this task to complete
        // before deleting `this`.
        base::BindOnce(&OpenscreenSessionHostTest::OnSessionHostDeletion,
                       base::Unretained(this)));
    session_host_->AsyncInitialize(MakeOnInitializedCallback());
    task_environment_.RunUntilIdle();
    Mock::VerifyAndClear(this);
  }

  void ExpectStreamsToStart() {
    const int get_video_host_call_count =
        session_type_ == SessionType::AUDIO_ONLY ? 0 : 1;
    EXPECT_CALL(*this, OnGetVideoCaptureHost())
        .Times(get_video_host_call_count);

    const int create_audio_stream_call_count =
        session_type_ == SessionType::VIDEO_ONLY ? 0 : 1;
    EXPECT_CALL(*this, OnCreateAudioStream())
        .Times(create_audio_stream_call_count);
  }

  // Negotiates a mirroring session.
  void StartSession() {
    ASSERT_EQ(cast_mode_, "mirroring");
    ExpectStreamsToStart();
    EXPECT_CALL(*this, OnError(_)).Times(0);
    if (!is_remote_playback_) {
      EXPECT_CALL(*this,
                  OnOutboundMessage(SenderMessage::Type::kGetCapabilities));
    }
    EXPECT_CALL(*this, DidStart());
    GenerateAndReplyWithAnswer();
    task_environment_.RunUntilIdle();
    Mock::VerifyAndClear(this);
  }

  // Negotiate mirroring.
  void NegotiateMirroring() { session_host_->NegotiateMirroring(); }

  void DeleteSessionHost() {
    ASSERT_TRUE(session_host_);
    session_host_deletion_cb_ = task_environment_.QuitClosure();
    session_host_.reset();
    task_environment_.RunUntilQuit();
  }

  void StopSession() {
    if (video_host_) {
      // All sessions with a host should be marked as secure.
      EXPECT_TRUE(video_host_->GetVideoCaptureParams().is_secure);

      // All sessions with a host should notify it that we are stopped.
      EXPECT_CALL(*video_host_, OnStopped());
    }
    EXPECT_CALL(*this, DidStop());
    DeleteSessionHost();
    task_environment_.RunUntilIdle();
    Mock::VerifyAndClear(this);
  }

  void RemotePlaybackSessionTimeOut() {
    EXPECT_TRUE(video_host_);
    EXPECT_CALL(*video_host_, OnStopped());
    EXPECT_CALL(*this, DidStop());
    task_environment_.AdvanceClock(base::Seconds(5));
    task_environment_.RunUntilIdle();
    Mock::VerifyAndClear(this);
  }

  void CaptureOneVideoFrame() {
    ASSERT_EQ(cast_mode_, "mirroring");
    ASSERT_TRUE(video_host_);
    // Expect to send out some UDP packets.
    EXPECT_CALL(*socket_factory_->udp_socket(), OnSendTo()).Times(AtLeast(1));
    EXPECT_CALL(*video_host_, ReleaseBuffer(_, _, _));
    // Send one video frame to the consumer.
    video_host_->SendOneFrame(gfx::Size(64, 32), base::TimeTicks::Now());
    task_environment_.RunUntilIdle();
    Mock::VerifyAndClear(socket_factory_.get());
    Mock::VerifyAndClear(video_host_.get());
  }

  void SignalAnswerTimeout() {
    EXPECT_CALL(*this, LogErrorMessage(_));
    if (cast_mode_ == "mirroring") {
      EXPECT_CALL(*this, DidStop());
      EXPECT_CALL(*this, OnError(SessionError::ANSWER_TIME_OUT));
    } else {
      EXPECT_CALL(*this, DidStop()).Times(0);
      EXPECT_CALL(*this, OnError(SessionError::ANSWER_TIME_OUT)).Times(0);
      const bool has_active_mirroring_streams =
          session_host_->audio_sender_ || session_host_->video_sender_;
      // Expect to send OFFER message to fallback on mirroring only if
      // mirroring streams were already stopped.
      EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer))
          .Times(has_active_mirroring_streams ? 0 : 1);
      EXPECT_CALL(*this, OnRemotingStateChanged(false));
      // The start of remoting is expected to fail.
      EXPECT_CALL(
          remoting_source_,
          OnStartFailed(RemotingStartFailReason::INVALID_ANSWER_MESSAGE));
      EXPECT_CALL(remoting_source_, OnSinkGone()).Times(AtLeast(1));
    }

    session_host_->OnError(session_host_->session_.get(),
                           openscreen::Error::Code::kAnswerTimeout);
    task_environment_.RunUntilIdle();
    cast_mode_ = "mirroring";
    Mock::VerifyAndClear(this);
    Mock::VerifyAndClear(&remoting_source_);
  }

  void SignalNoStreamSelected() {
    session_host_->OnError(
        session_host_->session_.get(),
        openscreen::Error(openscreen::Error::Code::kNoStreamSelected));
  }

  void SignalOpenscreenError(openscreen::Error::Code code) {
    session_host_->OnError(session_host_->session_.get(),
                           openscreen::Error(code, "test error"));
  }

  void SendRemotingCapabilities(bool supports_hevc = true) {
    openscreen::cast::RemotingCapabilities capabilities{
        {openscreen::cast::AudioCapability::kBaselineSet,
         openscreen::cast::AudioCapability::kAac,
         openscreen::cast::AudioCapability::kOpus},
        {openscreen::cast::VideoCapability::kSupports4k,
         openscreen::cast::VideoCapability::kVp8,
         openscreen::cast::VideoCapability::kVp9,
         openscreen::cast::VideoCapability::kH264}};
    if (supports_hevc) {
      capabilities.video.push_back(openscreen::cast::VideoCapability::kHevc);
    }

    EXPECT_CALL(*this, OnConnectToRemotingSource());
    EXPECT_CALL(remoting_source_, OnSinkAvailable(_));

    session_host_->OnCapabilitiesDetermined(session_host_->session_.get(),
                                            capabilities);
    task_environment_.RunUntilIdle();
    Mock::VerifyAndClear(this);
    Mock::VerifyAndClear(&remoting_source_);
  }

  void SendRemotingNotSupported() {
    if (cast_mode_ == "mirroring") {
      // Remoting not being supported during mirroring should NOT surface an
      // error.
      EXPECT_CALL(*this, OnError(_)).Times(0);
    } else {
      EXPECT_CALL(*this, DidStop()).Times(0);
      EXPECT_CALL(*this, OnError(_)).Times(0);
      EXPECT_CALL(*this, LogErrorMessage(_));
      const bool has_active_mirroring_streams =
          session_host_->audio_sender_ || session_host_->video_sender_;
      // Expect to send OFFER message to fallback on mirroring only if
      // mirroring streams were already stopped.
      EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer))
          .Times(has_active_mirroring_streams ? 0 : 1);
      EXPECT_CALL(*this, OnRemotingStateChanged(false));
      // The start of remoting is expected to fail.
      EXPECT_CALL(
          remoting_source_,
          OnStartFailed(RemotingStartFailReason::INVALID_ANSWER_MESSAGE));
      EXPECT_CALL(remoting_source_, OnSinkGone()).Times(AtLeast(1));
    }

    session_host_->OnError(
        session_host_->session_.get(),
        openscreen::Error(openscreen::Error::Code::kRemotingNotSupported,
                          "this receiver does not support remoting"));

    task_environment_.RunUntilIdle();
    if (cast_mode_ != "mirroring") {
      cast_mode_ = "mirroring";
      Mock::VerifyAndClear(&remoting_source_);
    }
    Mock::VerifyAndClear(this);
  }

  void StartRemoting() {
    base::RunLoop run_loop;
    ASSERT_TRUE(remoter_.is_bound());
    // GET_CAPABILITIES is only sent once at the start of mirroring.
    EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kGetCapabilities))
        .Times(0);
    EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer))
        .WillOnce(InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
    EXPECT_CALL(*this, OnRemotingStateChanged(true));
    if (is_remote_playback_) {
      EXPECT_TRUE(video_host_);
      if (video_host_) {
        EXPECT_TRUE(video_host_->paused());
      }
    } else if (video_host_) {
      // Mirroring video capture continues while the remoting OFFER is in
      // flight.
      EXPECT_FALSE(video_host_->paused());
    }
    remoter_->Start();
    run_loop.Run();
    task_environment_.RunUntilIdle();
    cast_mode_ = "remoting";
    Mock::VerifyAndClear(this);
  }

  void RemotingStarted() {
    ASSERT_EQ(cast_mode_, "remoting");
    EXPECT_CALL(remoting_source_, OnStarted());
    GenerateAndReplyWithAnswer();
    task_environment_.RunUntilIdle();
    if (video_host_) {
      // Once remoting is negotiated, mirroring video capture is paused.
      EXPECT_TRUE(video_host_->paused());
    }
    Mock::VerifyAndClear(this);
    Mock::VerifyAndClear(&remoting_source_);
  }

  void StopRemotingAndRestartMirroring() {
    ASSERT_EQ(cast_mode_, "remoting");
    const RemotingStopReason reason = RemotingStopReason::LOCAL_PLAYBACK;
    // Expect to send OFFER message to fallback on mirroring.
    EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer));
    EXPECT_CALL(*this, OnRemotingStateChanged(false));
    EXPECT_CALL(remoting_source_, OnStopped(reason));
    remoter_->Stop(reason);
    task_environment_.RunUntilIdle();
    cast_mode_ = "mirroring";
    Mock::VerifyAndClear(this);
    Mock::VerifyAndClear(&remoting_source_);
  }

  void StopRemotingAndStopSession() {
    ASSERT_EQ(cast_mode_, "remoting");
    const RemotingStopReason reason = RemotingStopReason::LOCAL_PLAYBACK;
    EXPECT_CALL(remoting_source_, OnStopped(reason));
    if (video_host_) {
      EXPECT_CALL(*video_host_, OnStopped());
    }
    EXPECT_CALL(*this, DidStop());
    remoter_->Stop(reason);
    task_environment_.RunUntilIdle();
    Mock::VerifyAndClear(this);
    Mock::VerifyAndClear(&remoting_source_);
  }

  // The source stops remoting before the receiver replies to the remoting
  // OFFER. The OFFER cannot be recalled, so mirroring keeps running and no
  // OFFER is sent until the receiver replies.
  void CancelRemotingBeforeAnswer() {
    ASSERT_EQ(cast_mode_, "remoting");
    const RemotingStopReason reason = RemotingStopReason::LOCAL_PLAYBACK;
    EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer)).Times(0);
    EXPECT_CALL(*this, OnRemotingStateChanged(false));
    EXPECT_CALL(remoting_source_, OnStopped(reason));
    EXPECT_CALL(remoting_source_, OnSinkAvailable(_)).Times(0);
    remoter_->Stop(reason);
    task_environment_.RunUntilIdle();
    if (video_host_) {
      EXPECT_FALSE(video_host_->paused());
    }
    Mock::VerifyAndClear(this);
    Mock::VerifyAndClear(&remoting_source_);
  }

  // The receiver accepts a remoting OFFER that the source cancelled. The
  // receiver is then in remoting mode, so expect a mirroring OFFER and no
  // start of remoting.
  void AcceptCancelledRemotingOffer() {
    ASSERT_EQ(cast_mode_, "remoting");
    EXPECT_CALL(*this, OnError(_)).Times(0);
    EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer));
    EXPECT_CALL(remoting_source_, OnStarted()).Times(0);
    EXPECT_CALL(remoting_source_, OnSinkAvailable(_)).Times(0);
    GenerateAndReplyWithAnswer();
    task_environment_.RunUntilIdle();
    cast_mode_ = "mirroring";
    Mock::VerifyAndClear(this);
    Mock::VerifyAndClear(&remoting_source_);
  }

  // A remoting OFFER that the source cancelled times out. Mirroring never
  // stopped, so expect no OFFER and no error, and expect that remoting can
  // start again.
  void TimeOutCancelledRemotingOffer() {
    ASSERT_EQ(cast_mode_, "remoting");
    EXPECT_CALL(*this, LogErrorMessage(_));
    EXPECT_CALL(*this, DidStop()).Times(0);
    EXPECT_CALL(*this, OnError(_)).Times(0);
    EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer)).Times(0);
    EXPECT_CALL(remoting_source_, OnStartFailed(_)).Times(0);
    EXPECT_CALL(remoting_source_, OnSinkAvailable(_));
    session_host_->OnError(session_host_->session_.get(),
                           openscreen::Error::Code::kAnswerTimeout);
    task_environment_.RunUntilIdle();
    cast_mode_ = "mirroring";
    Mock::VerifyAndClear(this);
    Mock::VerifyAndClear(&remoting_source_);
  }

  // Replies to a mirroring OFFER, and expects that remoting can start again.
  void RestartMirroringAndExpectSinkAvailable() {
    ASSERT_EQ(cast_mode_, "mirroring");
    EXPECT_CALL(*this, OnError(_)).Times(0);
    EXPECT_CALL(remoting_source_, OnSinkAvailable(_));
    GenerateAndReplyWithAnswer();
    task_environment_.RunUntilIdle();
    Mock::VerifyAndClear(this);
    Mock::VerifyAndClear(&remoting_source_);
  }

  // `remoter_already_stopped` is true if the source cancelled a remoting OFFER
  // that is still in flight.
  void SwitchSourceTab(bool remoter_already_stopped = false) {
    ExpectStreamsToStart();
    EXPECT_CALL(*video_host_, OnStopped());
    EXPECT_CALL(*this, OnConnectToRemotingSource());
    EXPECT_CALL(*this, OnSourceChanged());

    if (cast_mode_ == "remoting") {
      EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer));
      EXPECT_CALL(*this, OnError(_)).Times(0);
      // GET_CAPABILITIES is only sent once at the start of mirroring.
      EXPECT_CALL(*this,
                  OnOutboundMessage(SenderMessage::Type::kGetCapabilities))
          .Times(0);
      if (!remoter_already_stopped) {
        const RemotingStopReason reason = RemotingStopReason::LOCAL_PLAYBACK;
        EXPECT_CALL(remoting_source_, OnStopped(reason));
      }
    }

    ASSERT_TRUE(session_host_);
    session_host_->SwitchSourceTab();
    task_environment_.RunUntilIdle();

    // Offer/Answer calls are unnecessary when switching from mirroring to
    // mirroring.
    if (cast_mode_ != "mirroring") {
      cast_mode_ = "mirroring";
      GenerateAndReplyWithAnswer();
      task_environment_.RunUntilIdle();
    }

    Mock::VerifyAndClear(this);
    Mock::VerifyAndClear(&remoting_source_);
  }

  void PushNonFatalAudioCaptureError() {
    ASSERT_TRUE(session_host_->state_ !=
                OpenscreenSessionHost::State::kStopped);

    FrameSenderConfig config;
    config.audio_codec_params =
        media::cast::AudioCodecParams{media::AudioCodec::kOpus};

    PushAudioEncoderStatus(
        config, media::cast::OperationalStatus::STATUS_CODEC_REINIT_PENDING);

    // An ignored status should not stop the session or pause capture.
    ASSERT_NE(session_host_->state_, OpenscreenSessionHost::State::kStopped);
  }

  // Simulates the old source's audio stream failing right before a source
  // switch, as happens when the browser closes it as part of the switch, then
  // switches the source tab. The stale error must not stop the session.
  void SwitchSourceTabAfterOldAudioStreamFails() {
    ASSERT_TRUE(session_host_->audio_capturing_callback_);
    static_cast<media::AudioCapturerSource::CaptureCallback*>(
        session_host_->audio_capturing_callback_.get())
        ->OnCaptureError(media::AudioCapturerSource::ErrorCode::kSocketError,
                         "Socket closed unexpectedly");
    EXPECT_CALL(*this, OnError(_)).Times(0);
    SwitchSourceTab();
    ASSERT_NE(session_host_->state_, OpenscreenSessionHost::State::kStopped);
    ASSERT_TRUE(session_host_->audio_capturing_callback_);
  }

  // Queues an audio capture error and then stops audio capture, as happens on
  // any audio teardown path while the browser closes the stream. The queued
  // error must be dropped rather than stop the session.
  void StopCapturingAudioWithQueuedError() {
    ASSERT_TRUE(session_host_->audio_capturing_callback_);
    static_cast<media::AudioCapturerSource::CaptureCallback*>(
        session_host_->audio_capturing_callback_.get())
        ->OnCaptureError(media::AudioCapturerSource::ErrorCode::kSocketError,
                         "Socket closed unexpectedly");
    session_host_->StopCapturingAudio();

    // Run the queued error task, if any, which was posted before this one.
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
    ASSERT_NE(session_host_->state_, OpenscreenSessionHost::State::kStopped);
  }

  // Switches the source tab after the session stopped. The switch must be
  // ignored rather than crash or notify the observer.
  void SwitchSourceTabAfterSessionStopped() {
    ASSERT_EQ(session_host_->state_, OpenscreenSessionHost::State::kStopped);
    EXPECT_CALL(*this, OnSourceChanged()).Times(0);
    session_host_->SwitchSourceTab();
    // Flush the observer pipe so that an unexpected OnSourceChanged() is seen.
    session_observer_receiver_.FlushForTesting();
    ASSERT_EQ(session_host_->state_, OpenscreenSessionHost::State::kStopped);
  }

  void PushFatalAudioCaptureError() {
    ASSERT_TRUE(session_host_->state_ !=
                OpenscreenSessionHost::State::kStopped);

    FrameSenderConfig config;
    config.audio_codec_params =
        media::cast::AudioCodecParams{media::AudioCodec::kOpus};

    PushAudioEncoderStatus(
        config, media::cast::OperationalStatus::STATUS_UNSUPPORTED_CODEC);

    // A fatal encoder status update should stop the session.
    ASSERT_EQ(session_host_->state_, OpenscreenSessionHost::State::kStopped);
  }

  void RestartVideoEncoderDueToError() {
    ASSERT_TRUE(session_host_->state_ !=
                OpenscreenSessionHost::State::kStopped);

    // Uh oh! The encoder has a pending reinitialization.
    FrameSenderConfig config;
    config.use_hardware_encoder = false;
    config.video_codec_params =
        media::cast::VideoCodecParams{media::VideoCodec::kVP8};

    PushVideoEncoderStatus(
        config, media::cast::OperationalStatus::STATUS_CODEC_REINIT_PENDING);

    // A pending reinitialization should not stop the session entirely.
    ASSERT_NE(session_host_->state_, OpenscreenSessionHost::State::kStopped);

    // Then restart the encoder.
    PushVideoEncoderStatus(config,
                           media::cast::OperationalStatus::STATUS_INITIALIZED);

    // The session should be still going and the video encoder should be
    // started.
    ASSERT_NE(session_host_->state_, OpenscreenSessionHost::State::kStopped);
  }

  void SetTargetPlayoutDelay(int target_playout_delay_ms) {
    target_playout_delay_ = base::Milliseconds(target_playout_delay_ms);
  }

  void ForceLetterboxing() { force_letterboxing_ = true; }

  void SetAnswer(std::unique_ptr<openscreen::cast::Answer> answer) {
    answer_ = std::move(answer);
  }

  void SetConfirmDscpInAnswer(bool confirm) {
    confirm_dscp_in_answer_ = confirm;
  }

  MockUdpSocket* udp_socket() const { return socket_factory_->udp_socket(); }

  OpenscreenSessionHost& session_host() { return *session_host_; }

  bool IsRefreshTimerRunning() const {
    return session_host_->refresh_timer_.IsRunning();
  }

  bool IsExpectingRefreshFrame() const {
    return session_host_->expecting_a_refresh_frame_;
  }

  void FireRefreshTimer() { session_host_->OnRefreshTimerFired(); }

  void SetVideoSender(std::unique_ptr<media::cast::VideoSender> video_sender) {
    session_host_->video_sender_ = std::move(video_sender);
  }

  void PushGpuFactoryContextLost(const media::cast::FrameSenderConfig& config) {
    session_host_->OnGpuFactoryContextLost(config);
  }

  uint32_t GetVideoNetworkBandwidth() const {
    return session_host_->GetVideoNetworkBandwidth();
  }

  base::TimeDelta GetAudioTargetPlayoutDelay() const {
    return session_host_->audio_sender_
               ? session_host_->audio_sender_->GetTargetPlayoutDelay()
               : base::TimeDelta();
  }

  double GetVideoSenderMaxFrameRate() const {
    return session_host_->video_sender_
               ? session_host_->video_sender_->GetMaxFrameRate()
               : 0.0;
  }

  void UpdateBandwidthEstimate(int bandwidth_estimate) {
    session_host_->UpdateBandwidthEstimate(bandwidth_estimate);
  }

  void PostAudioCaptureErrorForTesting(
      media::AudioCapturerSource::ErrorCode code,
      const std::string& message) {
    static_cast<media::AudioCapturerSource::CaptureCallback*>(
        session_host_->audio_capturing_callback_.get())
        ->OnCaptureError(code, message);
  }

  void FlushSessionObserverForTesting() {
    session_observer_receiver_.FlushForTesting();
  }

  void InsertVideoFrame(scoped_refptr<media::VideoFrame> video_frame) {
    session_host_->InsertVideoFrame(std::move(video_frame));
  }

  void RestartVideoCaptureWithParams(const media::VideoCaptureParams& params) {
    ASSERT_TRUE(session_host_->video_capture_client_);
    session_host_->video_capture_client_->RestartWithParams(
        params, base::BindRepeating(&OpenscreenSessionHost::InsertVideoFrame,
                                    session_host_->weak_factory_.GetWeakPtr()));
  }

  const openscreen::cast::SenderMessage& last_sent_offer() const {
    EXPECT_TRUE(last_sent_offer_);
    return *last_sent_offer_;
  }

  void set_run_loop_quit_closure(base::OnceClosure closure) {
    run_loop_quit_closure_ = std::move(closure);
  }

  base::test::TaskEnvironment& task_environment() { return task_environment_; }

  void PushAudioEncoderStatus(const media::cast::FrameSenderConfig& config,
                              media::cast::OperationalStatus status) {
    session_host_->OnAudioEncoderStatus(config, status);
  }

  void PushVideoEncoderStatus(const media::cast::FrameSenderConfig& config,
                              media::cast::OperationalStatus status) {
    session_host_->OnVideoEncoderStatus(config, status);
  }

  const std::vector<media::cast::FrameSenderConfig>& LastOfferedVideoConfigs() {
    return session_host_->last_offered_video_configs_;
  }

  void SetSupportedProfiles(
      media::VideoEncodeAccelerator::SupportedProfiles profiles) {
    session_host_->supported_profiles_ = std::move(profiles);
  }

  void AssertCodecWasOffered(media::VideoCodec codec,
                             bool use_hardware_encoder = false) {
    // First check that is was actually included in the offer.
    const auto& offer = std::get<Offer>(last_sent_offer().body);
    ASSERT_TRUE(std::any_of(
        offer.video_streams.begin(), offer.video_streams.end(),
        [codec](const VideoStream& stream) {
          return stream.codec == media::cast::ToOpenscreenVideoCodec(codec);
        }));

    // Ensure that we recorded it as a last offered video config, with the right
    // selection of hardware or software encoding.
    ASSERT_TRUE(std::any_of(
        LastOfferedVideoConfigs().begin(), LastOfferedVideoConfigs().end(),
        [codec,
         use_hardware_encoder](const media::cast::FrameSenderConfig& config) {
          return config.video_codec() == codec &&
                 config.use_hardware_encoder == use_hardware_encoder;
        }));
  }

  void AssertCodecWasNotOffered(media::VideoCodec codec) {
    const auto& offer = std::get<Offer>(last_sent_offer().body);
    ASSERT_FALSE(std::any_of(
        offer.video_streams.begin(), offer.video_streams.end(),
        [codec](const VideoStream& stream) {
          return stream.codec == media::cast::ToOpenscreenVideoCodec(codec);
        }));

    ASSERT_FALSE(std::any_of(
        LastOfferedVideoConfigs().begin(), LastOfferedVideoConfigs().end(),
        [codec](const media::cast::FrameSenderConfig& config) {
          return config.video_codec() == codec;
        }));
  }

 protected:
  // Must be declared before `task_environment_` so feature overrides are
  // installed before ThreadPool workers start and torn down after they join.
  base::test::ScopedFeatureList scoped_feature_list_;
  std::unique_ptr<FakeVideoCaptureHost> video_host_;

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  NiceMock<MockRemotingSource> remoting_source_;
  std::unique_ptr<OpenscreenSessionHost> session_host_;

 private:
  const net::IPEndPoint receiver_endpoint_ = GetFreeLocalPort();
  mojo::Receiver<mojom::ResourceProvider> resource_provider_receiver_{this};
  mojo::Receiver<mojom::SessionObserver> session_observer_receiver_{this};
  mojo::Receiver<mojom::CastMessageChannel> outbound_channel_receiver_{this};
  mojo::Remote<mojom::CastMessageChannel> inbound_channel_;
  SessionType session_type_ = SessionType::AUDIO_AND_VIDEO;
  bool is_remote_playback_ = false;
  mojo::Remote<media::mojom::Remoter> remoter_;
  std::string cast_mode_;
  base::TimeDelta target_playout_delay_{kDefaultPlayoutDelay};
  bool force_letterboxing_{false};

  base::OnceClosure session_host_deletion_cb_;
  mojo::PendingRemote<mojom::AudioStreamCreatorClient>
      audio_stream_creator_client_;
  std::unique_ptr<MockSocketFactory> socket_factory_;
  std::unique_ptr<openscreen::cast::Answer> answer_;
  bool confirm_dscp_in_answer_ = false;

  // Start above 100000 so receiver SSRCs never collide with sender SSRCs
  // generated by openscreen::cast::GenerateSsrc(), which selects in [1,
  // 100000].
  int next_receiver_ssrc_{100001};
  std::optional<openscreen::cast::SenderMessage> last_sent_offer_;
  base::OnceClosure run_loop_quit_closure_;
};

TEST_F(OpenscreenSessionHostTest, AudioOnlyMirroring) {
  CreateSession(SessionType::AUDIO_ONLY);
  StartSession();
  StopSession();
}

TEST_F(OpenscreenSessionHostTest, VideoOnlyMirroring) {
  SetTargetPlayoutDelay(1000);
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();
  CaptureOneVideoFrame();
  StopSession();
}

TEST_F(OpenscreenSessionHostTest, AudioAndVideoMirroring) {
  SetTargetPlayoutDelay(150);
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  StopSession();
}

// TODO(crbug.com/1363512): Remove support for sender side letterboxing.
TEST_F(OpenscreenSessionHostTest, AnswerWithConstraints) {
  SetAnswer(std::make_unique<openscreen::cast::Answer>(kAnswerWithConstraints));
  media::VideoCaptureParams::SuggestedConstraints expected_constraints = {
      .min_frame_size = gfx::Size(320, 180),
      .max_frame_size = gfx::Size(1280, 720),
      .fixed_aspect_ratio = true};
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  StopSession();
  EXPECT_EQ(video_host_->GetVideoCaptureParams().SuggestConstraints(),
            expected_constraints);
}

// TODO(crbug.com/1363512): Remove support for sender side letterboxing.
TEST_F(OpenscreenSessionHostTest, AnswerWithConstraintsLetterboxForced) {
  ForceLetterboxing();
  SetAnswer(std::make_unique<openscreen::cast::Answer>(kAnswerWithConstraints));
  media::VideoCaptureParams::SuggestedConstraints expected_constraints = {
      .min_frame_size = gfx::Size(320, 180),
      .max_frame_size = gfx::Size(1280, 720),
      .fixed_aspect_ratio = true};
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  StopSession();
  EXPECT_EQ(video_host_->GetVideoCaptureParams().SuggestConstraints(),
            expected_constraints);
}

class OpenscreenSessionHost60FpsTest : public OpenscreenSessionHostTest {
 public:
  OpenscreenSessionHost60FpsTest()
      : OpenscreenSessionHostTest({features::kCastStreaming60fps}, {}) {}
};

class OpenscreenSessionHost30FpsTest : public OpenscreenSessionHostTest {
 public:
  OpenscreenSessionHost30FpsTest()
      : OpenscreenSessionHostTest({}, {features::kCastStreaming60fps}) {}
};

TEST_F(OpenscreenSessionHost60FpsTest,
       Preserves60FpsWhenAnswerOmitsDisplayAndConstraints) {
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();
  EXPECT_EQ(video_host_->GetVideoCaptureParams().requested_format.frame_rate,
            60.0f);
  EXPECT_EQ(mirror_settings()->max_frame_rate(), 60.0);
  EXPECT_EQ(GetVideoSenderMaxFrameRate(), 60.0);
  StopSession();
}

TEST_F(OpenscreenSessionHost60FpsTest,
       Keeps60FpsVideoCaptureWhenAnswerSupports60Fps) {
  openscreen::cast::Answer answer_1080p60 = kAnswerWithConstraints;
  answer_1080p60.display = openscreen::cast::DisplayDescription{
      openscreen::cast::Dimensions{1920, 1080, {60, 1}},
      openscreen::cast::AspectRatio{16, 9},
      openscreen::cast::AspectRatioConstraint::kFixed,
  };
  SetAnswer(std::make_unique<openscreen::cast::Answer>(answer_1080p60));

  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();
  EXPECT_EQ(video_host_->GetVideoCaptureParams().requested_format.frame_rate,
            60.0f);
  EXPECT_EQ(video_host_->GetVideoCaptureParams().requested_format.frame_size,
            gfx::Size(1920, 1080));
  StopSession();
}

TEST_F(OpenscreenSessionHost30FpsTest,
       DoesNotExceedSenderFrameRateWhenAnswerSupportsHigherFrameRate) {
  SetAnswer(std::make_unique<openscreen::cast::Answer>(kAnswerWithConstraints));

  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();
  EXPECT_EQ(video_host_->GetVideoCaptureParams().requested_format.frame_rate,
            30.0f);
  StopSession();
}

TEST_F(OpenscreenSessionHost60FpsTest,
       ClampsVideoCaptureFrameRateToReceiverDisplayLimit) {
  openscreen::cast::Answer answer_24fps{.udp_port = 1234};
  answer_24fps.display = openscreen::cast::DisplayDescription{
      openscreen::cast::Dimensions{1280, 720, {24, 1}},
      openscreen::cast::AspectRatio{16, 9},
      openscreen::cast::AspectRatioConstraint::kFixed,
  };
  SetAnswer(std::make_unique<openscreen::cast::Answer>(answer_24fps));

  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();
  EXPECT_EQ(video_host_->GetVideoCaptureParams().requested_format.frame_rate,
            24.0f);
  EXPECT_EQ(video_host_->GetVideoCaptureParams().requested_format.frame_size,
            gfx::Size(1280, 720));
  EXPECT_EQ(mirror_settings()->max_frame_rate(), 24.0);
  StopSession();
}

TEST_F(OpenscreenSessionHost60FpsTest, IgnoresNonPositiveRecommendedFrameRate) {
  CreateSession(SessionType::VIDEO_ONLY);

  openscreen::cast::SessionConfig config(
      1, 2, 90000, 1, std::chrono::milliseconds(400), {}, {});
  openscreen::cast::SenderSession::ConfiguredSenders senders;
  senders.video_sender = std::make_unique<NiceMock<MockSender>>(config);
  senders.video_config.codec = openscreen::cast::VideoCodec::kVp8;

  openscreen::cast::capture_recommendations::Recommendations recommendations;
  recommendations.video.maximum =
      openscreen::cast::Dimensions{1280, 720, {0, 1}};

  base::RunLoop capture_started_loop;
  base::RunLoop did_start_loop;
  EXPECT_CALL(*this, OnGetVideoCaptureHost()).WillOnce([&]() {
    video_host_->set_on_started_callback(capture_started_loop.QuitClosure());
  });
  EXPECT_CALL(*this, OnCreateAudioStream()).Times(0);
  EXPECT_CALL(*this, OnError(_)).Times(0);
  EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kGetCapabilities));
  EXPECT_CALL(*this, DidStart())
      .WillOnce(InvokeWithoutArgs(&did_start_loop, &base::RunLoop::Quit));
  session_host().OnNegotiated(nullptr, std::move(senders), recommendations);
  capture_started_loop.Run();
  did_start_loop.Run();

  EXPECT_EQ(video_host_->GetVideoCaptureParams().requested_format.frame_rate,
            60.0f);
  EXPECT_EQ(video_host_->GetVideoCaptureParams().requested_format.frame_size,
            gfx::Size(1280, 720));
  EXPECT_EQ(mirror_settings()->max_frame_rate(), 60.0);
  StopSession();
}

TEST_F(OpenscreenSessionHostTest, AnswerTimeout) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  SignalAnswerTimeout();
}

TEST_F(OpenscreenSessionHostTest, IgnoresNonFatalAudioCaptureErrors) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  PushNonFatalAudioCaptureError();
}

TEST_F(OpenscreenSessionHostTest, StopsSessionOnAudioCaptureError) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  PushFatalAudioCaptureError();
}

TEST_F(OpenscreenSessionHostTest,
       PauseAndUnpauseDueToVideoEncoderStatusChange) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  RestartVideoEncoderDueToError();
  StopSession();
}

TEST_F(OpenscreenSessionHostTest, ResumeVideoCapture) {
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();

  // WE should pause the session twice, and only resume once.
  EXPECT_CALL(*video_host_, OnPaused()).Times(2);
  EXPECT_CALL(*video_host_, OnResumed());

  // Pause video capture.
  PauseCapturingVideo();

  // Resume with the same parameters.
  EXPECT_TRUE(TryResumeCapturingVideo());

  // Pause again.
  PauseCapturingVideo();

  // Change the video capture parameters.
  mirror_settings()->SetMaxResolutionConstraints(gfx::Size(1280, 720));

  // Resume with different parameters.
  EXPECT_FALSE(TryResumeCapturingVideo());

  StopSession();
}

TEST_F(OpenscreenSessionHostTest, SwitchToAndFromRemoting) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  SendRemotingCapabilities();
  StartRemoting();
  RemotingStarted();
  StopRemotingAndRestartMirroring();
  StopSession();
}

TEST_F(OpenscreenSessionHostTest, SwitchFromRemotingForRemotePlayback) {
  CreateSession(SessionType::AUDIO_AND_VIDEO, true);
  StartSession();
  StartRemoting();
  RemotingStarted();
  StopRemotingAndStopSession();
}

TEST_F(OpenscreenSessionHostTest, RemotingNotSupported) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  SendRemotingNotSupported();
  StopSession();
}

TEST_F(OpenscreenSessionHostTest, StopSessionWhileRemoting) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  SendRemotingCapabilities();
  StartRemoting();
  RemotingStarted();
  StopSession();
}

TEST_F(OpenscreenSessionHostTest, StartRemotingFailed) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  SendRemotingCapabilities();
  StartRemoting();
  SignalAnswerTimeout();
  CaptureOneVideoFrame();
  StopSession();
}

TEST_F(OpenscreenSessionHostTest,
       StartRemotingRejectedWithRemotingNotSupported) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  SendRemotingCapabilities();
  StartRemoting();
  SendRemotingNotSupported();
  CaptureOneVideoFrame();
  StopSession();
}

TEST_F(OpenscreenSessionHostTest,
       StartRemotingRejectedAfterHardwareEncoderErrorRenegotiatesSoftware) {
  CreateSession(SessionType::VIDEO_ONLY);
  SetSupportedProfiles(
      std::vector<media::VideoEncodeAccelerator::SupportedProfile>{
          media::VideoEncodeAccelerator::SupportedProfile(
              media::VideoCodecProfile::VP8PROFILE_ANY,
              gfx::Size{1920, 1080})});
  NegotiateMirroring();
  task_environment().RunUntilIdle();
  AssertCodecWasOffered(media::VideoCodec::kVP8, true);

  StartSession();
  SendRemotingCapabilities();
  StartRemoting();

  // Simulate a hardware encoder error while the remoting OFFER is in flight.
  FrameSenderConfig config;
  config.use_hardware_encoder = true;
  config.video_codec_params =
      media::cast::VideoCodecParams{media::VideoCodec::kVP8};
  PushVideoEncoderStatus(
      config, media::cast::OperationalStatus::STATUS_CODEC_INIT_FAILED);

  // When the in-flight remoting OFFER is rejected, fallback must renegotiate
  // mirroring with software encoding since the hardware encoder was torn down.
  SendRemotingNotSupported();
  AssertCodecWasOffered(media::VideoCodec::kVP8, false);
  GenerateAndReplyWithAnswer();
  CaptureOneVideoFrame();
  StopSession();
}

TEST_F(OpenscreenSessionHostTest, CancelRemotingThenReceiverAcceptsOffer) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  SendRemotingCapabilities();
  StartRemoting();
  CancelRemotingBeforeAnswer();
  AcceptCancelledRemotingOffer();
  RestartMirroringAndExpectSinkAvailable();
  CaptureOneVideoFrame();

  // Remoting can start again.
  StartRemoting();
  RemotingStarted();
  StopSession();
}

TEST_F(OpenscreenSessionHostTest, CancelRemotingThenOfferTimesOut) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  SendRemotingCapabilities();
  StartRemoting();
  CancelRemotingBeforeAnswer();
  TimeOutCancelledRemotingOffer();
  CaptureOneVideoFrame();

  // Remoting can start again.
  StartRemoting();
  RemotingStarted();
  StopSession();
}

TEST_F(OpenscreenSessionHostTest, CancelRemotingForRemotePlayback) {
  CreateSession(SessionType::AUDIO_AND_VIDEO, true);
  StartSession();
  StartRemoting();
  StopRemotingAndStopSession();
}

TEST_F(OpenscreenSessionHostTest, StopsSessionOnNonAnswerErrorDuringRemoting) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  SendRemotingCapabilities();
  StartRemoting();

  EXPECT_CALL(*this, DidStop());
  EXPECT_CALL(*this, OnError(SessionError::ENCODING_ERROR));
  EXPECT_CALL(*this, LogErrorMessage(_));
  PushFatalAudioCaptureError();
  task_environment_.RunUntilIdle();
}

TEST_F(OpenscreenSessionHostTest, SwitchSourceTabFromMirroring) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  SendRemotingCapabilities();
  SwitchSourceTab();
  StartRemoting();
  RemotingStarted();
  StopSession();
}

// The browser can't tell whether the session already stopped (e.g. on an audio
// capture error) when it asks to switch the source tab, so a switch request for
// a stopped session must be ignored. Regression test for
// https://crbug.com/581979270.
TEST_F(OpenscreenSessionHostTest, SwitchSourceTabAfterSessionStoppedIsIgnored) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  PushFatalAudioCaptureError();
  SwitchSourceTabAfterSessionStopped();
}

// The browser closes the old tab's audio stream when it switches the source
// tab, so an audio capture error from the old stream may be queued when the
// switch arrives. It must not stop the session. Regression test for
// https://crbug.com/581979270.
TEST_F(OpenscreenSessionHostTest, SwitchSourceTabIgnoresOldAudioStreamError) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  SendRemotingCapabilities();
  SwitchSourceTabAfterOldAudioStreamFails();
  StopSession();
}

// Any audio teardown path must drop a capture error queued by the stopped
// capturer, since the browser may have closed its stream. Regression test for
// https://crbug.com/581979270.
TEST_F(OpenscreenSessionHostTest, StopCapturingAudioDropsQueuedError) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  EXPECT_CALL(*this, OnError(_)).Times(0);
  StopCapturingAudioWithQueuedError();
  StopSession();
}

TEST_F(OpenscreenSessionHostTest, SwitchSourceTabFromRemoting) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  SendRemotingCapabilities();
  StartRemoting();
  RemotingStarted();
  SwitchSourceTab();
  StopSession();
}

TEST_F(OpenscreenSessionHostTest, SwitchSourceTabAfterCancellingRemoting) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  SendRemotingCapabilities();
  StartRemoting();
  CancelRemotingBeforeAnswer();

  // The tab switch does not wait for the receiver to reply.
  SwitchSourceTab(/*remoter_already_stopped=*/true);
  StopSession();
}

TEST_F(OpenscreenSessionHostTest, StartRemotePlaybackTimeOut) {
  CreateSession(SessionType::AUDIO_AND_VIDEO, true);
  StartSession();
  RemotePlaybackSessionTimeOut();
}

// TODO(crbug.com/40238532): reenable adaptive playout delay.
TEST_F(OpenscreenSessionHostTest, ChangeTargetPlayoutDelay) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();

  // Currently new delays are ignored due to the playout delay being bounded by
  // the minimum and maximum both being set to the default value.
  session_host().SetTargetPlayoutDelay(base::Milliseconds(300));
  EXPECT_EQ(GetAudioTargetPlayoutDelay(), kDefaultPlayoutDelay);
  EXPECT_EQ(GetAudioTargetPlayoutDelay(), kDefaultPlayoutDelay);

  StopSession();
}

TEST_F(OpenscreenSessionHostTest, UpdateBandwidthEstimate) {
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();

  auto fake_video_sender = std::make_unique<FakeVideoSender>();
  FakeVideoSender* fake_sender_ptr = fake_video_sender.get();
  SetVideoSender(std::move(fake_video_sender));

  constexpr uint32_t kMinVideoBitrate = 393216;
  constexpr int kTinyEstimate = 1000;
  constexpr int kHugeEstimate = 100000000;

  const uint32_t initial_bandwidth = GetInitialBandwidth();
  EXPECT_EQ(initial_bandwidth, GetVideoNetworkBandwidth());

  // When frames are dropped, the bandwidth should back off multiplicatively
  // toward the estimate, by at most 50% per update, instead of snapping to it.
  fake_sender_ptr->set_frames_dropped(1);
  UpdateBandwidthEstimate(kTinyEstimate);
  EXPECT_EQ(initial_bandwidth / 2, GetVideoNetworkBandwidth());

  fake_sender_ptr->set_frames_dropped(2);
  UpdateBandwidthEstimate(kTinyEstimate);
  EXPECT_EQ(initial_bandwidth / 4, GetVideoNetworkBandwidth());

  // Without new frame drops, a low estimate should not reduce the bandwidth.
  UpdateBandwidthEstimate(kTinyEstimate);
  EXPECT_EQ(initial_bandwidth / 4, GetVideoNetworkBandwidth());

  // Once congestion clears, the bandwidth should quickly recover to the level
  // in use before the last backoff...
  UpdateBandwidthEstimate(kHugeEstimate);
  EXPECT_EQ(initial_bandwidth * 3 / 8, GetVideoNetworkBandwidth());
  UpdateBandwidthEstimate(kHugeEstimate);
  EXPECT_EQ(initial_bandwidth / 2, GetVideoNetworkBandwidth());

  // ...and then increase conservatively.
  const uint32_t after_conservative_increase = initial_bandwidth / 2 * 11 / 10;
  UpdateBandwidthEstimate(kHugeEstimate);
  EXPECT_EQ(after_conservative_increase, GetVideoNetworkBandwidth());

  // A frame drop with a high estimate should still back off, by 15%.
  fake_sender_ptr->set_frames_dropped(3);
  UpdateBandwidthEstimate(kHugeEstimate);
  const uint32_t after_15_percent_backoff =
      after_conservative_increase * 85 / 100;
  EXPECT_EQ(after_15_percent_backoff, GetVideoNetworkBandwidth());

  // Increases are limited to 80% of the bandwidth estimate.
  const uint32_t capped_usable = after_15_percent_backoff + 100000;
  UpdateBandwidthEstimate(capped_usable * 5 / 4);
  EXPECT_EQ(capped_usable, GetVideoNetworkBandwidth());

  // Sustained frame drops should reduce the bandwidth down to the minimum.
  for (int i = 0; i < 10; ++i) {
    fake_sender_ptr->set_frames_dropped(4 + i);
    UpdateBandwidthEstimate(kTinyEstimate);
  }
  EXPECT_EQ(kMinVideoBitrate, GetVideoNetworkBandwidth());

  StopSession();
}

TEST_F(OpenscreenSessionHostTest,
       UpdateBandwidthEstimateUsesLegacyBehaviorWhenBackoffDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      features::kCastStreamingGradualBandwidthBackoff);
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();

  auto fake_video_sender = std::make_unique<FakeVideoSender>();
  FakeVideoSender* fake_sender_ptr = fake_video_sender.get();
  SetVideoSender(std::move(fake_video_sender));

  const uint32_t initial_bandwidth = GetInitialBandwidth();
  EXPECT_EQ(initial_bandwidth, GetVideoNetworkBandwidth());

  // Without frame drops, a low estimate should not reduce the bandwidth.
  const int low_estimate = initial_bandwidth / 2;
  UpdateBandwidthEstimate(low_estimate);
  EXPECT_EQ(initial_bandwidth, GetVideoNetworkBandwidth());

  // With frame drops, the bandwidth snaps straight down to 80% of the
  // estimate, instead of backing off gradually.
  fake_sender_ptr->set_frames_dropped(1);
  UpdateBandwidthEstimate(low_estimate);
  const uint32_t snapped_bandwidth = static_cast<uint32_t>(0.8 * low_estimate);
  EXPECT_EQ(snapped_bandwidth, GetVideoNetworkBandwidth());

  // Recovery is always conservative, with no fast recovery.
  UpdateBandwidthEstimate(100000000);
  EXPECT_EQ(static_cast<uint32_t>(snapped_bandwidth * 1.1),
            GetVideoNetworkBandwidth());

  StopSession();
}

TEST_F(OpenscreenSessionHostTest, BacksOffOnFrameDropsAfterEncodingByDefault) {
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();

  auto fake_video_sender = std::make_unique<FakeVideoSender>();
  FakeVideoSender* fake_sender_ptr = fake_video_sender.get();
  SetVideoSender(std::move(fake_video_sender));

  const uint32_t initial_bandwidth = GetInitialBandwidth();
  fake_sender_ptr->set_frames_dropped_after_encoding(1);
  UpdateBandwidthEstimate(1000);
  EXPECT_EQ(initial_bandwidth / 2, GetVideoNetworkBandwidth());

  StopSession();
}

TEST_F(OpenscreenSessionHostTest,
       OnlyBacksOffOnFrameDropsBeforeEncodingWhenConfigured) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kCastStreamingGradualBandwidthBackoff,
      {{"congestion_signal", "before_encoding"}});
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();

  auto fake_video_sender = std::make_unique<FakeVideoSender>();
  FakeVideoSender* fake_sender_ptr = fake_video_sender.get();
  SetVideoSender(std::move(fake_video_sender));

  const uint32_t initial_bandwidth = GetInitialBandwidth();
  fake_sender_ptr->set_frames_dropped_after_encoding(1);
  UpdateBandwidthEstimate(1000);
  EXPECT_EQ(initial_bandwidth, GetVideoNetworkBandwidth());

  fake_sender_ptr->set_frames_dropped(1);
  UpdateBandwidthEstimate(1000);
  EXPECT_EQ(initial_bandwidth / 2, GetVideoNetworkBandwidth());

  StopSession();
}

TEST_F(OpenscreenSessionHostTest,
       OnlyBacksOffOnFrameDropsAfterEncodingWhenConfigured) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kCastStreamingGradualBandwidthBackoff,
      {{"congestion_signal", "after_encoding"}});
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();

  auto fake_video_sender = std::make_unique<FakeVideoSender>();
  FakeVideoSender* fake_sender_ptr = fake_video_sender.get();
  SetVideoSender(std::move(fake_video_sender));

  const uint32_t initial_bandwidth = GetInitialBandwidth();
  fake_sender_ptr->set_frames_dropped(1);
  UpdateBandwidthEstimate(1000);
  EXPECT_EQ(initial_bandwidth, GetVideoNetworkBandwidth());

  fake_sender_ptr->set_frames_dropped_after_encoding(1);
  UpdateBandwidthEstimate(1000);
  EXPECT_EQ(initial_bandwidth / 2, GetVideoNetworkBandwidth());

  StopSession();
}

TEST_F(OpenscreenSessionHostTest, UsesBandwidthBackoffParams) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kCastStreamingGradualBandwidthBackoff,
      {{"min_backoff_factor", "0.7"},
       {"max_backoff_factor", "0.9"},
       {"fast_recovery_increase", "1.2"}});
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();

  auto fake_video_sender = std::make_unique<FakeVideoSender>();
  FakeVideoSender* fake_sender_ptr = fake_video_sender.get();
  SetVideoSender(std::move(fake_video_sender));

  const uint32_t initial_bandwidth = GetInitialBandwidth();

  // A very low estimate backs off by the largest allowed step, 30%.
  fake_sender_ptr->set_frames_dropped(1);
  UpdateBandwidthEstimate(1000);
  const uint32_t backed_off = static_cast<uint32_t>(initial_bandwidth * 0.7);
  EXPECT_EQ(backed_off, GetVideoNetworkBandwidth());

  // Recovery uses the configured fast recovery increase.
  UpdateBandwidthEstimate(100000000);
  EXPECT_EQ(static_cast<uint32_t>(backed_off * 1.2),
            GetVideoNetworkBandwidth());

  StopSession();
}

TEST_F(OpenscreenSessionHostTest, ClampsInvalidBandwidthBackoffParams) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kCastStreamingGradualBandwidthBackoff,
      {{"min_backoff_factor", "0"},
       {"max_backoff_factor", "0.05"},
       {"conservative_increase", "0.5"},
       {"fast_recovery_increase", "0.5"}});
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();

  auto fake_video_sender = std::make_unique<FakeVideoSender>();
  FakeVideoSender* fake_sender_ptr = fake_video_sender.get();
  SetVideoSender(std::move(fake_video_sender));

  const uint32_t initial_bandwidth = GetInitialBandwidth();

  // Both backoff factors are clamped to 0.1, so bandwidth can't drop to zero.
  fake_sender_ptr->set_frames_dropped(1);
  UpdateBandwidthEstimate(1000);
  const uint32_t backed_off = static_cast<uint32_t>(initial_bandwidth * 0.1);
  EXPECT_EQ(backed_off, GetVideoNetworkBandwidth());

  // Increases are clamped to at least 1.0, so bandwidth never shrinks while
  // recovering.
  UpdateBandwidthEstimate(100000000);
  EXPECT_EQ(backed_off, GetVideoNetworkBandwidth());

  StopSession();
}

TEST_F(OpenscreenSessionHostTest, RecordsBandwidthReductionsPerMinute) {
  base::HistogramTester histogram_tester;
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();

  auto fake_video_sender = std::make_unique<FakeVideoSender>();
  FakeVideoSender* fake_sender_ptr = fake_video_sender.get();
  SetVideoSender(std::move(fake_video_sender));

  // Two reductions, and one increase that should not be counted.
  UpdateBandwidthEstimate(100000000);
  fake_sender_ptr->set_frames_dropped(1);
  UpdateBandwidthEstimate(1000);
  fake_sender_ptr->set_frames_dropped(2);
  UpdateBandwidthEstimate(1000);
  UpdateBandwidthEstimate(100000000);

  task_environment().AdvanceClock(base::Minutes(2));
  StopSession();

  histogram_tester.ExpectUniqueSample(
      "CastStreaming.Sender.Video.BandwidthReductionsPerMinute", 1, 1);
}

TEST_F(OpenscreenSessionHostTest,
       DoesNotRecordBandwidthReductionsForShortSessions) {
  base::HistogramTester histogram_tester;
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();

  auto fake_video_sender = std::make_unique<FakeVideoSender>();
  FakeVideoSender* fake_sender_ptr = fake_video_sender.get();
  SetVideoSender(std::move(fake_video_sender));

  fake_sender_ptr->set_frames_dropped(1);
  UpdateBandwidthEstimate(1000);
  task_environment().AdvanceClock(base::Seconds(30));
  StopSession();

  histogram_tester.ExpectTotalCount(
      "CastStreaming.Sender.Video.BandwidthReductionsPerMinute", 0);
}

TEST_F(OpenscreenSessionHostTest, PreservesBandwidthWhenNoFramesDropped) {
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();

  auto fake_video_sender = std::make_unique<FakeVideoSender>();
  SetVideoSender(std::move(fake_video_sender));

  EXPECT_EQ(GetInitialBandwidth(), GetVideoNetworkBandwidth());

  // Updating bandwidth estimate with a lower estimate but without frame drops
  // should not reduce the available video bandwidth.
  UpdateBandwidthEstimate(1000);
  EXPECT_EQ(GetInitialBandwidth(), GetVideoNetworkBandwidth());

  StopSession();
}

TEST_F(OpenscreenSessionHostTest,
       UpdateBandwidthEstimateIgnoredWithoutVideoSender) {
  CreateSession(SessionType::AUDIO_ONLY);
  StartSession();

  const uint32_t expected_bandwidth = GetVideoNetworkBandwidth();
  UpdateBandwidthEstimate(1000);
  EXPECT_EQ(expected_bandwidth, GetVideoNetworkBandwidth());

  StopSession();
}

TEST_F(OpenscreenSessionHostTest,
       InitialBandwidthUsesLegacyLimitWhenMaxBitrateDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(media::kCastStreamingMaxVideoBitrate);
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();

  // The initial bandwidth must not exceed the legacy 5 Mbps maximum.
  EXPECT_EQ(5000000u, GetVideoNetworkBandwidth());

  StopSession();
}

TEST_F(OpenscreenSessionHostTest,
       DoesNotCollapseBandwidthFromStaleFrameDropsBeforeStaticScreen) {
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();

  auto fake_video_sender = std::make_unique<FakeVideoSender>();
  FakeVideoSender* fake_sender_ptr = fake_video_sender.get();
  SetVideoSender(std::move(fake_video_sender));

  const uint32_t initial_bandwidth = GetInitialBandwidth();
  EXPECT_EQ(initial_bandwidth, GetVideoNetworkBandwidth());

  // A frame is dropped at session startup (when bandwidth_estimate <= 0) or
  // while bandwidth is saturated at the initial bandwidth.
  fake_sender_ptr->set_frames_dropped(1);
  UpdateBandwidthEstimate(0);
  EXPECT_EQ(initial_bandwidth, GetVideoNetworkBandwidth());

  // A frame drop during active streaming backs off by 15% toward a high
  // estimate.
  fake_sender_ptr->set_frames_dropped(2);
  UpdateBandwidthEstimate(initial_bandwidth / 4 * 5);
  EXPECT_EQ(initial_bandwidth * 85 / 100, GetVideoNetworkBandwidth());

  // Once congestion clears, it recovers.
  UpdateBandwidthEstimate(initial_bandwidth / 4 * 5);
  EXPECT_EQ(initial_bandwidth, GetVideoNetworkBandwidth());

  // Later, the screen becomes static and the bandwidth estimate drops, but no
  // new frames are dropped during the static period. Bandwidth must be
  // preserved.
  UpdateBandwidthEstimate(1000);
  EXPECT_EQ(initial_bandwidth, GetVideoNetworkBandwidth());

  StopSession();
}

TEST_F(OpenscreenSessionHostTest, InitialBandwidthIsCappedForHighMaxBitrate) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      media::kCastStreamingMaxVideoBitrate, {{"max_bitrate_mbps", "50"}});
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();

  // Sessions start at no more than 10 Mbps even if the maximum is higher.
  EXPECT_EQ(10000000u, GetVideoNetworkBandwidth());

  StopSession();
}

TEST_F(OpenscreenSessionHostTest, CanRequestRefresh) {
  CreateSession(SessionType::VIDEO_ONLY);

  // We just want to make sure this doesn't result in an error or crash.
  session_host().RequestRefreshFrame();
}

TEST_F(OpenscreenSessionHostTest, RestartRefreshTimerOnInsertVideoFrame) {
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();
  ASSERT_TRUE(IsRefreshTimerRunning());

  // Simulate static screen timeout where two refresh timer intervals fire
  // without receiving a frame, stopping the timer.
  FireRefreshTimer();
  EXPECT_TRUE(IsExpectingRefreshFrame());
  FireRefreshTimer();
  EXPECT_FALSE(IsRefreshTimerRunning());

  // When motion resumes and a frame is inserted, the refresh timer must
  // restart.
  auto frame = media::VideoFrame::CreateBlackFrame(gfx::Size(640, 480));
  frame->metadata().reference_time = base::TimeTicks::Now();
  InsertVideoFrame(std::move(frame));
  EXPECT_TRUE(IsRefreshTimerRunning());
  EXPECT_FALSE(IsExpectingRefreshFrame());

  StopSession();
}

TEST_F(OpenscreenSessionHostTest,
       VideoTimestampsZeroAnchoredAfterRemotingToMirroring) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();

  auto phase1_sender = std::make_unique<FakeVideoSender>();
  FakeVideoSender* phase1_sender_ptr = phase1_sender.get();
  SetVideoSender(std::move(phase1_sender));

  const base::TimeTicks t0 = base::TimeTicks::Now();
  video_host_->SendOneFrame(kVideoFrameSize, t0);
  video_host_->SendOneFrame(kVideoFrameSize, t0 + base::Seconds(1));
  task_environment_.RunUntilIdle();

  ASSERT_EQ(phase1_sender_ptr->inserted_frame_timestamps().size(), 2u);
  EXPECT_EQ(phase1_sender_ptr->inserted_frame_timestamps()[0],
            base::TimeDelta());
  EXPECT_EQ(phase1_sender_ptr->inserted_frame_timestamps()[1],
            base::Seconds(1));

  // Transition through remoting and back to mirroring. Video capture is paused
  // during remoting and resumed on the same VideoCaptureClient, so raw frame
  // timestamps continue from `t0` (~12s elapsed), while AudioEncoder resets to
  // zero. OpenscreenSessionHost must zero-anchor video frames for the new
  // mirroring VideoSender.
  SendRemotingCapabilities();
  StartRemoting();
  RemotingStarted();
  StopRemotingAndRestartMirroring();
  RestartMirroringAndExpectSinkAvailable();

  auto phase3_sender = std::make_unique<FakeVideoSender>();
  FakeVideoSender* phase3_sender_ptr = phase3_sender.get();
  SetVideoSender(std::move(phase3_sender));

  video_host_->SendOneFrame(kVideoFrameSize, t0 + base::Seconds(12));
  video_host_->SendOneFrame(kVideoFrameSize,
                            t0 + base::Seconds(12) + base::Milliseconds(33));
  task_environment_.RunUntilIdle();

  ASSERT_EQ(phase3_sender_ptr->inserted_frame_timestamps().size(), 2u);
  EXPECT_EQ(phase3_sender_ptr->inserted_frame_timestamps()[0],
            base::TimeDelta());
  EXPECT_EQ(phase3_sender_ptr->inserted_frame_timestamps()[1],
            base::Milliseconds(33));

  StopSession();
}

TEST_F(OpenscreenSessionHostTest,
       VideoTimestampsStayMonotonicAcrossSwitchAndParamRestart) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();

  SetVideoSender(std::make_unique<FakeVideoSender>());
  const base::TimeTicks t0 = base::TimeTicks() + base::Seconds(1);
  video_host_->SendOneFrame(kVideoFrameSize, t0);
  task_environment_.RunUntilIdle();

  // Go through Remoting -> Mirroring so the session has a non-zero
  // `video_timestamp_offset_` (13s) before mid-stream capture restarts.
  SendRemotingCapabilities();
  StartRemoting();
  RemotingStarted();
  StopRemotingAndRestartMirroring();
  RestartMirroringAndExpectSinkAvailable();

  auto fake_sender = std::make_unique<FakeVideoSender>();
  FakeVideoSender* fake_sender_ptr = fake_sender.get();
  SetVideoSender(std::move(fake_sender));

  video_host_->SendOneFrame(kVideoFrameSize, t0 + base::Seconds(12));
  video_host_->SendOneFrame(kVideoFrameSize, t0 + base::Seconds(13));
  task_environment_.RunUntilIdle();

  ASSERT_EQ(fake_sender_ptr->inserted_frame_timestamps().size(), 2u);
  EXPECT_EQ(fake_sender_ptr->inserted_frame_timestamps()[0], base::TimeDelta());
  EXPECT_EQ(fake_sender_ptr->inserted_frame_timestamps()[1], base::Seconds(1));

  // Mid-stream tab switch keeps the same VideoSender and offset, so frames
  // from a new VideoCaptureHost whose timestamps restart near zero must still
  // continue monotonically past 1s.
  SwitchSourceTab();
  video_host_->SendOneFrame(kVideoFrameSize,
                            base::TimeTicks() + base::Milliseconds(10));
  video_host_->SendOneFrame(kVideoFrameSize,
                            base::TimeTicks() + base::Milliseconds(43));
  task_environment_.RunUntilIdle();

  ASSERT_EQ(fake_sender_ptr->inserted_frame_timestamps().size(), 4u);
  EXPECT_GT(fake_sender_ptr->inserted_frame_timestamps()[2],
            fake_sender_ptr->inserted_frame_timestamps()[1]);
  EXPECT_EQ(fake_sender_ptr->inserted_frame_timestamps()[2],
            base::Seconds(1) + base::Milliseconds(11));
  EXPECT_EQ(fake_sender_ptr->inserted_frame_timestamps()[3],
            base::Seconds(1) + base::Milliseconds(44));

  // Mid-stream RestartWithParams (e.g. hardware FPS fallback) also keeps the
  // same VideoSender and offset, preserving monotonicity.
  media::VideoCaptureParams updated_params =
      video_host_->GetVideoCaptureParams();
  updated_params.requested_format.frame_rate = 15.0f;
  Mock::VerifyAndClearExpectations(video_host_.get());
  EXPECT_CALL(*video_host_, OnStopped());
  RestartVideoCaptureWithParams(updated_params);
  task_environment_.RunUntilIdle();
  Mock::VerifyAndClearExpectations(video_host_.get());

  video_host_->SendOneFrame(kVideoFrameSize,
                            base::TimeTicks() + base::Milliseconds(10));
  video_host_->SendOneFrame(kVideoFrameSize,
                            base::TimeTicks() + base::Milliseconds(43));
  task_environment_.RunUntilIdle();

  ASSERT_EQ(fake_sender_ptr->inserted_frame_timestamps().size(), 6u);
  EXPECT_GT(fake_sender_ptr->inserted_frame_timestamps()[4],
            fake_sender_ptr->inserted_frame_timestamps()[3]);
  EXPECT_EQ(fake_sender_ptr->inserted_frame_timestamps()[4],
            base::Seconds(1) + base::Milliseconds(55));
  EXPECT_EQ(fake_sender_ptr->inserted_frame_timestamps()[5],
            base::Seconds(1) + base::Milliseconds(88));

  StopSession();
}

TEST_F(OpenscreenSessionHostTest, Vp9CodecEnabledInOffer) {
  CreateSession(SessionType::VIDEO_ONLY);
  AssertCodecWasOffered(media::VideoCodec::kVP9);
}

TEST_F(OpenscreenSessionHostTest, DscpNotOfferedOrSetByDefault) {
  base::HistogramTester histogram_tester;
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  const auto& offer = std::get<Offer>(last_sent_offer().body);
  ASSERT_FALSE(offer.audio_streams.empty());
  ASSERT_FALSE(offer.video_streams.empty());
  for (const auto& stream : offer.audio_streams) {
    EXPECT_FALSE(stream.stream.receiver_rtcp_dscp.has_value());
  }
  for (const auto& stream : offer.video_streams) {
    EXPECT_FALSE(stream.stream.receiver_rtcp_dscp.has_value());
  }

  ASSERT_TRUE(udp_socket());
  SetConfirmDscpInAnswer(true);
  EXPECT_CALL(*udp_socket(), OnSetDiffServCodePoint(_)).Times(0);
  StartSession();
  Mock::VerifyAndClearExpectations(udp_socket());
  histogram_tester.ExpectUniqueSample(
      "CastStreaming.Sender.Dscp.Outcome",
      OpenscreenSessionHost::DscpOutcome::kDisabled, 1);
  histogram_tester.ExpectTotalCount("CastStreaming.Sender.Dscp.SetResult", 0);
  StopSession();
}

class OpenscreenSessionHostDscpTest : public OpenscreenSessionHostTest {
 public:
  OpenscreenSessionHostDscpTest()
      : OpenscreenSessionHostTest({features::kCastStreamingDscp}, {}) {}
};

TEST_F(OpenscreenSessionHostDscpTest, DscpOfferedAndSetWhenReceiverConfirms) {
  base::HistogramTester histogram_tester;
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  const auto& offer = std::get<Offer>(last_sent_offer().body);
  ASSERT_FALSE(offer.audio_streams.empty());
  ASSERT_FALSE(offer.video_streams.empty());

  // Sessions with video use AF41 (34) for every stream, per RFC 8837.
  constexpr uint8_t kAf41 = 34;
  for (const auto& stream : offer.audio_streams) {
    EXPECT_EQ(stream.stream.receiver_rtcp_dscp, kAf41);
  }
  for (const auto& stream : offer.video_streams) {
    EXPECT_EQ(stream.stream.receiver_rtcp_dscp, kAf41);
  }

  ASSERT_TRUE(udp_socket());
  SetConfirmDscpInAnswer(true);
  EXPECT_CALL(*udp_socket(), OnSetDiffServCodePoint(kAf41)).Times(1);
  StartSession();
  Mock::VerifyAndClearExpectations(udp_socket());
  histogram_tester.ExpectUniqueSample(
      "CastStreaming.Sender.Dscp.Outcome",
      OpenscreenSessionHost::DscpOutcome::kMarkedWithReceiverSupport, 1);
  histogram_tester.ExpectUniqueSample("CastStreaming.Sender.Dscp.SetResult",
                                      net::OK, 1);
  StopSession();
}

TEST_F(OpenscreenSessionHostDscpTest, DscpMarksEvenWhenReceiverDoesNotConfirm) {
  base::HistogramTester histogram_tester;
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  const auto& offer = std::get<Offer>(last_sent_offer().body);
  ASSERT_FALSE(offer.audio_streams.empty());
  ASSERT_FALSE(offer.video_streams.empty());

  constexpr uint8_t kAf41 = 34;
  for (const auto& stream : offer.audio_streams) {
    EXPECT_EQ(stream.stream.receiver_rtcp_dscp, kAf41);
  }
  for (const auto& stream : offer.video_streams) {
    EXPECT_EQ(stream.stream.receiver_rtcp_dscp, kAf41);
  }

  ASSERT_TRUE(udp_socket());
  EXPECT_CALL(*udp_socket(), OnSetDiffServCodePoint(kAf41)).Times(1);
  StartSession();
  Mock::VerifyAndClearExpectations(udp_socket());
  histogram_tester.ExpectUniqueSample(
      "CastStreaming.Sender.Dscp.Outcome",
      OpenscreenSessionHost::DscpOutcome::kMarkedSansReceiverSupport, 1);
  histogram_tester.ExpectUniqueSample("CastStreaming.Sender.Dscp.SetResult",
                                      net::OK, 1);
  StopSession();
}

TEST_F(OpenscreenSessionHostDscpTest,
       DscpMarksEvenWhenReceiverConfirmsOnlySubset) {
  base::HistogramTester histogram_tester;
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  const auto& offer = std::get<Offer>(last_sent_offer().body);
  ASSERT_FALSE(offer.audio_streams.empty());
  ASSERT_FALSE(offer.video_streams.empty());

  auto partial_answer = std::make_unique<openscreen::cast::Answer>();
  partial_answer->udp_port = 1234;
  partial_answer->receiver_rtcp_dscp = {offer.audio_streams[0].stream.index};
  SetAnswer(std::move(partial_answer));

  constexpr uint8_t kAf41 = 34;
  ASSERT_TRUE(udp_socket());
  EXPECT_CALL(*udp_socket(), OnSetDiffServCodePoint(kAf41)).Times(1);
  StartSession();
  Mock::VerifyAndClearExpectations(udp_socket());
  histogram_tester.ExpectUniqueSample(
      "CastStreaming.Sender.Dscp.Outcome",
      OpenscreenSessionHost::DscpOutcome::kMarkedSansReceiverSupport, 1);
  histogram_tester.ExpectUniqueSample("CastStreaming.Sender.Dscp.SetResult",
                                      net::OK, 1);
  StopSession();
}

TEST_F(OpenscreenSessionHostDscpTest, DscpSetErrorDoesNotFailSession) {
  base::HistogramTester histogram_tester;
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  ASSERT_TRUE(udp_socket());
  SetConfirmDscpInAnswer(true);
  udp_socket()->set_dscp_result(net::ERR_NOT_IMPLEMENTED);

  constexpr uint8_t kAf41 = 34;
  EXPECT_CALL(*udp_socket(), OnSetDiffServCodePoint(kAf41)).Times(1);
  StartSession();
  Mock::VerifyAndClearExpectations(udp_socket());
  histogram_tester.ExpectUniqueSample(
      "CastStreaming.Sender.Dscp.Outcome",
      OpenscreenSessionHost::DscpOutcome::kMarkedWithReceiverSupport, 1);
  histogram_tester.ExpectUniqueSample("CastStreaming.Sender.Dscp.SetResult",
                                      -net::ERR_NOT_IMPLEMENTED, 1);

  // Streaming must continue normally even when setting DSCP fails.
  CaptureOneVideoFrame();
  StopSession();
}

TEST_F(OpenscreenSessionHostTest, Av1CodecEnabledInOffer) {
// Cast streaming of AV1 is desktop only.
#if !BUILDFLAG(IS_ANDROID) && BUILDFLAG(ENABLE_LIBAOM)
  base::test::ScopedFeatureList feature_list(media::kCastStreamingAv1);
  CreateSession(SessionType::VIDEO_ONLY);
  AssertCodecWasOffered(media::VideoCodec::kAV1);
#endif
}

TEST_F(OpenscreenSessionHostTest, ShouldEnableHardwareVp8EncodingIfSupported) {
  CreateSession(SessionType::VIDEO_ONLY);

  // Mock the profiles to enable VP8 hardware encode.
  SetSupportedProfiles(
      std::vector<media::VideoEncodeAccelerator::SupportedProfile>{
          media::VideoEncodeAccelerator::SupportedProfile(
              media::VideoCodecProfile::VP8PROFILE_ANY,
              gfx::Size{1920, 1080})});
  base::RunLoop run_loop;
  set_run_loop_quit_closure(run_loop.QuitClosure());
  NegotiateMirroring();
  run_loop.Run();

  AssertCodecWasOffered(media::VideoCodec::kVP8, true);
}

TEST_F(OpenscreenSessionHostTest, ShouldEnableHardwareAv1EncodingIfSupported) {
  base::test::ScopedFeatureList feature_list(media::kCastStreamingAv1);
  CreateSession(SessionType::VIDEO_ONLY);

  // Mock the profiles to enable AV1 hardware encode.
  SetSupportedProfiles(
      std::vector<media::VideoEncodeAccelerator::SupportedProfile>{
          media::VideoEncodeAccelerator::SupportedProfile(
              media::VideoCodecProfile::AV1PROFILE_PROFILE_MAIN,
              gfx::Size{1920, 1080})});
  base::RunLoop run_loop;
  set_run_loop_quit_closure(run_loop.QuitClosure());
  NegotiateMirroring();
  run_loop.Run();

  AssertCodecWasOffered(media::VideoCodec::kAV1, true);
}

TEST_F(OpenscreenSessionHostTest,
       ShouldDisableHardwareAv1EncodingIfSwitchPresent) {
  base::test::ScopedFeatureList feature_list(media::kCastStreamingAv1);
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kCastStreamingForceDisableHardwareAv1);
  CreateSession(SessionType::VIDEO_ONLY);

  // Mock the profiles to enable AV1 hardware encode.
  SetSupportedProfiles(
      std::vector<media::VideoEncodeAccelerator::SupportedProfile>{
          media::VideoEncodeAccelerator::SupportedProfile(
              media::VideoCodecProfile::AV1PROFILE_PROFILE_MAIN,
              gfx::Size{1920, 1080})});
  base::RunLoop run_loop;
  set_run_loop_quit_closure(run_loop.QuitClosure());
  NegotiateMirroring();
  run_loop.Run();

#if BUILDFLAG(ENABLE_LIBAOM)
  // We should have offered AV1 with hardware DISABLED because of the switch.
  AssertCodecWasOffered(media::VideoCodec::kAV1, false);
#else
  AssertCodecWasNotOffered(media::VideoCodec::kAV1);
#endif
}

TEST_F(OpenscreenSessionHostTest,
       ShouldDisableHardwareEncodingIfEncoderReportsAnIssue) {
  CreateSession(SessionType::VIDEO_ONLY);

  // Mock the profiles to enable VP8 hardware encode.
  SetSupportedProfiles(
      std::vector<media::VideoEncodeAccelerator::SupportedProfile>{
          media::VideoEncodeAccelerator::SupportedProfile(
              media::VideoCodecProfile::VP8PROFILE_ANY,
              gfx::Size{1920, 1080})});
  NegotiateMirroring();
  task_environment().RunUntilIdle();

  // We should have offered VP8 with hardware ENABLED.
  AssertCodecWasOffered(media::VideoCodec::kVP8, true);

  // Oh no! The encoder had a problem.
  FrameSenderConfig config;
  config.use_hardware_encoder = true;
  config.video_codec_params =
      media::cast::VideoCodecParams{media::VideoCodec::kVP8};
  PushVideoEncoderStatus(
      config, media::cast::OperationalStatus::STATUS_CODEC_INIT_FAILED);

  // This should have forced a renegotiation with hardware DISABLED.
  AssertCodecWasOffered(media::VideoCodec::kVP8, false);
}

TEST_F(OpenscreenSessionHostTest,
       ShouldDisableHardwareEncodingIfGpuContextLost) {
  CreateSession(SessionType::VIDEO_ONLY);

  // Mock the profiles to enable VP9 hardware encode.
  SetSupportedProfiles(
      std::vector<media::VideoEncodeAccelerator::SupportedProfile>{
          media::VideoEncodeAccelerator::SupportedProfile(
              media::VideoCodecProfile::VP9PROFILE_PROFILE0,
              gfx::Size{1920, 1080})});
  base::RunLoop run_loop;
  set_run_loop_quit_closure(run_loop.QuitClosure());
  NegotiateMirroring();
  run_loop.Run();

  // We should have offered VP9 with hardware ENABLED.
  AssertCodecWasOffered(media::VideoCodec::kVP9, true);

  // GPU context lost occurs.
  FrameSenderConfig config;
  config.use_hardware_encoder = true;
  config.video_codec_params =
      media::cast::VideoCodecParams{media::VideoCodec::kVP9};

  base::RunLoop renegotiate_loop;
  set_run_loop_quit_closure(renegotiate_loop.QuitClosure());
  PushGpuFactoryContextLost(config);
  renegotiate_loop.Run();

  // This should have forced a renegotiation with hardware DISABLED.
  AssertCodecWasOffered(media::VideoCodec::kVP9, false);
}

TEST_F(OpenscreenSessionHostTest, ShouldEnableHardwareH264EncodingIfSupported) {
#if BUILDFLAG(IS_WIN)
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kCastStreamingWinHardwareH264);
#endif

  CreateSession(SessionType::VIDEO_ONLY);

  SetSupportedProfiles(
      std::vector<media::VideoEncodeAccelerator::SupportedProfile>{
          media::VideoEncodeAccelerator::SupportedProfile(
              media::VideoCodecProfile::H264PROFILE_MIN,
              gfx::Size{1920, 1080})});
  base::RunLoop run_loop;
  set_run_loop_quit_closure(run_loop.QuitClosure());
  NegotiateMirroring();
  run_loop.Run();

  AssertCodecWasOffered(media::VideoCodec::kH264, true);
}

TEST_F(OpenscreenSessionHostTest, ShouldEnableHardwareHevcEncodingIfSupported) {
  base::test::ScopedFeatureList feature_list(media::kCastStreamingHardwareHevc);
  CreateSession(SessionType::VIDEO_ONLY);

  SetSupportedProfiles(
      std::vector<media::VideoEncodeAccelerator::SupportedProfile>{
          media::VideoEncodeAccelerator::SupportedProfile(
              media::VideoCodecProfile::HEVCPROFILE_MAIN,
              gfx::Size{1920, 1080})});
  base::RunLoop run_loop;
  set_run_loop_quit_closure(run_loop.QuitClosure());
  NegotiateMirroring();
  run_loop.Run();

  AssertCodecWasOffered(media::VideoCodec::kHEVC, true);
}

TEST_F(OpenscreenSessionHostTest,
       ShouldDisableHardwareHevcEncodingIfSwitchPresent) {
  base::test::ScopedFeatureList feature_list(media::kCastStreamingHardwareHevc);
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      switches::kCastStreamingForceDisableHardwareHevc);
  CreateSession(SessionType::VIDEO_ONLY);

  SetSupportedProfiles(
      std::vector<media::VideoEncodeAccelerator::SupportedProfile>{
          media::VideoEncodeAccelerator::SupportedProfile(
              media::VideoCodecProfile::HEVCPROFILE_MAIN,
              gfx::Size{1920, 1080})});
  base::RunLoop run_loop;
  set_run_loop_quit_closure(run_loop.QuitClosure());
  NegotiateMirroring();
  run_loop.Run();

  AssertCodecWasNotOffered(media::VideoCodec::kHEVC);
}

TEST_F(OpenscreenSessionHostTest, GetStatsDefault) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  EXPECT_TRUE(session_host().GetMirroringStats().empty());
}

TEST_F(OpenscreenSessionHostTest, GetStatsEnabled) {
  CreateSession(SessionType::AUDIO_AND_VIDEO, /* remote_playback */ false,
                /* rtcp_reporting */ true);
  session_host().SetSenderStatsForTest(ConstructDefaultSenderStats());
  EXPECT_FALSE(session_host().GetMirroringStats().empty());
}

TEST_F(OpenscreenSessionHostTest, TwoStageNegotiationFallback) {
  // 1. Force enable H264 for this test.
  std::vector<base::test::FeatureRef> features = {
      mirroring::features::kCastStreamingOfferHardwareFirst};
#if BUILDFLAG(IS_WIN)
  features.push_back(media::kCastStreamingWinHardwareH264);
#endif
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(features, {});

  // 2. Create the session. (Triggers initial asynchronous offer with no HW
  // profiles).
  CreateSession(SessionType::VIDEO_ONLY);

  // 3. Now set HW profiles to enable HW H264.
  SetSupportedProfiles(
      std::vector<media::VideoEncodeAccelerator::SupportedProfile>{
          media::VideoEncodeAccelerator::SupportedProfile(
              media::VideoCodecProfile::H264PROFILE_MIN,
              gfx::Size{1920, 1080})});

  // 4. Manually trigger "Stage 1" negotiation with HW H264 active.
  EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer));
  NegotiateMirroring();
  task_environment().RunUntilIdle();

  // Verify Stage 1 only offered HW H264 (no SW VP9).
  AssertCodecWasOffered(media::VideoCodec::kH264, true);
  const auto& offer1 = std::get<Offer>(last_sent_offer().body);
  ASSERT_FALSE(std::any_of(
      offer1.video_streams.begin(), offer1.video_streams.end(),
      [](const VideoStream& stream) {
        return stream.codec ==
               media::cast::ToOpenscreenVideoCodec(media::VideoCodec::kVP9);
      }));

  // 5. Expect a second OFFER when we trigger the fallback (Stage 2).
  EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer));

  // 6. Trigger the kNoStreamSelected error (receiver rejected H264).
  SignalNoStreamSelected();
  task_environment().RunUntilIdle();

  // 7. Verify that Stage 2 OFFER now contains VP9 SW.
  AssertCodecWasOffered(media::VideoCodec::kVP9, false);
}

TEST_F(OpenscreenSessionHostTest, SingleStageOfferOffersAllSupportedCodecs) {
  // 1. Force enable H264 for this test.
  std::vector<base::test::FeatureRef> features;
#if BUILDFLAG(IS_WIN)
  features.push_back(media::kCastStreamingWinHardwareH264);
#endif
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      features, {mirroring::features::kCastStreamingOfferHardwareFirst});

  // 2. Create the session. (Triggers initial asynchronous offer with no HW
  // profiles).
  CreateSession(SessionType::VIDEO_ONLY);

  // 3. Now set HW profiles to enable HW H264.
  SetSupportedProfiles(
      std::vector<media::VideoEncodeAccelerator::SupportedProfile>{
          media::VideoEncodeAccelerator::SupportedProfile(
              media::VideoCodecProfile::H264PROFILE_MIN,
              gfx::Size{1920, 1080})});

  // 4. Manually trigger "Stage 1" negotiation with HW H264 active.
  EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer));
  NegotiateMirroring();
  task_environment().RunUntilIdle();

  // Verify Stage 1 only offered HW H264 and software VP9;
  AssertCodecWasOffered(media::VideoCodec::kH264, true);
  AssertCodecWasOffered(media::VideoCodec::kVP9, false);
}

TEST_F(OpenscreenSessionHostTest,
       CreateRemotingDataStreamSenderReturnsNullBeforeRemoting) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();

  // Before remoting starts, remoting_stream_data_ is null so
  // CreateRemotingDataStreamSender should return nullptr.
  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  ASSERT_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(1000, producer, consumer));
  mojo::PendingRemote<media::mojom::RemotingDataStreamSender> pending_sender;
  auto result = session_host().CreateRemotingDataStreamSender(
      /*is_audio=*/true, std::move(consumer),
      pending_sender.InitWithNewPipeAndPassReceiver(), base::DoNothing());
  EXPECT_FALSE(result);

  StopSession();
}

TEST_F(OpenscreenSessionHostTest,
       CreateRemotingDataStreamSenderSucceedsDuringRemoting) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  SendRemotingCapabilities();
  StartRemoting();
  RemotingStarted();

  // After remoting has started and negotiation completed,
  // CreateRemotingDataStreamSender should return a valid sender.
  mojo::ScopedDataPipeProducerHandle audio_producer;
  mojo::ScopedDataPipeConsumerHandle audio_consumer;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(1000, audio_producer, audio_consumer));
  mojo::PendingRemote<media::mojom::RemotingDataStreamSender>
      audio_pending_sender;
  auto audio_result = session_host().CreateRemotingDataStreamSender(
      /*is_audio=*/true, std::move(audio_consumer),
      audio_pending_sender.InitWithNewPipeAndPassReceiver(), base::DoNothing());
  EXPECT_TRUE(audio_result);

  mojo::ScopedDataPipeProducerHandle video_producer;
  mojo::ScopedDataPipeConsumerHandle video_consumer;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(1000, video_producer, video_consumer));
  mojo::PendingRemote<media::mojom::RemotingDataStreamSender>
      video_pending_sender;
  auto video_result = session_host().CreateRemotingDataStreamSender(
      /*is_audio=*/false, std::move(video_consumer),
      video_pending_sender.InitWithNewPipeAndPassReceiver(), base::DoNothing());
  EXPECT_TRUE(video_result);

  // RemotingSender objects must be destroyed before StopSession(), since Open
  // Screen requires all Senders to be destroyed before the SenderSession.
  audio_result.reset();
  video_result.reset();

  StopSession();
}

TEST_F(OpenscreenSessionHostTest,
       CreateRemotingDataStreamSenderReturnsNullAfterSenderConsumed) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  SendRemotingCapabilities();
  StartRemoting();
  RemotingStarted();

  // First call should succeed and move the sender out.
  mojo::ScopedDataPipeProducerHandle producer1;
  mojo::ScopedDataPipeConsumerHandle consumer1;
  ASSERT_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(1000, producer1, consumer1));
  mojo::PendingRemote<media::mojom::RemotingDataStreamSender> pending1;
  auto result1 = session_host().CreateRemotingDataStreamSender(
      /*is_audio=*/true, std::move(consumer1),
      pending1.InitWithNewPipeAndPassReceiver(), base::DoNothing());
  EXPECT_TRUE(result1);

  // Second call for the same stream should return nullptr since the sender
  // was already moved.
  mojo::ScopedDataPipeProducerHandle producer2;
  mojo::ScopedDataPipeConsumerHandle consumer2;
  ASSERT_EQ(MOJO_RESULT_OK, mojo::CreateDataPipe(1000, producer2, consumer2));
  mojo::PendingRemote<media::mojom::RemotingDataStreamSender> pending2;
  auto result2 = session_host().CreateRemotingDataStreamSender(
      /*is_audio=*/true, std::move(consumer2),
      pending2.InitWithNewPipeAndPassReceiver(), base::DoNothing());
  EXPECT_FALSE(result2);

  // RemotingSender must be destroyed before StopSession().
  result1.reset();

  StopSession();
}

TEST_F(OpenscreenSessionHostTest, CodecParameterInOffer) {
  CreateSession(SessionType::VIDEO_ONLY);

#if BUILDFLAG(IS_WIN)
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(media::kCastStreamingWinHardwareH264);
#endif

  SetSupportedProfiles(
      std::vector<media::VideoEncodeAccelerator::SupportedProfile>{
          media::VideoEncodeAccelerator::SupportedProfile(
              media::VideoCodecProfile::H264PROFILE_HIGH,
              gfx::Size{1920, 1080})});

  base::RunLoop run_loop;
  EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer))
      .WillOnce(InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));

  NegotiateMirroring();
  run_loop.Run();

  const auto& offer = std::get<Offer>(last_sent_offer().body);
  ASSERT_FALSE(offer.video_streams.empty());

  bool found_h264 = false;
  for (const auto& stream : offer.video_streams) {
    if (stream.codec == openscreen::cast::VideoCodec::kH264) {
#if BUILDFLAG(IS_MAC)
      if (base::FeatureList::IsEnabled(media::kCastMacForceBaselineProfile)) {
        EXPECT_EQ(stream.stream.codec_parameter, "avc1.420028");
      } else {
        EXPECT_EQ(stream.stream.codec_parameter, "avc1.4d0028");
      }
#else
      EXPECT_EQ(stream.stream.codec_parameter, "avc1.4d0028");
#endif
      found_h264 = true;
    } else if (stream.codec == openscreen::cast::VideoCodec::kVp9) {
      EXPECT_EQ(stream.stream.codec_parameter, "vp09.00.40.08");
    }
  }
  EXPECT_TRUE(found_h264);
  StopSession();
}

TEST_F(OpenscreenSessionHostTest, RemotingNegotiationMismatchedCodec) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  SendRemotingCapabilities();
  StartRemoting();

  // At this point, last_offered_audio_config_ and last_offered_video_configs_
  // contain configs with kUnknown codecs.

  // Simulate negotiation completion with specific codecs (e.g., Opus and VP8).
  openscreen::cast::SessionConfig config(
      1, 2, 48000, 2, std::chrono::milliseconds(400), {}, {});

  openscreen::cast::SenderSession::ConfiguredSenders senders;
  senders.audio_sender = std::make_unique<MockSender>(config);
  senders.audio_config.codec = openscreen::cast::AudioCodec::kOpus;
  senders.video_sender = std::make_unique<MockSender>(config);
  senders.video_config.codec = openscreen::cast::VideoCodec::kVp8;

  // During Media Remoting, it is expected and normal for the negotiated codec
  // to differ from the offered `kUnknown` codec. This should not crash!
  EXPECT_CALL(remoting_source_, OnStarted());
  session_host_->OnNegotiated(
      nullptr, std::move(senders),
      openscreen::cast::capture_recommendations::Recommendations{});
  task_environment_.RunUntilIdle();

  StopSession();
}

class OpenscreenSessionHostHardwareH26460FpsTest
    : public OpenscreenSessionHostTest {
 public:
  OpenscreenSessionHostHardwareH26460FpsTest()
      : OpenscreenSessionHostTest(
            {
                features::kCastStreaming60fps,
#if BUILDFLAG(IS_MAC)
                media::kCastStreamingMacHardwareH264,
#elif BUILDFLAG(IS_WIN)
                media::kCastStreamingWinHardwareH264,
#endif
            },
            {media::kCastStreamingAv1}) {
  }
};

TEST_F(OpenscreenSessionHostHardwareH26460FpsTest,
       OffersHardwareH264At60FpsWhenProfileReports30Fps) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);

  // VA-API, V4L2, and D3D12 report 30 FPS as a placeholder. Hardware H.264
  // must still be offered at 60 FPS rather than producing an audio-only offer.
  SetSupportedProfiles({media::VideoEncodeAccelerator::SupportedProfile(
      media::VideoCodecProfile::H264PROFILE_MAIN, gfx::Size{1920, 1080},
      /*max_framerate_numerator=*/30, /*max_framerate_denominator=*/1)});

  base::RunLoop run_loop;
  EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer))
      .WillOnce(InvokeWithoutArgs(&run_loop, &base::RunLoop::Quit));
  NegotiateMirroring();
  run_loop.Run();

  AssertCodecWasOffered(media::VideoCodec::kH264,
                        /*use_hardware_encoder=*/true);

  const auto& offer = std::get<Offer>(last_sent_offer().body);
  // Software VP8 and VP9 are always offered alongside hardware H.264.
  const auto h264_stream = std::ranges::find_if(
      offer.video_streams, [](const VideoStream& video_stream) {
        return video_stream.codec ==
               media::cast::ToOpenscreenVideoCodec(media::VideoCodec::kH264);
      });
  ASSERT_NE(h264_stream, offer.video_streams.end());
  const auto& stream = *h264_stream;
  EXPECT_EQ(stream.max_frame_rate, (openscreen::SimpleFraction{60, 1}));
#if BUILDFLAG(IS_MAC)
  EXPECT_EQ(stream.stream.codec_parameter,
            base::FeatureList::IsEnabled(media::kCastMacForceBaselineProfile)
                ? "avc1.42002a"
                : "avc1.4d002a");
#else
  EXPECT_EQ(stream.stream.codec_parameter, "avc1.4d002a");
#endif
  StopSession();
}

class OpenscreenSessionHostHardwareH264AndVp860FpsTest
    : public OpenscreenSessionHostTest {
 public:
  OpenscreenSessionHostHardwareH264AndVp860FpsTest()
      : OpenscreenSessionHostTest(
            {
                features::kCastStreaming60fps,
#if BUILDFLAG(IS_MAC)
                media::kCastStreamingMacHardwareH264,
#elif BUILDFLAG(IS_WIN)
                media::kCastStreamingWinHardwareH264,
#endif
            },
            {}) {
  }
};

TEST_F(OpenscreenSessionHostHardwareH264AndVp860FpsTest,
       FallsBackTo30FpsHardwareBeforeDenylistingCodec) {
  base::HistogramTester histogram_tester;

  openscreen::cast::Answer answer_1080p60 = kAnswerWithConstraints;
  answer_1080p60.display = openscreen::cast::DisplayDescription{
      openscreen::cast::Dimensions{1920, 1080, {60, 1}},
      openscreen::cast::AspectRatio{16, 9},
      openscreen::cast::AspectRatioConstraint::kFixed,
  };
  SetAnswer(std::make_unique<openscreen::cast::Answer>(answer_1080p60));
  CreateSession(SessionType::AUDIO_AND_VIDEO);

  SetSupportedProfiles({media::VideoEncodeAccelerator::SupportedProfile(
      media::VideoCodecProfile::H264PROFILE_MAIN, gfx::Size{1920, 1080},
      /*max_framerate_numerator=*/30, /*max_framerate_denominator=*/1)});

  base::RunLoop initial_offer_loop;
  EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer))
      .WillOnce(InvokeWithoutArgs(&initial_offer_loop, &base::RunLoop::Quit));
  NegotiateMirroring();
  initial_offer_loop.Run();
  AssertCodecWasOffered(media::VideoCodec::kH264,
                        /*use_hardware_encoder=*/true);
  StartSession();

  EXPECT_EQ(mirror_settings()->max_frame_rate(), 60.0);
  ASSERT_TRUE(video_host_);
  EXPECT_EQ(video_host_->GetVideoCaptureParams().requested_format.frame_rate,
            60.0f);

  // First hardware failure at 60 FPS must lower to 30 FPS hardware in-place
  // without sending a new OFFER or restarting audio capture.
  FrameSenderConfig hw_60fps_config;
  hw_60fps_config.use_hardware_encoder = true;
  hw_60fps_config.max_frame_rate = 60.0;
  hw_60fps_config.video_codec_params =
      media::cast::VideoCodecParams{media::VideoCodec::kH264};

  base::RunLoop capture_restart_loop;
  EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer)).Times(0);
  EXPECT_CALL(*this, OnGetVideoCaptureHost()).Times(0);
  EXPECT_CALL(*this, OnCreateAudioStream()).Times(0);
  EXPECT_CALL(*video_host_, OnStopped());
  video_host_->set_on_started_callback(capture_restart_loop.QuitClosure());
  PushVideoEncoderStatus(
      hw_60fps_config,
      media::cast::OperationalStatus::STATUS_CODEC_INIT_FAILED);
  capture_restart_loop.Run();
  Mock::VerifyAndClearExpectations(this);
  Mock::VerifyAndClearExpectations(video_host_.get());

  EXPECT_FALSE(media::cast::encoding_support::IsHardwareDenyListed(
      media::VideoCodec::kH264));
  EXPECT_EQ(mirror_settings()->max_frame_rate(), 60.0);
  EXPECT_EQ(video_host_->GetVideoCaptureParams().requested_format.frame_rate,
            30.0f);
  EXPECT_CALL(*video_host_, OnPaused());
  EXPECT_CALL(*video_host_, OnResumed());
  PauseCapturingVideo();
  EXPECT_TRUE(TryResumeCapturingVideo());
  video_host_->FlushForTesting();
  Mock::VerifyAndClearExpectations(video_host_.get());
  histogram_tester.ExpectUniqueSample(
      "MediaRouter.MirroringService.LoweredHardwareFrameRate",
      media::VideoCodec::kH264, 1);
  histogram_tester.ExpectTotalCount(
      "MediaRouter.MirroringService.DisabledHardwareCodecAndRenegotiated", 0);

  // A subsequent hardware failure (still carrying the original bound 60 FPS
  // config from OnNegotiated) must see the video sender is already at 30 FPS,
  // denylist H.264, and renegotiate software codecs at 60 FPS.
  base::RunLoop denylist_loop;
  EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer))
      .WillOnce(InvokeWithoutArgs(&denylist_loop, &base::RunLoop::Quit));
  PushVideoEncoderStatus(
      hw_60fps_config,
      media::cast::OperationalStatus::STATUS_CODEC_INIT_FAILED);
  denylist_loop.Run();

  EXPECT_TRUE(media::cast::encoding_support::IsHardwareDenyListed(
      media::VideoCodec::kH264));
  histogram_tester.ExpectUniqueSample(
      "MediaRouter.MirroringService.LoweredHardwareFrameRate",
      media::VideoCodec::kH264, 1);
  histogram_tester.ExpectUniqueSample(
      "MediaRouter.MirroringService.DisabledHardwareCodecAndRenegotiated",
      media::VideoCodec::kH264, 1);
  AssertCodecWasNotOffered(media::VideoCodec::kH264);
  AssertCodecWasOffered(media::VideoCodec::kVP8,
                        /*use_hardware_encoder=*/false);
  const auto& fallback_offer = std::get<Offer>(last_sent_offer().body);
  ASSERT_FALSE(fallback_offer.video_streams.empty());
  for (const auto& stream : fallback_offer.video_streams) {
    EXPECT_EQ(stream.max_frame_rate, (openscreen::SimpleFraction{60, 1}));
  }

  base::RunLoop fallback_capture_loop;
  EXPECT_CALL(*this, OnGetVideoCaptureHost())
      .WillOnce([this, &fallback_capture_loop]() {
        video_host_->set_on_started_callback(
            fallback_capture_loop.QuitClosure());
      });
  GenerateAndReplyWithAnswer();
  fallback_capture_loop.Run();
  EXPECT_EQ(video_host_->GetVideoCaptureParams().requested_format.frame_rate,
            60.0f);
  StopSession();
}

TEST_F(OpenscreenSessionHostTest, FallsBackToVideoOnlyOnAudioPermissionsError) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();

  base::RunLoop offer_loop;
  EXPECT_CALL(*this, OnError(_)).Times(0);
  EXPECT_CALL(*this, DidStop()).Times(0);
  // Both CapturedAudioInput and OpenscreenSessionHost log error messages.
  EXPECT_CALL(*this, LogErrorMessage(_)).Times(2);
  EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer))
      .WillOnce(InvokeWithoutArgs(&offer_loop, &base::RunLoop::Quit));
  EXPECT_CALL(*this, OnRemotingStateChanged(false));
  EXPECT_CALL(*video_host_, OnPaused());
  FailAudioStreamCreation(
      media::mojom::InputStreamErrorCode::kSystemPermissions);
  offer_loop.Run();
  video_host_->FlushForTesting();
  FlushSessionObserverForTesting();
  Mock::VerifyAndClearExpectations(this);
  Mock::VerifyAndClearExpectations(video_host_.get());

  ASSERT_EQ(last_sent_offer().type, SenderMessage::Type::kOffer);
  const auto& fallback_offer = std::get<Offer>(last_sent_offer().body);
  EXPECT_TRUE(fallback_offer.audio_streams.empty());
  EXPECT_FALSE(fallback_offer.video_streams.empty());

  base::RunLoop resume_loop;
  EXPECT_CALL(*this, OnCreateAudioStream()).Times(0);
  EXPECT_CALL(*video_host_, OnResumed())
      .WillOnce(InvokeWithoutArgs(&resume_loop, &base::RunLoop::Quit));
  GenerateAndReplyWithAnswer();
  resume_loop.Run();
  FlushSessionObserverForTesting();
  Mock::VerifyAndClearExpectations(this);
  Mock::VerifyAndClearExpectations(video_host_.get());

  StopSession();
}

TEST_F(OpenscreenSessionHostTest,
       StopsAudioOnlySessionOnAudioPermissionsError) {
  CreateSession(SessionType::AUDIO_ONLY);
  StartSession();

  base::RunLoop stop_loop;
  EXPECT_CALL(*this, OnError(SessionError::AUDIO_CAPTURE_ERROR));
  EXPECT_CALL(*this, DidStop())
      .WillOnce(InvokeWithoutArgs(&stop_loop, &base::RunLoop::Quit));
  // Both CapturedAudioInput and OpenscreenSessionHost log error messages.
  EXPECT_CALL(*this, LogErrorMessage(_)).Times(2);
  EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer)).Times(0);
  FailAudioStreamCreation(
      media::mojom::InputStreamErrorCode::kSystemPermissions);
  stop_loop.Run();
  Mock::VerifyAndClearExpectations(this);
}

TEST_F(OpenscreenSessionHostTest,
       StopsSessionOnNonPermissionAudioCaptureError) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();

  base::RunLoop stop_loop;
  EXPECT_CALL(*this, OnError(SessionError::AUDIO_CAPTURE_ERROR));
  EXPECT_CALL(*this, DidStop())
      .WillOnce(InvokeWithoutArgs(&stop_loop, &base::RunLoop::Quit));
  // Both CapturedAudioInput and OpenscreenSessionHost log error messages.
  EXPECT_CALL(*this, LogErrorMessage(_)).Times(2);
  EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer)).Times(0);
  FailAudioStreamCreation(media::mojom::InputStreamErrorCode::kUnknown);
  stop_loop.Run();
  Mock::VerifyAndClearExpectations(this);
}

TEST_F(OpenscreenSessionHostTest,
       IgnoresQueuedAudioCaptureErrorAfterSwitchingToRemoting) {
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();
  SendRemotingCapabilities();
  StartRemoting();

  openscreen::cast::SessionConfig config(
      1, 2, 48000, 2, std::chrono::milliseconds(400), {}, {});
  openscreen::cast::SenderSession::ConfiguredSenders senders;
  senders.audio_sender = std::make_unique<MockSender>(config);
  senders.audio_config.codec = openscreen::cast::AudioCodec::kOpus;
  senders.video_sender = std::make_unique<MockSender>(config);
  senders.video_config.codec = openscreen::cast::VideoCodec::kVp8;

  base::RunLoop started_loop;
  EXPECT_CALL(*this, OnError(_)).Times(0);
  EXPECT_CALL(*this, DidStop()).Times(0);
  EXPECT_CALL(*this, OnOutboundMessage(_)).Times(0);
  EXPECT_CALL(*this, LogErrorMessage(_)).Times(0);
  EXPECT_CALL(remoting_source_, OnStarted())
      .WillOnce(InvokeWithoutArgs(&started_loop, &base::RunLoop::Quit));

  // Queue an async audio capture error before transitioning to remoting stops
  // audio capture and invalidates the audio capture weak pointer factory.
  PostAudioCaptureErrorForTesting(
      media::AudioCapturerSource::ErrorCode::kSystemPermissions,
      "permission denied");
  session_host_->OnNegotiated(
      nullptr, std::move(senders),
      openscreen::cast::capture_recommendations::Recommendations{});
  started_loop.Run();

  // Flush the sequence and observer pipe to verify the queued task was dropped.
  base::RunLoop flush_loop;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_loop.QuitClosure());
  flush_loop.Run();
  FlushSessionObserverForTesting();
  Mock::VerifyAndClearExpectations(this);
  Mock::VerifyAndClearExpectations(&remoting_source_);

  StopSession();
}

TEST_F(OpenscreenSessionHostTest, HevcEligibilitySkippedForAudioOnly) {
  base::HistogramTester histogram_tester;
  CreateSession(SessionType::AUDIO_ONLY);
  StartSession();
  SendRemotingCapabilities(/*supports_hevc=*/true);
  EXPECT_FALSE(session_host().GetMirroringStats().contains("HEVC_ELIGIBLE"));
  StopSession();

  histogram_tester.ExpectTotalCount(
      "CastStreaming.Sender.Video.HevcEligibility", 0);
}

TEST_F(OpenscreenSessionHostTest, HevcEligibilityNoHwEncoder) {
  base::HistogramTester histogram_tester;
  CreateSession(SessionType::VIDEO_ONLY);
  StartSession();
  SendRemotingCapabilities(/*supports_hevc=*/true);
  EXPECT_FALSE(session_host().GetMirroringStats().contains("HEVC_ELIGIBLE"));
  StopSession();

  histogram_tester.ExpectUniqueSample(
      "CastStreaming.Sender.Video.HevcEligibility",
      OpenscreenSessionHost::HevcEligibility::kNoHwEncoder, 1);
  histogram_tester.ExpectTotalCount(
      "CastStreaming.Sender.Video.NegotiatedCodec.HevcEligible", 0);
  histogram_tester.ExpectTotalCount(
      "CastStreaming.Sender.Video.PercentDroppedFrames.HevcEligible", 0);
}

TEST_F(OpenscreenSessionHostTest, HevcEligibilityReceiverUnknown) {
  base::HistogramTester histogram_tester;
  CreateSession(SessionType::VIDEO_ONLY);
  SetSupportedProfiles({media::VideoEncodeAccelerator::SupportedProfile(
      media::VideoCodecProfile::HEVCPROFILE_MAIN, gfx::Size{1920, 1080})});
  StartSession();
  EXPECT_FALSE(session_host().GetMirroringStats().contains("HEVC_ELIGIBLE"));
  StopSession();

  histogram_tester.ExpectUniqueSample(
      "CastStreaming.Sender.Video.HevcEligibility",
      OpenscreenSessionHost::HevcEligibility::kReceiverUnknown, 1);
  histogram_tester.ExpectTotalCount(
      "CastStreaming.Sender.Video.NegotiatedCodec.HevcEligible", 0);
}

TEST_F(OpenscreenSessionHostTest, HevcEligibilityReceiverNoHevc) {
  base::HistogramTester histogram_tester;
  CreateSession(SessionType::VIDEO_ONLY);
  SetSupportedProfiles({media::VideoEncodeAccelerator::SupportedProfile(
      media::VideoCodecProfile::HEVCPROFILE_MAIN, gfx::Size{1920, 1080})});
  StartSession();
  SendRemotingCapabilities(/*supports_hevc=*/false);
  EXPECT_FALSE(session_host().GetMirroringStats().contains("HEVC_ELIGIBLE"));
  StopSession();

  histogram_tester.ExpectUniqueSample(
      "CastStreaming.Sender.Video.HevcEligibility",
      OpenscreenSessionHost::HevcEligibility::kReceiverNoHevc, 1);
  histogram_tester.ExpectTotalCount(
      "CastStreaming.Sender.Video.NegotiatedCodec.HevcEligible", 0);
}

TEST_F(OpenscreenSessionHostTest, HevcEligibleMetricsRecordedInControlArm) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {}, {media::kCastStreamingHardwareHevc, media::kCastStreamingAv1});
  base::HistogramTester histogram_tester;

  CreateSession(SessionType::VIDEO_ONLY);
  SetSupportedProfiles({media::VideoEncodeAccelerator::SupportedProfile(
      media::VideoCodecProfile::HEVCPROFILE_MAIN, gfx::Size{1920, 1080})});
  StartSession();
  SendRemotingCapabilities(/*supports_hevc=*/true);

  EXPECT_EQ(session_host().GetMirroringStats().FindBool("HEVC_ELIGIBLE"), true);

  auto fake_sender = std::make_unique<FakeVideoSender>();
  fake_sender->set_session_metrics({
      .percent_dropped_frames = 12,
      .is_hardware_encoder = true,
      .average_encoder_utilization_percent = 65,
      .average_target_bitrate_kbps = 4200,
  });
  SetVideoSender(std::move(fake_sender));

  StopSession();

  histogram_tester.ExpectUniqueSample(
      "CastStreaming.Sender.Video.HevcEligibility",
      OpenscreenSessionHost::HevcEligibility::kEligible, 1);
  histogram_tester.ExpectUniqueSample(
      "CastStreaming.Sender.Video.NegotiatedCodec.HevcEligible",
      media::VideoCodec::kVP9, 1);
  histogram_tester.ExpectUniqueSample(
      "CastStreaming.Sender.Video.PercentDroppedFrames.HevcEligible", 12, 1);
  histogram_tester.ExpectUniqueSample(
      "CastStreaming.Sender.Video.AverageEncoderUtilization.Hardware."
      "HevcEligible",
      65, 1);
  histogram_tester.ExpectUniqueSample(
      "CastStreaming.Sender.Video.AverageTargetBitrate.HevcEligible", 4200, 1);
  histogram_tester.ExpectTotalCount(
      "MediaRouter.MirroringService.SessionError.HevcEligible", 0);
  histogram_tester.ExpectTotalCount(
      "MediaRouter.MirroringService.DisabledHardwareCodecAndRenegotiated."
      "HevcEligible",
      0);
}

TEST_F(OpenscreenSessionHostTest,
       HevcEligibleMetricsIntentToTreatAfterDenylistAndError) {
  base::test::ScopedFeatureList feature_list(media::kCastStreamingHardwareHevc);
  base::HistogramTester histogram_tester;

  CreateSession(SessionType::VIDEO_ONLY);
  SetSupportedProfiles({media::VideoEncodeAccelerator::SupportedProfile(
      media::VideoCodecProfile::HEVCPROFILE_MAIN, gfx::Size{1920, 1080})});

  base::RunLoop offer_loop;
  EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer))
      .WillOnce(InvokeWithoutArgs(&offer_loop, &base::RunLoop::Quit));
  NegotiateMirroring();
  offer_loop.Run();
  AssertCodecWasOffered(media::VideoCodec::kHEVC,
                        /*use_hardware_encoder=*/true);

  StartSession();
  SendRemotingCapabilities(/*supports_hevc=*/true);

  // Trigger a hardware HEVC encoder failure, denylisting HEVC and renegotiating
  // to software VP8.
  FrameSenderConfig hevc_config;
  hevc_config.use_hardware_encoder = true;
  hevc_config.video_codec_params =
      media::cast::VideoCodecParams{media::VideoCodec::kHEVC};
  base::RunLoop renegotiate_loop;
  EXPECT_CALL(*this, OnOutboundMessage(SenderMessage::Type::kOffer))
      .WillOnce(InvokeWithoutArgs(&renegotiate_loop, &base::RunLoop::Quit));
  PushVideoEncoderStatus(
      hevc_config, media::cast::OperationalStatus::STATUS_CODEC_INIT_FAILED);
  renegotiate_loop.Run();
  EXPECT_TRUE(media::cast::encoding_support::IsHardwareDenyListed(
      media::VideoCodec::kHEVC));

  // Renegotiation completes with a fallback codec, then a fatal error stops
  // the session.
  base::RunLoop resume_loop;
  EXPECT_CALL(*this, OnGetVideoCaptureHost()).Times(0);
  EXPECT_CALL(*video_host_, OnResumed())
      .WillOnce(InvokeWithoutArgs(&resume_loop, &base::RunLoop::Quit));
  GenerateAndReplyWithAnswer();
  resume_loop.Run();

  // Even after HEVC was denylisted, eligibility stays true (intent-to-treat).
  EXPECT_EQ(session_host().GetMirroringStats().FindBool("HEVC_ELIGIBLE"), true);

  SignalAnswerTimeout();

  histogram_tester.ExpectUniqueSample(
      "CastStreaming.Sender.Video.HevcEligibility",
      OpenscreenSessionHost::HevcEligibility::kEligible, 1);
  // First negotiated mirroring codec remains HEVC even after fallback.
  histogram_tester.ExpectUniqueSample(
      "CastStreaming.Sender.Video.NegotiatedCodec.HevcEligible",
      media::VideoCodec::kHEVC, 1);
  histogram_tester.ExpectUniqueSample(
      "MediaRouter.MirroringService.DisabledHardwareCodecAndRenegotiated."
      "HevcEligible",
      media::VideoCodec::kHEVC, 1);
  histogram_tester.ExpectUniqueSample(
      "MediaRouter.MirroringService.SessionError.HevcEligible",
      SessionError::ANSWER_TIME_OUT, 1);
  // Two video senders ran (initial HEVC + fallback).
  histogram_tester.ExpectTotalCount(
      "CastStreaming.Sender.Video.PercentDroppedFrames.HevcEligible", 2);
}

struct OpenscreenErrorMappingCase {
  openscreen::Error::Code openscreen_code;
  SessionError expected_session_error;
};

class OpenscreenSessionHostErrorMappingTest
    : public OpenscreenSessionHostTest,
      public ::testing::WithParamInterface<OpenscreenErrorMappingCase> {};

TEST_P(OpenscreenSessionHostErrorMappingTest, MapsErrorToSessionErrorBucket) {
  const OpenscreenErrorMappingCase& test_case = GetParam();
  base::HistogramTester histogram_tester;
  CreateSession(SessionType::AUDIO_AND_VIDEO);
  StartSession();

  base::RunLoop stop_loop;
  EXPECT_CALL(*this, LogErrorMessage(_));
  EXPECT_CALL(*this, OnError(test_case.expected_session_error));
  EXPECT_CALL(*this, DidStop())
      .WillOnce(InvokeWithoutArgs(&stop_loop, &base::RunLoop::Quit));
  SignalOpenscreenError(test_case.openscreen_code);
  stop_loop.Run();

  histogram_tester.ExpectUniqueSample(
      "MediaRouter.MirroringService.SessionError",
      test_case.expected_session_error, 1);
  Mock::VerifyAndClear(this);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    OpenscreenSessionHostErrorMappingTest,
    ::testing::Values(
        OpenscreenErrorMappingCase{
            openscreen::Error::Code::kSessionInactivityTimeout,
            SessionError::OPENSCREEN_SESSION_INACTIVITY_TIMEOUT},
        OpenscreenErrorMappingCase{
            openscreen::Error::Code::kJsonParseError,
            SessionError::OPENSCREEN_MESSAGE_PARSE_ERROR},
        OpenscreenErrorMappingCase{
            openscreen::Error::Code::kParseError,
            SessionError::OPENSCREEN_MESSAGE_PARSE_ERROR},
        OpenscreenErrorMappingCase{
            openscreen::Error::Code::kUnknownMessageType,
            SessionError::OPENSCREEN_MESSAGE_PARSE_ERROR},
        OpenscreenErrorMappingCase{
            openscreen::Error::Code::kCastV2InvalidMessage,
            SessionError::OPENSCREEN_MESSAGE_PARSE_ERROR},
        OpenscreenErrorMappingCase{
            openscreen::Error::Code::kParameterInvalid,
            SessionError::OPENSCREEN_MESSAGE_PARSE_ERROR},
        OpenscreenErrorMappingCase{openscreen::Error::Code::kUnknownError,
                                   SessionError::OPENSCREEN_SESSION_ERROR}));

}  // namespace mirroring
