// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <numbers>
#include <utility>
#include <vector>

#include "base/compiler_specific.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/math_constants.h"
#include "base/run_loop.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/threading/thread.h"
#include "base/threading/thread_checker.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "remoting/base/constants.h"
#include "remoting/base/fifo_buffer.h"
#include "remoting/base/ipc_fifo_buffer.h"
#include "remoting/proto/audio.pb.h"
#include "remoting/proto/control.pb.h"
#include "remoting/proto/event.pb.h"
#include "remoting/protocol/audio_source.h"
#include "remoting/protocol/audio_stream.h"
#include "remoting/protocol/audio_stub.h"
#include "remoting/protocol/desktop_capturer.h"
#include "remoting/protocol/desktop_capturer_wrapper.h"
#include "remoting/protocol/fake_session.h"
#include "remoting/protocol/fake_video_renderer.h"
#include "remoting/protocol/fake_webrtc_audio_classes.h"
#include "remoting/protocol/ice_config_fetcher.h"
#include "remoting/protocol/network_settings.h"
#include "remoting/protocol/protocol_mock_objects.h"
#include "remoting/protocol/transport_context.h"
#include "remoting/protocol/video_stream.h"
#include "remoting/protocol/webrtc_connection_to_client.h"
#include "remoting/protocol/webrtc_connection_to_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/api/environment/environment.h"
#include "third_party/webrtc/api/video_codecs/builtin_video_decoder_factory.h"
#include "third_party/webrtc/api/video_codecs/sdp_video_format.h"
#include "third_party/webrtc/api/video_codecs/video_decoder.h"
#include "third_party/webrtc/api/video_codecs/video_decoder_factory.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capture_types.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"

using ::testing::_;
using ::testing::InvokeWithoutArgs;
using ::testing::NotNull;
using ::testing::StrictMock;

namespace remoting::protocol {

namespace {

MATCHER_P(EqualsCapabilitiesMessage, message, "") {
  return arg.capabilities() == message.capabilities();
}

MATCHER_P(EqualsKeyEvent, event, "") {
  return arg.usb_keycode() == event.usb_keycode() &&
         arg.pressed() == event.pressed();
}

ACTION_P(QuitRunLoop, run_loop) {
  run_loop->Quit();
}

class MockConnectionToHostEventCallback
    : public ConnectionToHost::HostEventCallback {
 public:
  MockConnectionToHostEventCallback() = default;
  ~MockConnectionToHostEventCallback() override = default;

  MOCK_METHOD(void,
              OnConnectionState,
              (ConnectionToHost::State state, ErrorCode error),
              (override));
  MOCK_METHOD(void, OnConnectionReady, (bool ready), (override));
  MOCK_METHOD(void,
              OnRouteChanged,
              (const std::string& channel_name, const TransportRoute& route),
              (override));
};

class TestScreenCapturer : public webrtc::DesktopCapturer {
 public:
  TestScreenCapturer() = default;
  ~TestScreenCapturer() override = default;

  // webrtc::DesktopCapturer interface.
  void Start(Callback* callback) override { callback_ = callback; }

  void CaptureFrame() override {
    if (capture_request_index_to_fail_ >= 0) {
      capture_request_index_to_fail_--;
      if (capture_request_index_to_fail_ < 0) {
        callback_->OnCaptureResult(
            webrtc::DesktopCapturer::Result::ERROR_TEMPORARY, nullptr);
        return;
      }
    }

    // Return black 100x100 frame.
    auto frame = std::make_unique<webrtc::BasicDesktopFrame>(
        webrtc::DesktopSize(100, 100), webrtc::FOURCC_ARGB);
    UNSAFE_TODO(memset(frame->data(), frame_index_,
                       frame->stride() * frame->size().height()));
    frame_index_++;
    frame->mutable_updated_region()->SetRect(
        webrtc::DesktopRect::MakeSize(frame->size()));

    callback_->OnCaptureResult(webrtc::DesktopCapturer::Result::SUCCESS,
                               std::move(frame));
  }

  bool GetSourceList(SourceList* sources) override { return true; }

  bool SelectSource(SourceId id) override { return true; }

  void SetMaxFrameRate(uint32_t max_frame_rate) override {
    uint32_t prev_max = max_seen_frame_rate_.load();
    while (
        max_frame_rate > prev_max &&
        !max_seen_frame_rate_.compare_exchange_weak(prev_max, max_frame_rate)) {
    }
    last_max_frame_rate_.store(max_frame_rate);
  }

  uint32_t last_max_frame_rate() const { return last_max_frame_rate_.load(); }
  uint32_t max_seen_frame_rate() const { return max_seen_frame_rate_.load(); }

  void FailNthFrame(int n) { capture_request_index_to_fail_ = n; }

 private:
  raw_ptr<Callback> callback_ = nullptr;
  int frame_index_ = 0;

  int capture_request_index_to_fail_ = -1;
  std::atomic<uint32_t> last_max_frame_rate_{0};
  std::atomic<uint32_t> max_seen_frame_rate_{0};
};

static const int kAudioSampleRate = AudioPacket::SAMPLING_RATE_48000;
static constexpr int kAudioFrameDurationMs = 10;
static constexpr int kSamplesPerAudioFrame = kAudioSampleRate *
                                             kAudioFrameDurationMs /
                                             base::Time::kMillisecondsPerSecond;
static constexpr base::TimeDelta kAudioFrameDuration =
    base::Milliseconds(kAudioFrameDurationMs);
static constexpr base::TimeDelta kAudioPacketDuration = base::Milliseconds(20);

static const int kAudioChannels = 2;

// WebRTC's NetEq computes pitch correlation lags for PLC (Expand) and
// time-stretching (Accelerate / PreemptiveExpand) exclusively from Channel 0
// (left) after downsampling to 4 kHz (2000 Hz Nyquist). Using 1000 Hz on the
// left channel (48-sample period at 48 kHz; 4-sample period at 4 kHz, below
// Nyquist) and its second harmonic 2000 Hz on the right channel (24-sample
// period at 48 kHz) ensures every pitch lag multiple of Channel 0's period is
// also an exact multiple of Channel 1's period, keeping both channels in phase
// (voice_mix_factor = 1.0) rather than classifying Channel 1 as unvoiced noise.
static const int kTestAudioSignalFrequencyLeftHz = 1000;
static const int kTestAudioSignalFrequencyRightHz = 2000;

class TestAudioSource : public AudioSource {
 public:
  TestAudioSource() = default;
  ~TestAudioSource() override = default;

  // AudioSource interface.
  bool Start(const PacketCapturedCallback& callback) override {
    callback_ = callback;
    // Start two packet intervals (40 ms) in the past and cap each 20 ms timer
    // tick to 4 frames (40 ms). Even if the first tick fires before
    // asynchronous SDP audio negotiation finishes attaching the sender sink, at
    // least one packet interval of prefill remains for the next tick so NetEq
    // maintains a steady-state buffer cushion against 30 ms WebrtcAudioModule
    // polls.
    last_send_time_ = base::TimeTicks::Now() - 2 * kAudioPacketDuration;
    timer_.Start(FROM_HERE, kAudioPacketDuration,
                 base::BindRepeating(&TestAudioSource::GenerateAudioSamples,
                                     base::Unretained(this)));
    return true;
  }

 private:
  static int16_t GetSampleValue(double pos, int frequency) {
    const int kMaxSampleValue = 32767;
    return static_cast<int>(
        sin(pos * 2 * std::numbers::pi * frequency / kAudioSampleRate) *
            kMaxSampleValue +
        0.5);
  }

  void GenerateAudioSamples() {
    base::TimeTicks now = base::TimeTicks::Now();
    base::TimeDelta elapsed = now - last_send_time_;
    int frames_to_generate =
        static_cast<int>(elapsed.IntDiv(kAudioFrameDuration));
    if (frames_to_generate <= 0) {
      return;
    }
    // Cap each tick to 4 frames (40 ms / two 20 ms Opus packets) so timer
    // wake-up delays catch up smoothly across ticks instead of injecting a
    // large multi-packet burst at a single NetEq tick_timer value (which skews
    // PacketArrivalHistory and triggers NetEq kAccelerate).
    frames_to_generate = std::min(frames_to_generate, 4);
    last_send_time_ += frames_to_generate * kAudioFrameDuration;
    int samples_to_generate = frames_to_generate * kSamplesPerAudioFrame;

    std::vector<int16_t> data(samples_to_generate * kAudioChannels);
    for (int i = 0; i < samples_to_generate; ++i) {
      data[i * kAudioChannels] = GetSampleValue(
          position_samples_ + i, kTestAudioSignalFrequencyLeftHz);
      data[i * kAudioChannels + 1] = GetSampleValue(
          position_samples_ + i, kTestAudioSignalFrequencyRightHz);
    }
    position_samples_ += samples_to_generate;

    std::unique_ptr<AudioPacket> packet(new AudioPacket());
    packet->add_data(reinterpret_cast<char*>(&(data[0])),
                     samples_to_generate * kAudioChannels * sizeof(int16_t));
    packet->set_encoding(AudioPacket::ENCODING_RAW);
    packet->set_sampling_rate(AudioPacket::SAMPLING_RATE_48000);
    packet->set_bytes_per_sample(AudioPacket::BYTES_PER_SAMPLE_2);
    packet->set_channels(AudioPacket::CHANNELS_STEREO);
    callback_.Run(std::move(packet));
  }

  PacketCapturedCallback callback_;
  base::RepeatingTimer timer_;
  base::TimeTicks last_send_time_;
  int position_samples_ = 0;
};

class FakeAudioPlayer : public AudioStub {
 public:
  FakeAudioPlayer() {}
  ~FakeAudioPlayer() override = default;

  // AudioStub interface.
  void ProcessAudioPacket(std::unique_ptr<AudioPacket> packet,
                          base::OnceClosure done) override {
    EXPECT_TRUE(thread_checker_.CalledOnValidThread());
    EXPECT_EQ(packet->encoding(), AudioPacket::ENCODING_RAW);
    EXPECT_EQ(packet->sampling_rate(), AudioPacket::SAMPLING_RATE_48000);
    EXPECT_EQ(packet->bytes_per_sample(), AudioPacket::BYTES_PER_SAMPLE_2);

    // WebRTC's NetEq defaults to 1 channel (mono) and generates 1-channel
    // silence frames when polled before the first stereo Opus RTP packet is
    // received and decoded. Ignore these pre-stream mono silence packets.
    if (data_.empty() && packet->channels() == AudioPacket::CHANNELS_MONO) {
      if (done) {
        std::move(done).Run();
      }
      return;
    }

    EXPECT_EQ(packet->channels(), AudioPacket::CHANNELS_STEREO);

    data_.insert(data_.end(), packet->data(0).begin(), packet->data(0).end());

    if (run_loop_ && data_.size() >= samples_expected_ * 4) {
      run_loop_->Quit();
    }

    if (done) {
      std::move(done).Run();
    }
  }

  void WaitForSamples(size_t samples_expected) {
    samples_expected_ = samples_expected;
    base::RunLoop run_loop;
    run_loop_ = &run_loop;
    run_loop.Run();
    run_loop_ = nullptr;
  }

  void Verify() {
    const int16_t* data =
        UNSAFE_TODO(reinterpret_cast<const int16_t*>(data_.data()));
    int num_samples = data_.size() / kAudioChannels / sizeof(int16_t);

    // Skip the first 300 ms as these samples are more likely to be affected by
    // initial NetEq jitter-buffer adaptation and concealment, which can extend
    // slightly past 200 ms on heavily loaded bots (such as ASan and debug
    // builds) and skew zero-crossing frequency estimation.
    constexpr int kSkippedSamples =
        300 * kAudioSampleRate / base::Time::kMillisecondsPerSecond;
    ASSERT_GT(num_samples, kSkippedSamples);

    // Estimate signal frequency by counting how often it crosses 0.
    int left = 0;
    int right = 0;
    for (int i = kSkippedSamples; i < num_samples; ++i) {
      if (UNSAFE_TODO(data[(i - 1) * kAudioChannels]) < 0 &&
          UNSAFE_TODO(data[i * kAudioChannels]) >= 0) {
        ++left;
      }
      if (UNSAFE_TODO(data[(i - 1) * kAudioChannels + 1]) < 0 &&
          UNSAFE_TODO(data[i * kAudioChannels + 1]) >= 0) {
        ++right;
      }
    }

    const int kMaxErrorHz = 50;
    int left_hz = (left * kAudioSampleRate / (num_samples - kSkippedSamples));
    EXPECT_LE(kTestAudioSignalFrequencyLeftHz - kMaxErrorHz, left_hz);
    EXPECT_GE(kTestAudioSignalFrequencyLeftHz + kMaxErrorHz, left_hz);
    int right_hz = (right * kAudioSampleRate / (num_samples - kSkippedSamples));
    EXPECT_LE(kTestAudioSignalFrequencyRightHz - kMaxErrorHz, right_hz);
    EXPECT_GE(kTestAudioSignalFrequencyRightHz + kMaxErrorHz, right_hz);
  }

  base::WeakPtr<AudioStub> GetWeakPtr() { return weak_factory_.GetWeakPtr(); }

 private:
  base::ThreadChecker thread_checker_;
  std::vector<char> data_;
  raw_ptr<base::RunLoop> run_loop_ = nullptr;
  size_t samples_expected_ = 0;

  base::WeakPtrFactory<FakeAudioPlayer> weak_factory_{this};
};

class CountingVideoDecoderFactory : public webrtc::VideoDecoderFactory {
 public:
  struct SharedCount : public base::RefCountedThreadSafe<SharedCount> {
    std::atomic<int> count{0};

   private:
    friend class base::RefCountedThreadSafe<SharedCount>;
    ~SharedCount() = default;
  };

  explicit CountingVideoDecoderFactory(scoped_refptr<SharedCount> create_count)
      : create_count_(std::move(create_count)),
        inner_(webrtc::CreateBuiltinVideoDecoderFactory()) {}
  ~CountingVideoDecoderFactory() override = default;

  std::vector<webrtc::SdpVideoFormat> GetSupportedFormats() const override {
    return inner_->GetSupportedFormats();
  }

  std::unique_ptr<webrtc::VideoDecoder> Create(
      const webrtc::Environment& env,
      const webrtc::SdpVideoFormat& format) override {
    create_count_->count.fetch_add(1, std::memory_order_relaxed);
    return inner_->Create(env, format);
  }

 private:
  scoped_refptr<SharedCount> create_count_;
  std::unique_ptr<webrtc::VideoDecoderFactory> inner_;
};

}  // namespace

class ConnectionTest : public testing::Test, public Session::EventHandler {
 public:
  ConnectionTest()
      : task_environment_(base::test::TaskEnvironment::MainThreadType::IO),
        video_encode_thread_("VideoEncode"),
        audio_encode_thread_("AudioEncode"),
        audio_decode_thread_("AudioDecode") {
    video_encode_thread_.Start();
    audio_encode_thread_.Start();
    audio_decode_thread_.Start();
  }

  ConnectionTest(const ConnectionTest&) = delete;
  ConnectionTest& operator=(const ConnectionTest&) = delete;

  void DestroyHost() {
    host_connection_.reset();
    run_loop_->Quit();
  }

  void OnSessionStateChange(Session::State state) override {
    if (state == Session::AUTHENTICATED) {
      if (host_connection_) {
        host_session_->SetTransport(host_connection_->transport());
        host_connection_->Start();
      }
    } else if (state == Session::CLOSED || state == Session::FAILED) {
      if (host_connection_) {
        ErrorCode error =
            state == Session::CLOSED ? ErrorCode::OK : host_session_->error();
        host_connection_->Disconnect(error, {}, FROM_HERE);
      }
    }
  }

 protected:
  void SetUp() override {
    // Create fake sessions.
    owned_host_session_ = std::make_unique<FakeSession>();
    host_session_ = owned_host_session_.get();
    owned_client_session_ = std::make_unique<FakeSession>();
    client_session_ = owned_client_session_.get();

    // Set the polling interval to zero to prevent hangs from PostDelayedTask.
    WebrtcTransport::SetDataChannelPollingIntervalForTests(base::TimeDelta());

    host_connection_ = std::make_unique<WebrtcConnectionToClient>(
        /*ice_config_fetcher=*/nullptr);
    client_connection_ = std::make_unique<WebrtcConnectionToHost>();

    // Setup host side.
    host_connection_->SetEventHandler(&host_event_handler_);
    host_session_->SetEventHandler(this);
    host_connection_->set_clipboard_stub(&host_clipboard_stub_);
    host_connection_->set_host_stub(&host_stub_);
    host_connection_->set_input_stub(&host_input_stub_);

    // Setup client side.
    client_connection_->set_client_stub(&client_stub_);
    client_connection_->set_clipboard_stub(&client_clipboard_stub_);
    client_connection_->set_video_renderer(&client_video_renderer_);

    client_connection_->InitializeAudio(audio_decode_thread_.task_runner(),
                                        client_audio_player_.GetWeakPtr());
  }

  void Connect() {
    EXPECT_CALL(host_event_handler_, OnConnectionChannelsConnected())
        .WillOnce(InvokeWithoutArgs(this, &ConnectionTest::OnHostConnected));
    EXPECT_CALL(host_event_handler_, OnRouteChange(_, _))
        .Times(testing::AnyNumber());

    {
      testing::InSequence sequence;
      EXPECT_CALL(
          client_event_handler_,
          OnConnectionState(ConnectionToHost::CONNECTING, ErrorCode::OK));
      EXPECT_CALL(
          client_event_handler_,
          OnConnectionState(ConnectionToHost::AUTHENTICATED, ErrorCode::OK));
      EXPECT_CALL(client_event_handler_,
                  OnConnectionState(ConnectionToHost::CONNECTED, ErrorCode::OK))
          .WillOnce(
              InvokeWithoutArgs(this, &ConnectionTest::OnClientConnected));
    }
    EXPECT_CALL(client_event_handler_, OnRouteChanged(_, _))
        .Times(testing::AnyNumber());

    NetworkSettings network_settings(NetworkSettings::NAT_TRAVERSAL_OUTGOING);

    host_connection_->ApplyNetworkSettings(network_settings);

    client_connection_->Connect(
        std::move(owned_client_session_),
        TransportContext::ForTests(protocol::TransportRole::CLIENT),
        &client_event_handler_);
    client_connection_->ApplyNetworkSettings(network_settings);
    client_session_->SimulateConnection(host_session_);

    run_loop_ = std::make_unique<base::RunLoop>();
    run_loop_->Run();

    EXPECT_TRUE(client_connected_);
    EXPECT_TRUE(host_connected_);
  }

  void TearDown() override {
    client_connection_.reset();
    host_connection_.reset();
    base::RunLoop().RunUntilIdle();
  }

  void OnHostConnected() {
    host_connected_ = true;
    if (client_connected_ && run_loop_) {
      run_loop_->Quit();
    }
  }

  void OnClientConnected() {
    client_connected_ = true;
    if (host_connected_ && run_loop_) {
      run_loop_->Quit();
    }
  }

  std::unique_ptr<DesktopCapturer> WrapTestCapturer(
      std::unique_ptr<TestScreenCapturer> capturer) {
    return std::make_unique<DesktopCapturerWrapper>(std::move(capturer));
  }

  std::unique_ptr<DesktopCapturer> CreateTestCapturer() {
    return WrapTestCapturer(std::make_unique<TestScreenCapturer>());
  }

  void WaitNextVideoFrame() {
    size_t received_frames =
        client_video_renderer_.GetFrameConsumer()->received_frames().size();

    base::RunLoop run_loop;

    client_video_renderer_.GetFrameConsumer()->set_on_frame_callback(
        base::BindRepeating(&base::RunLoop::Quit, base::Unretained(&run_loop)));

    run_loop.Run();

    EXPECT_EQ(
        client_video_renderer_.GetFrameConsumer()->received_frames().size(),
        received_frames + 1);
    EXPECT_EQ(client_video_renderer_.GetVideoStub()->received_packets().size(),
              0U);
    client_video_renderer_.GetFrameConsumer()->set_on_frame_callback({});
  }

  void WaitFirstFrameStats() {
    if (!client_video_renderer_.GetFrameStatsConsumer()
             ->received_stats()
             .empty()) {
      return;
    }

    base::RunLoop run_loop;
    client_video_renderer_.GetFrameStatsConsumer()->set_on_stats_callback(
        base::BindRepeating(&base::RunLoop::Quit, base::Unretained(&run_loop)));
    run_loop.Run();
    client_video_renderer_.GetFrameStatsConsumer()->set_on_stats_callback({});

    EXPECT_FALSE(client_video_renderer_.GetFrameStatsConsumer()
                     ->received_stats()
                     .empty());
  }

  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<base::RunLoop> run_loop_;

  MockConnectionToClientEventHandler host_event_handler_;
  MockClipboardStub host_clipboard_stub_;
  MockHostStub host_stub_;
  MockInputStub host_input_stub_;
  std::unique_ptr<ConnectionToClient> host_connection_;
  std::unique_ptr<FakeSession> owned_host_session_;
  raw_ptr<FakeSession, AcrossTasksDanglingUntriaged> host_session_;
  bool host_connected_ = false;

  MockConnectionToHostEventCallback client_event_handler_;
  MockClientStub client_stub_;
  MockClipboardStub client_clipboard_stub_;
  FakeVideoRenderer client_video_renderer_;
  FakeAudioPlayer client_audio_player_;
  std::unique_ptr<ConnectionToHost> client_connection_;
  std::unique_ptr<FakeSession> owned_client_session_;
  raw_ptr<FakeSession, AcrossTasksDanglingUntriaged>
      client_session_;  // Owned by |client_connection_|.
  bool client_connected_ = false;

  base::Thread video_encode_thread_;
  base::Thread audio_encode_thread_;
  base::Thread audio_decode_thread_;
};

TEST_F(ConnectionTest, RejectConnection) {
  EXPECT_CALL(client_event_handler_,
              OnConnectionState(ConnectionToHost::CONNECTING, ErrorCode::OK));
  EXPECT_CALL(client_event_handler_,
              OnConnectionState(ConnectionToHost::CLOSED, ErrorCode::OK));

  client_connection_->Connect(
      std::move(owned_client_session_),
      TransportContext::ForTests(protocol::TransportRole::CLIENT),
      &client_event_handler_);
  client_session_->event_handler()->OnSessionStateChange(Session::CLOSED);
}

TEST_F(ConnectionTest, Disconnect) {
  Connect();

  EXPECT_CALL(client_event_handler_,
              OnConnectionState(ConnectionToHost::CLOSED, ErrorCode::OK));

  client_session_->Close(ErrorCode::OK, /* error_details= */ {}, FROM_HERE);
  base::RunLoop().RunUntilIdle();
}

TEST_F(ConnectionTest, Control) {
  Connect();

  Capabilities capabilities_msg;
  capabilities_msg.set_capabilities("test_capability");

  base::RunLoop run_loop;

  EXPECT_CALL(client_stub_,
              SetCapabilities(EqualsCapabilitiesMessage(capabilities_msg)))
      .WillOnce(QuitRunLoop(&run_loop));

  // Send capabilities from the host.
  host_connection_->client_stub()->SetCapabilities(capabilities_msg);

  run_loop.Run();
}

TEST_F(ConnectionTest, Events) {
  Connect();

  KeyEvent event;
  event.set_usb_keycode(3);
  event.set_pressed(true);

  base::RunLoop run_loop;

  EXPECT_CALL(host_input_stub_, InjectKeyEvent(EqualsKeyEvent(event)))
      .WillOnce(QuitRunLoop(&run_loop));

  // Send key event from the client.
  client_connection_->input_stub()->InjectKeyEvent(event);

  run_loop.Run();
}

TEST_F(ConnectionTest, Video) {
  Connect();

  std::unique_ptr<VideoStream> video_stream =
      host_connection_->StartVideoStream(webrtc::kFullDesktopScreenId,
                                         CreateTestCapturer());

  // Receive 5 frames.
  for (int i = 0; i < 5; ++i) {
    WaitNextVideoFrame();
  }
}

TEST_F(ConnectionTest, CustomVideoDecoderFactory) {
  auto decoder_create_count =
      base::MakeRefCounted<CountingVideoDecoderFactory::SharedCount>();
  static_cast<WebrtcConnectionToHost*>(client_connection_.get())
      ->SetVideoDecoderFactoryForTesting(
          std::make_unique<CountingVideoDecoderFactory>(decoder_create_count));

  Connect();

  std::unique_ptr<VideoStream> video_stream =
      host_connection_->StartVideoStream(webrtc::kFullDesktopScreenId,
                                         CreateTestCapturer());

  WaitNextVideoFrame();
  EXPECT_GT(decoder_create_count->count.load(std::memory_order_relaxed), 0);
}

// Verifies that the VideoStream doesn't lose any video frames while the
// connection is being established.
TEST_F(ConnectionTest, VideoWithSlowSignaling) {
  // Add signaling delay to slow down connection handshake.
  host_session_->set_signaling_delay(base::Milliseconds(100));
  client_session_->set_signaling_delay(base::Milliseconds(100));

  Connect();

  std::unique_ptr<VideoStream> video_stream =
      host_connection_->StartVideoStream(webrtc::kFullDesktopScreenId,
                                         CreateTestCapturer());

  WaitNextVideoFrame();
}

TEST_F(ConnectionTest, DestroyOnIncomingMessage) {
  Connect();

  KeyEvent event;
  event.set_usb_keycode(3);
  event.set_pressed(true);

  base::RunLoop run_loop;

  EXPECT_CALL(host_input_stub_, InjectKeyEvent(EqualsKeyEvent(event)))
      .WillOnce(DoAll(InvokeWithoutArgs(this, &ConnectionTest::DestroyHost),
                      QuitRunLoop(&run_loop)));

  // Send key event from the client.
  client_connection_->input_stub()->InjectKeyEvent(event);

  run_loop.Run();
}

TEST_F(ConnectionTest, VideoStats) {
  Connect();

  base::TimeTicks start_time = base::TimeTicks::Now();
  base::TimeTicks event_timestamp = base::TimeTicks::FromInternalValue(42);

  scoped_refptr<InputEventTimestampsSourceImpl> input_event_timestamps_source =
      new InputEventTimestampsSourceImpl();

  input_event_timestamps_source->OnEventReceived(
      InputEventTimestamps{event_timestamp, start_time});

  std::unique_ptr<VideoStream> video_stream =
      host_connection_->StartVideoStream(webrtc::kFullDesktopScreenId,
                                         CreateTestCapturer());
  video_stream->SetEventTimestampsSource(input_event_timestamps_source);
  WaitNextVideoFrame();

  base::TimeTicks finish_time = base::TimeTicks::Now();

  WaitFirstFrameStats();

  const FrameStats& stats =
      client_video_renderer_.GetFrameStatsConsumer()->received_stats().front();

  EXPECT_GT(stats.host_stats.frame_size, 0);

  EXPECT_EQ(stats.host_stats.latest_event_timestamp, event_timestamp);
  EXPECT_NE(stats.host_stats.capture_delay, base::TimeDelta::Max());
  EXPECT_NE(stats.host_stats.capture_overhead_delay, base::TimeDelta::Max());
  EXPECT_NE(stats.host_stats.encode_delay, base::TimeDelta::Max());
  EXPECT_NE(stats.host_stats.send_pending_delay, base::TimeDelta::Max());

  EXPECT_FALSE(stats.client_stats.time_received.is_null());
  EXPECT_FALSE(stats.client_stats.time_decoded.is_null());
  EXPECT_FALSE(stats.client_stats.time_rendered.is_null());

  EXPECT_LE(start_time + stats.host_stats.capture_pending_delay +
                stats.host_stats.capture_delay +
                stats.host_stats.capture_overhead_delay +
                stats.host_stats.encode_delay +
                stats.host_stats.send_pending_delay,
            stats.client_stats.time_received);
  EXPECT_LE(stats.client_stats.time_received, stats.client_stats.time_decoded);
  EXPECT_LE(stats.client_stats.time_decoded, stats.client_stats.time_rendered);
  EXPECT_LE(stats.client_stats.time_rendered, finish_time);
}

TEST_F(ConnectionTest, Audio) {
  Connect();

  std::unique_ptr<AudioStream> audio_stream =
      host_connection_->StartAudioStream(std::make_unique<TestAudioSource>());

  // Wait for 1 second worth of stereo audio samples (after skipping the initial
  // 300 ms warmup window in Verify(), 700 ms provides 700 left-channel and
  // 1,400 right-channel cycles for zero-crossing frequency estimation).
  client_audio_player_.WaitForSamples(kAudioSampleRate);
  client_audio_player_.Verify();
}

TEST_F(ConnectionTest, FirstCaptureFailed) {
  Connect();

  auto test_capturer = std::make_unique<TestScreenCapturer>();
  test_capturer->FailNthFrame(0);
  auto video_stream = host_connection_->StartVideoStream(
      webrtc::kFullDesktopScreenId, WrapTestCapturer(std::move(test_capturer)));

  WaitNextVideoFrame();
}

TEST_F(ConnectionTest, SecondCaptureFailed) {
  Connect();

  auto test_capturer = std::make_unique<TestScreenCapturer>();
  test_capturer->FailNthFrame(1);
  auto video_stream = host_connection_->StartVideoStream(
      webrtc::kFullDesktopScreenId, WrapTestCapturer(std::move(test_capturer)));

  WaitNextVideoFrame();
  WaitNextVideoFrame();
}

TEST_F(ConnectionTest, WebrtcAudioFifoPlayoutBinding) {
  Connect();

  // 1. Instantiate SPSC pipe.
  std::unique_ptr<IpcFifoBufferWriter> writer;
  std::unique_ptr<IpcFifoBufferReader> reader;
  ASSERT_TRUE(CreateIpcFifoBuffer(kDefaultFifoBufferCapacity, writer, reader));

  // 2. Bind the SPSC writer to WebrtcConnectionToClient.
  host_connection_->SetAudioWriter(std::move(writer));

  // 3. Create a fake audio track and stream.
  webrtc::scoped_refptr<FakeAudioTrackSource> source(
      new webrtc::RefCountedObject<FakeAudioTrackSource>());
  webrtc::scoped_refptr<FakeAudioTrack> track(
      new webrtc::RefCountedObject<FakeAudioTrack>(source.get()));
  webrtc::scoped_refptr<FakeMediaStream> stream(
      new webrtc::RefCountedObject<FakeMediaStream>(track.get()));

  // 4. Trigger track addition.
  // Cast to WebrtcConnectionToClient to call OnWebrtcTransportMediaStreamAdded.
  auto* webrtc_connection =
      static_cast<WebrtcConnectionToClient*>(host_connection_.get());
  webrtc_connection->OnWebrtcTransportMediaStreamAdded(stream);

  // Verify that the track is registered.
  ASSERT_FALSE(source->sinks().empty());

  // 5. Inject a frame to trigger format handshake.
  EXPECT_CALL(host_event_handler_, OnIncomingAudioFormatChanged(_, _))
      .WillOnce(base::test::RunOnceCallback<1>(true));
  std::vector<uint8_t> data = {1, 2, 3, 4};
  source->sinks()[0]->OnData(data.data(), 16, 48000, 2, 1);

  // Wait for the SPSC format changed handshake to complete deterministically!
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return webrtc_connection->FormatHandshakeCompleteForTesting();
  }));

  // The first frame is dropped due to handshake pending, so buffer remains
  // empty.
  ASSERT_EQ(reader->GetBufferedBytes(), 0u);

  // 6. Inject a second frame. Playout direct SPSC write succeeds!
  source->sinks()[0]->OnData(data.data(), 16, 48000, 2, 1);
  ASSERT_EQ(reader->GetBufferedBytes(), 4u);

  // 7. Trigger track removal.
  webrtc_connection->OnWebrtcTransportMediaStreamRemoved(stream);

  // Verify that the track is safely unregistered.
  ASSERT_TRUE(source->sinks().empty());
}

TEST_F(ConnectionTest, TargetFramerate) {
  Connect();

  auto test_capturer = std::make_unique<TestScreenCapturer>();
  TestScreenCapturer* capturer_ptr = test_capturer.get();
  std::unique_ptr<VideoStream> video_stream =
      host_connection_->StartVideoStream(
          webrtc::kFullDesktopScreenId,
          WrapTestCapturer(std::move(test_capturer)));

  WaitNextVideoFrame();
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return capturer_ptr->last_max_frame_rate() ==
           static_cast<uint32_t>(kTargetFrameRate);
  }));
  // Initial unconfigured sink wants (INT_MAX) should be clamped to
  // kTargetFrameRate.
  EXPECT_EQ(capturer_ptr->max_seen_frame_rate(),
            static_cast<uint32_t>(kTargetFrameRate));

  video_stream->SetTargetFramerate(60);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return capturer_ptr->last_max_frame_rate() == 60u; }));
  EXPECT_EQ(capturer_ptr->max_seen_frame_rate(), 60u);

  video_stream->SetTargetFramerate(15);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return capturer_ptr->last_max_frame_rate() == 15u; }));
}

}  // namespace remoting::protocol
