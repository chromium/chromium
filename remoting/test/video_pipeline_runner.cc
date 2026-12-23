// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/video_pipeline_runner.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/raw_ref.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/run_loop.h"
#include "base/task/bind_post_task.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_run_loop_timeout.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "remoting/base/source_location.h"
#include "remoting/protocol/client_stub.h"
#include "remoting/protocol/clipboard_stub.h"
#include "remoting/protocol/connection_to_client.h"
#include "remoting/protocol/connection_to_host.h"
#include "remoting/protocol/desktop_capturer.h"
#include "remoting/protocol/errors.h"
#include "remoting/protocol/fake_session.h"
#include "remoting/protocol/frame_consumer.h"
#include "remoting/protocol/frame_stats.h"
#include "remoting/protocol/host_stub.h"
#include "remoting/protocol/ice_config_fetcher.h"
#include "remoting/protocol/input_event_timestamps.h"
#include "remoting/protocol/input_stub.h"
#include "remoting/protocol/message_pipe.h"
#include "remoting/protocol/network_settings.h"
#include "remoting/protocol/peer_connection_controls.h"
#include "remoting/protocol/session.h"
#include "remoting/protocol/transport.h"
#include "remoting/protocol/transport_context.h"
#include "remoting/protocol/video_renderer.h"
#include "remoting/protocol/video_stream.h"
#include "remoting/protocol/webrtc_connection_to_client.h"
#include "remoting/protocol/webrtc_connection_to_host.h"
#include "remoting/protocol/webrtc_transport.h"
#include "remoting/test/video_pipeline_client_components.h"
#include "third_party/webrtc/modules/desktop_capture/shared_memory.h"

namespace remoting::test {

namespace {

class NoOpClipboardStub : public protocol::ClipboardStub {
 public:
  void InjectClipboardEvent(const protocol::ClipboardEvent&) override {}
};

class NoOpInputStub : public protocol::InputStub {
 public:
  void InjectKeyEvent(const protocol::KeyEvent&) override {}
  void InjectTextEvent(const protocol::TextEvent&) override {}
  void InjectMouseEvent(const protocol::MouseEvent&) override {}
  void InjectTouchEvent(const protocol::TouchEvent&) override {}
};

class NoOpHostStub : public protocol::HostStub {
 public:
  void NotifyClientResolution(const protocol::ClientResolution&) override {}
  void ControlVideo(const protocol::VideoControl&) override {}
  void ControlAudio(const protocol::AudioControl&) override {}
  void ControlPeerConnection(
      const protocol::PeerConnectionParameters&) override {}
  void SetCapabilities(const protocol::Capabilities&) override {}
  void RequestPairing(const protocol::PairingRequest&) override {}
  void DeliverClientMessage(const protocol::ExtensionMessage&) override {}
  void SelectDesktopDisplay(
      const protocol::SelectDesktopDisplayRequest&) override {}
  void SetVideoLayout(const protocol::VideoLayout&) override {}
};

class NoOpClientStub : public protocol::ClientStub {
 public:
  void SetCapabilities(const protocol::Capabilities&) override {}
  void SetPairingResponse(const protocol::PairingResponse&) override {}
  void DeliverHostMessage(const protocol::ExtensionMessage&) override {}
  void SetVideoLayout(const protocol::VideoLayout&) override {}
  void SetTransportInfo(const protocol::TransportInfo&) override {}
  void SetActiveDisplay(const protocol::ActiveDisplay&) override {}
  void ControlMicrophone(const protocol::MicrophoneControl&) override {}
  void InjectClipboardEvent(const protocol::ClipboardEvent&) override {}
  void SetCursorShape(const protocol::CursorShapeInfo&) override {}
  void SetHostCursorPosition(const protocol::HostCursorPosition&) override {}
  void SetKeyboardLayout(const protocol::KeyboardLayout&) override {}
};

// Non-null sentinels stamped onto `HostFrameStats::latest_event_timestamp` for
// frames captured during vs. after the active recording window. Used to gate
// client-side `FrameStats` collection so frames captured during warm-up or
// after `StopAndDrain()` cannot leak into the recording window, while
// extrapolated top-off frames (whose `ResetTimestamps()` clears
// `latest_event_timestamp`) are still accepted while the gate is open.
constexpr base::TimeTicks kRecordingEpochMarker =
    base::TimeTicks() + base::Microseconds(1);
constexpr base::TimeTicks kPostRecordingEpochMarker =
    base::TimeTicks() + base::Microseconds(2);

// Thread-safe `InputEventTimestampsSource` that stamps recording-phase
// sentinels onto captured frames. `StartRecording()` is called on the main
// thread, `StopRecording()` may be called from any thread (via
// `StopWindowState::StopAndDrain()` or main-thread teardown), and
// `TakeLastEventTimestamps()` is called on `WebrtcVideoStream`'s capture
// thread. Phase transitions are synchronized via release/acquire ordering on
// `phase_`.
class RecordingWindowTimestampsSource
    : public protocol::InputEventTimestampsSource {
 public:
  RecordingWindowTimestampsSource() = default;

  void StartRecording() {
    phase_.store(Phase::kRecording, std::memory_order_release);
  }

  void StopRecording() {
    phase_.store(Phase::kStopped, std::memory_order_release);
  }

  protocol::InputEventTimestamps TakeLastEventTimestamps() override {
    switch (phase_.load(std::memory_order_acquire)) {
      case Phase::kWarmup:
        return {};
      case Phase::kRecording:
        return {
            .client_timestamp = kRecordingEpochMarker,
            .host_timestamp = base::TimeTicks::Now(),
        };
      case Phase::kStopped:
        return {
            .client_timestamp = kPostRecordingEpochMarker,
            .host_timestamp = base::TimeTicks::Now(),
        };
    }
  }

 private:
  enum class Phase { kWarmup, kRecording, kStopped };

  ~RecordingWindowTimestampsSource() override = default;

  std::atomic<Phase> phase_{Phase::kWarmup};
};

// Wraps a `DesktopCapturer` to notify `on_destroyed` strictly after the inner
// capturer (including `MetricsRecordingDesktopCapturer` and caller-owned
// capturer state) has been destroyed on `WebrtcVideoStream`'s capture thread.
class CapturerLifecycleWrapper : public DesktopCapturer {
 public:
  CapturerLifecycleWrapper(std::unique_ptr<DesktopCapturer> inner,
                           base::OnceClosure on_destroyed)
      : inner_(std::move(inner)), on_destroyed_(std::move(on_destroyed)) {}
  CapturerLifecycleWrapper(const CapturerLifecycleWrapper&) = delete;
  CapturerLifecycleWrapper& operator=(const CapturerLifecycleWrapper&) = delete;
  ~CapturerLifecycleWrapper() override {
    inner_.reset();
    if (on_destroyed_) {
      std::move(on_destroyed_).Run();
    }
  }

  void Start(Callback* callback) override { inner_->Start(callback); }
  void SetSharedMemoryFactory(
      std::unique_ptr<webrtc::SharedMemoryFactory> factory) override {
    inner_->SetSharedMemoryFactory(std::move(factory));
  }
  void SelectSource(SourceId id) override { inner_->SelectSource(id); }
  void CaptureFrame() override { inner_->CaptureFrame(); }
  void SetMaxFrameRate(uint32_t max_frame_rate) override {
    inner_->SetMaxFrameRate(max_frame_rate);
  }
  void Pause(bool pause) override { inner_->Pause(pause); }
  void BoostCaptureRate(base::TimeDelta capture_interval,
                        base::TimeDelta duration) override {
    inner_->BoostCaptureRate(capture_interval, duration);
  }
  uint64_t GetLastFrameTraceId() const override {
    return inner_->GetLastFrameTraceId();
  }

 private:
  std::unique_ptr<DesktopCapturer> inner_;
  base::OnceClosure on_destroyed_;
};

// Filters pre-recording in-flight `FrameStats` until the first frame stamped
// with `kRecordingEpochMarker` arrives, then forwards subsequent stats
// (including extrapolated top-off frames) until a post-recording frame stamped
// with `kPostRecordingEpochMarker` closes the gate.
class RecordingGatedVideoRenderer : public protocol::VideoRenderer,
                                    public protocol::FrameStatsConsumer {
 public:
  explicit RecordingGatedVideoRenderer(PipelineVideoRenderer& inner)
      : inner_(inner) {}
  RecordingGatedVideoRenderer(const RecordingGatedVideoRenderer&) = delete;
  RecordingGatedVideoRenderer& operator=(const RecordingGatedVideoRenderer&) =
      delete;
  ~RecordingGatedVideoRenderer() override = default;

  void EnableRecordingGate() { gate_state_ = GateState::kWaitingForStart; }

  // protocol::VideoRenderer implementation.
  bool Initialize(const ClientContext& client_context,
                  protocol::FrameStatsConsumer* stats_consumer) override {
    return inner_->Initialize(client_context, stats_consumer);
  }
  protocol::VideoStub* GetVideoStub() override {
    return inner_->GetVideoStub();
  }
  protocol::FrameConsumer* GetFrameConsumer() override {
    return inner_->GetFrameConsumer();
  }
  protocol::FrameStatsConsumer* GetFrameStatsConsumer() override {
    return this;
  }

  // protocol::FrameStatsConsumer implementation.
  void OnVideoFrameStats(const protocol::FrameStats& stats) override {
    switch (gate_state_) {
      case GateState::kDisabled:
        break;
      case GateState::kWaitingForStart:
        if (stats.host_stats.latest_event_timestamp == kRecordingEpochMarker) {
          gate_state_ = GateState::kOpen;
          break;
        }
        if (stats.host_stats.latest_event_timestamp ==
            kPostRecordingEpochMarker) {
          gate_state_ = GateState::kClosed;
        }
        return;
      case GateState::kOpen:
        if (stats.host_stats.latest_event_timestamp ==
            kPostRecordingEpochMarker) {
          gate_state_ = GateState::kClosed;
          return;
        }
        break;
      case GateState::kClosed:
        return;
    }
    inner_->OnVideoFrameStats(stats);
  }

 private:
  enum class GateState { kDisabled, kWaitingForStart, kOpen, kClosed };

  const raw_ref<PipelineVideoRenderer> inner_;
  GateState gate_state_ = GateState::kDisabled;
};

// Thread-safe shared state coordinating window termination across the main
// thread and caller/worker threads. `StopAndDrain()` may be called from any
// thread; `stopped.exchange(true, acq_rel)` guarantees at most one caller
// invokes `metrics->StopRecording()`, `timestamps_source->StopRecording()`,
// and moves/posts `on_stopped_on_main` to `main_runner`.
struct StopWindowState : public base::RefCountedThreadSafe<StopWindowState> {
  StopWindowState(
      scoped_refptr<CaptureMetricsState> metrics_in,
      scoped_refptr<RecordingWindowTimestampsSource> timestamps_source_in,
      scoped_refptr<base::SingleThreadTaskRunner> main_runner_in,
      base::OnceCallback<void(base::TimeTicks, base::TimeDelta)>
          on_stopped_on_main_in)
      : metrics(std::move(metrics_in)),
        timestamps_source(std::move(timestamps_source_in)),
        main_runner(std::move(main_runner_in)),
        on_stopped_on_main(std::move(on_stopped_on_main_in)) {}

  void StopAndDrain(base::TimeDelta drain_delay) {
    if (stopped.exchange(true, std::memory_order_acq_rel)) {
      return;
    }
    metrics->StopRecording();
    timestamps_source->StopRecording();
    const base::TimeTicks stop_ticks = base::TimeTicks::Now();
    if (main_runner->BelongsToCurrentThread()) {
      std::move(on_stopped_on_main).Run(stop_ticks, drain_delay);
    } else {
      main_runner->PostTask(
          FROM_HERE, base::BindOnce(std::move(on_stopped_on_main), stop_ticks,
                                    drain_delay));
    }
  }

  scoped_refptr<CaptureMetricsState> metrics;
  scoped_refptr<RecordingWindowTimestampsSource> timestamps_source;
  scoped_refptr<base::SingleThreadTaskRunner> main_runner;
  base::OnceCallback<void(base::TimeTicks, base::TimeDelta)> on_stopped_on_main;
  std::atomic<bool> stopped{false};

 private:
  friend class base::RefCountedThreadSafe<StopWindowState>;
  ~StopWindowState() = default;
};

// Ensures `sequence_loop` cannot deadlock if a caller drops
// `StopAndDrainCallback` without invoking it.
struct StopCallbackGuard {
  explicit StopCallbackGuard(scoped_refptr<StopWindowState> state_in)
      : state(std::move(state_in)) {}
  StopCallbackGuard(const StopCallbackGuard&) = delete;
  StopCallbackGuard& operator=(const StopCallbackGuard&) = delete;
  ~StopCallbackGuard() {
    if (state) {
      state->StopAndDrain(base::TimeDelta());
    }
  }

  scoped_refptr<StopWindowState> state;
};

void PopulateSampleMetrics(VideoPipelineRunResult& result) {
  std::vector<double> capture_ms;
  std::vector<double> capture_overhead_ms;
  std::vector<double> encode_pending_ms;
  std::vector<double> encode_ms;
  std::vector<double> host_total_ms;
  std::vector<double> client_rgb_ms;
  std::vector<double> client_render_ms;

  const size_t sample_count = result.samples.size();
  capture_ms.reserve(sample_count);
  capture_overhead_ms.reserve(sample_count);
  encode_pending_ms.reserve(sample_count);
  encode_ms.reserve(sample_count);
  host_total_ms.reserve(sample_count);
  client_rgb_ms.reserve(sample_count);
  client_render_ms.reserve(sample_count);

  int64_t quality_sum = 0;
  size_t quality_count = 0;
  for (const auto& s : result.samples) {
    if (s.capture_ms.has_value()) {
      capture_ms.push_back(*s.capture_ms);
    }
    if (s.capture_overhead_ms.has_value()) {
      capture_overhead_ms.push_back(*s.capture_overhead_ms);
    }
    if (s.encode_pending_ms.has_value()) {
      encode_pending_ms.push_back(*s.encode_pending_ms);
    }
    if (s.encode_ms.has_value()) {
      encode_ms.push_back(*s.encode_ms);
    }
    if (s.capture_ms.has_value() && s.capture_overhead_ms.has_value() &&
        s.encode_pending_ms.has_value() && s.encode_ms.has_value()) {
      host_total_ms.push_back(*s.capture_ms + *s.capture_overhead_ms +
                              *s.encode_pending_ms + *s.encode_ms);
    }
    if (s.client_rgb_ms.has_value()) {
      client_rgb_ms.push_back(*s.client_rgb_ms);
    }
    if (s.client_render_ms.has_value()) {
      client_render_ms.push_back(*s.client_render_ms);
    }
    result.total_encoded_bytes += s.frame_size_bytes;
    result.max_frame_bytes =
        std::max(result.max_frame_bytes, s.frame_size_bytes);
    if (s.frame_quality.has_value()) {
      quality_sum += *s.frame_quality;
      quality_count++;
    }
    if (s.bandwidth_estimate_kbps.has_value()) {
      result.webrtc_bwe_kbps = *s.bandwidth_estimate_kbps;
    }
  }

  result.capture_latency = ComputeLatencyStats(capture_ms);
  result.capture_overhead_latency = ComputeLatencyStats(capture_overhead_ms);
  result.encode_pending_latency = ComputeLatencyStats(encode_pending_ms);
  result.encode_latency = ComputeLatencyStats(encode_ms);
  result.host_pipeline_latency = ComputeLatencyStats(host_total_ms);
  result.client_yuv_to_rgb_latency = ComputeLatencyStats(client_rgb_ms);
  result.client_render_latency = ComputeLatencyStats(client_render_ms);
  result.mean_frame_quality =
      quality_count > 0 ? static_cast<double>(quality_sum) / quality_count
                        : 0.0;
}

// Single-use main-thread orchestrator for one loopback WebRTC video pipeline
// session (`ConnectLoopbackSession` -> `StartStreamAndWarmup` ->
// `RunRecordingWindow` -> `TeardownSession` -> `BuildResult`).
class SessionRunState : public protocol::Session::EventHandler,
                        public protocol::ConnectionToClient::EventHandler,
                        public protocol::ConnectionToHost::HostEventCallback {
 public:
  explicit SessionRunState(const VideoPipelineRunOptions& options)
      : options_(options) {}
  ~SessionRunState() override = default;

  VideoPipelineRunResult Execute(
      std::unique_ptr<DesktopCapturer> raw_capturer,
      VideoPipelineRunner::TimedWindowCallback on_timed_window_started,
      std::optional<size_t> stop_after_delivered_frames,
      bool disable_run_loop_timeout) {
    CHECK(raw_capturer);
    const base::TimeDelta previous_polling_interval =
        protocol::WebrtcTransport::SetDataChannelPollingIntervalForTests(
            base::TimeDelta());
    base::ScopedClosureRunner restore_polling_interval(base::BindOnce(
        [](base::TimeDelta interval) {
          protocol::WebrtcTransport::SetDataChannelPollingIntervalForTests(
              interval);
        },
        previous_polling_interval));

    ConnectLoopbackSession();
    if (!session_failed_) {
      StartStreamAndWarmup(std::move(raw_capturer));
    }
    base::TimeTicks start_time;
    if (!session_failed_) {
      start_time = RunRecordingWindow(std::move(on_timed_window_started),
                                      stop_after_delivered_frames,
                                      disable_run_loop_timeout);
    }
    if (start_time.is_null()) {
      start_time = base::TimeTicks::Now();
    }
    if (effective_end_time_.is_null()) {
      effective_end_time_ = base::TimeTicks::Now();
    }

    TeardownSession();
    return BuildResult(start_time, effective_end_time_);
  }

  // protocol::Session::EventHandler implementation.
  void OnSessionStateChange(protocol::Session::State state) override {
    if (state == protocol::Session::AUTHENTICATED && host_connection_) {
      host_session_->SetTransport(host_connection_->transport());
      host_connection_->Start();
    } else if (state == protocol::Session::CLOSED ||
               state == protocol::Session::FAILED) {
      if (host_connection_) {
        host_connection_->Disconnect(protocol::ErrorCode::OK, {}, FROM_HERE);
      }
      if (!tearing_down_) {
        if (!session_failed_) {
          LOG(ERROR) << "VideoPipelineRunner host session ended unexpectedly: "
                     << "state=" << static_cast<int>(state);
        }
        AbortActiveLoop();
      }
    }
  }

  // protocol::ConnectionToClient::EventHandler implementation.
  void CreateMediaStreams() override {}
  void OnConnectionChannelsConnected() override {
    host_connected_ = true;
    MaybeQuitConnectLoop();
  }
  void OnTransportProtocolChange(const std::string& /*protocol*/) override {}
  void OnRouteChange(const std::string& /*channel_name*/,
                     const protocol::TransportRoute& /*route*/) override {}
  void OnIncomingAudioFormatChanged(
      const protocol::AudioSampleInfo& /*info*/,
      base::OnceCallback<void(bool)> ack) override {
    std::move(ack).Run(false);
  }
  void OnIncomingDataChannel(
      const std::string& /*channel_name*/,
      std::unique_ptr<protocol::MessagePipe> /*pipe*/) override {}
  void OnConnectionClosed(protocol::ErrorCode error,
                          std::string_view error_details,
                          const SourceLocation& location) override {
    if (!tearing_down_) {
      if (!session_failed_) {
        LOG(ERROR) << "VideoPipelineRunner host connection closed "
                      "unexpectedly: error="
                   << static_cast<int>(error) << " details=" << error_details;
      }
      AbortActiveLoop();
    }
    if (host_session_) {
      host_session_->SetTransport(nullptr);
      if (!host_session_->is_closed()) {
        host_session_->Close(error, error_details, location);
      }
    }
  }

  // protocol::ConnectionToHost::HostEventCallback implementation.
  void OnConnectionState(protocol::ConnectionToHost::State state,
                         protocol::ErrorCode error) override {
    if (state == protocol::ConnectionToHost::CONNECTED) {
      client_connected_ = true;
      MaybeQuitConnectLoop();
    } else if (!tearing_down_ &&
               (state == protocol::ConnectionToHost::CLOSED ||
                state == protocol::ConnectionToHost::FAILED)) {
      if (!session_failed_) {
        LOG(ERROR) << "VideoPipelineRunner client connection ended "
                      "unexpectedly: state="
                   << static_cast<int>(state)
                   << " error=" << static_cast<int>(error);
      }
      AbortActiveLoop();
    }
  }
  void OnConnectionReady(bool /*ready*/) override {}
  void OnRouteChanged(const std::string& /*channel_name*/,
                      const protocol::TransportRoute& /*route*/) override {}

 private:
  void ConnectLoopbackSession() {
    host_session_ = std::make_unique<protocol::FakeSession>();
    auto client_session = std::make_unique<protocol::FakeSession>();

    host_connection_ = std::make_unique<protocol::WebrtcConnectionToClient>(
        /*ice_config_fetcher=*/nullptr);
    host_connection_->ApplySessionOptions(options_.session_options);

    client_connection_ = std::make_unique<protocol::WebrtcConnectionToHost>();
    if (options_.client_mode == VideoPipelineClientMode::kTransportOnly) {
      client_connection_->SetVideoDecoderFactoryForTesting(
          std::make_unique<FastSinkVideoDecoderFactory>());
    }

    host_connection_->SetEventHandler(this);
    host_session_->SetEventHandler(this);
    host_connection_->set_clipboard_stub(&host_clipboard_stub_);
    host_connection_->set_host_stub(&host_stub_);
    host_connection_->set_input_stub(&host_input_stub_);

    client_connection_->set_client_stub(&client_stub_);
    client_connection_->set_clipboard_stub(&client_clipboard_stub_);
    client_connection_->set_video_renderer(&gated_renderer_);

    protocol::NetworkSettings network_settings(
        protocol::NetworkSettings::NAT_TRAVERSAL_OUTGOING);
    host_connection_->ApplyNetworkSettings(network_settings);

    scoped_refptr<protocol::TransportContext> client_transport_context =
        protocol::TransportContext::ForTests(protocol::TransportRole::CLIENT);
    client_transport_context->set_preferred_video_format(
        options_.preferred_video_format);

    base::RunLoop connect_loop;
    on_both_connected_ = connect_loop.QuitClosure();
    {
      protocol::FakeSession* raw_client_session = client_session.get();
      client_connection_->Connect(std::move(client_session),
                                  client_transport_context, this);
      client_connection_->ApplyNetworkSettings(network_settings);
      raw_client_session->SimulateConnection(host_session_.get());
    }
    if (!session_failed_ && !(host_connected_ && client_connected_)) {
      base::AutoReset<base::RepeatingClosure> active_loop(
          &active_loop_quit_, connect_loop.QuitClosure());
      connect_loop.Run();
    }
    on_both_connected_.Reset();
    if (!session_failed_ && !(host_connected_ && client_connected_)) {
      LOG(ERROR) << "VideoPipelineRunner timed out waiting for loopback "
                    "session connection.";
      session_failed_ = true;
    }
  }

  void StartStreamAndWarmup(std::unique_ptr<DesktopCapturer> raw_capturer) {
    if (options_.bitrate_kbps > 0) {
      const int target_bps =
          base::saturated_cast<int>(int64_t{options_.bitrate_kbps} * 1000);
      host_connection_->peer_connection_controls()->SetPreferredBitrates(
          target_bps, target_bps);
    }

    base::RunLoop warmup_loop;
    bool warmup_completed = false;
    video_renderer_.SetWarmupCompleteCallback(base::BindOnce(
        [](bool* completed, base::RepeatingClosure quit) {
          *completed = true;
          quit.Run();
        },
        base::Unretained(&warmup_completed), warmup_loop.QuitClosure()));

    auto metrics_capturer = std::make_unique<MetricsRecordingDesktopCapturer>(
        std::move(raw_capturer), metrics_);
    auto lifecycle_capturer = std::make_unique<CapturerLifecycleWrapper>(
        std::move(metrics_capturer),
        base::BindPostTask(
            base::SingleThreadTaskRunner::GetCurrentDefault(),
            base::BindOnce(
                [](scoped_refptr<base::RefCountedData<bool>> destroyed,
                   base::RepeatingClosure quit) {
                  destroyed->data = true;
                  quit.Run();
                },
                capturer_destroyed_, capturer_destroyed_loop_.QuitClosure())));

    video_stream_ = host_connection_->StartVideoStream(
        options_.screen_id, std::move(lifecycle_capturer));
    video_stream_->SetEventTimestampsSource(timestamps_source_);
    constexpr int kMaxTargetFps = 1000;
    video_stream_->SetTargetFramerate(
        std::clamp(options_.target_fps, 1, kMaxTargetFps));

    // Wait for 1 end-to-end warm-up frame before starting timed recording.
    if (!session_failed_) {
      base::AutoReset<base::RepeatingClosure> active_loop(
          &active_loop_quit_, warmup_loop.QuitClosure());
      warmup_loop.Run();
    }
    video_renderer_.SetWarmupCompleteCallback({});
    if (!session_failed_ && !warmup_completed) {
      LOG(ERROR) << "VideoPipelineRunner timed out waiting for warm-up frame.";
      session_failed_ = true;
    }
  }

  base::TimeTicks RunRecordingWindow(
      VideoPipelineRunner::TimedWindowCallback on_timed_window_started,
      std::optional<size_t> stop_after_delivered_frames,
      bool disable_run_loop_timeout) {
    base::RunLoop sequence_loop;
    sequence_loop_quit_ = sequence_loop.QuitClosure();

    auto stop_state = base::MakeRefCounted<StopWindowState>(
        metrics_, timestamps_source_,
        base::SingleThreadTaskRunner::GetCurrentDefault(),
        base::BindOnce(&SessionRunState::OnWindowStopped,
                       window_weak_factory_.GetWeakPtr()));

    if (stop_after_delivered_frames.has_value()) {
      const size_t target_count =
          std::max<size_t>(1, *stop_after_delivered_frames);
      video_renderer_.SetOnSampleRecordedCallback(base::BindRepeating(
          [](scoped_refptr<StopWindowState> state, size_t target,
             size_t count) {
            if (count >= target) {
              state->StopAndDrain(base::TimeDelta());
            }
          },
          stop_state, target_count));
    }

    gated_renderer_.EnableRecordingGate();
    video_renderer_.StartRecording(options_.reserve_samples);
    metrics_->BeginRecording();
    timestamps_source_->StartRecording();
    const base::TimeTicks start_time = base::TimeTicks::Now();

    {
      std::optional<base::test::ScopedDisableRunLoopTimeout>
          disable_run_timeout;
      if (disable_run_loop_timeout) {
        disable_run_timeout.emplace();
      }
      base::AutoReset<base::RepeatingClosure> active_loop(
          &active_loop_quit_, sequence_loop.QuitClosure());
      if (on_timed_window_started) {
        auto stop_and_drain = base::BindOnce(
            [](std::unique_ptr<StopCallbackGuard> guard,
               base::TimeDelta drain_delay) {
              scoped_refptr<StopWindowState> state = std::move(guard->state);
              state->StopAndDrain(drain_delay);
            },
            std::make_unique<StopCallbackGuard>(stop_state));
        std::move(on_timed_window_started).Run(std::move(stop_and_drain));
      }
      if (!session_failed_ && !sequence_loop_exited_) {
        sequence_loop.Run();
      }
    }

    window_weak_factory_.InvalidateWeakPtrs();
    drain_timer_.Stop();
    sequence_loop_quit_.Reset();
    video_renderer_.StopRecording();
    video_renderer_.SetOnSampleRecordedCallback({});
    if (!session_failed_ && !sequence_loop_exited_) {
      LOG(ERROR) << "VideoPipelineRunner timed out waiting for recording "
                    "window to complete.";
      session_failed_ = true;
    }
    return start_time;
  }

  void TeardownSession() {
    // Tear down video stream and PeerConnections before summarizing results.
    tearing_down_ = true;
    metrics_->StopRecording();
    timestamps_source_->StopRecording();
    const bool had_video_stream = (video_stream_ != nullptr);
    video_stream_.reset();
    if (client_connection_) {
      client_connection_->Disconnect(protocol::ErrorCode::OK);
    }
    if (had_video_stream && !capturer_destroyed_->data) {
      capturer_destroyed_loop_.Run();
    }
    host_session_.reset();
    host_connection_.reset();
    client_connection_.reset();
    // Drain WebrtcTransport::ClosePeerConnection() polling and DeleteSoon so
    // PeerConnectionWrapper teardown completes before Execute() returns.
    base::RunLoop().RunUntilIdle();
  }

  void OnWindowStopped(base::TimeTicks stop_ticks,
                       base::TimeDelta drain_delay) {
    effective_end_time_ = stop_ticks;
    if (drain_delay.is_zero() || drain_delay.is_negative()) {
      QuitSequenceLoop();
    } else {
      // Pause capture during drain so post-window frames are not captured and
      // appended to `samples` while already-captured in-flight frames finish
      // encoding, transport, decode, and stats delivery.
      if (video_stream_) {
        video_stream_->Pause(true);
      }
      drain_timer_.Start(FROM_HERE, drain_delay,
                         base::BindOnce(&SessionRunState::QuitSequenceLoop,
                                        window_weak_factory_.GetWeakPtr()));
    }
  }

  void QuitSequenceLoop() {
    sequence_loop_exited_ = true;
    if (sequence_loop_quit_) {
      sequence_loop_quit_.Run();
    }
  }

  void AbortActiveLoop() {
    session_failed_ = true;
    if (active_loop_quit_) {
      active_loop_quit_.Run();
    }
  }

  void MaybeQuitConnectLoop() {
    if (host_connected_ && client_connected_ && on_both_connected_) {
      std::move(on_both_connected_).Run();
    }
  }

  VideoPipelineRunResult BuildResult(base::TimeTicks start_time,
                                     base::TimeTicks effective_end_time) {
    VideoPipelineRunResult result;
    result.session_failed = session_failed_;
    result.last_captured_frame_size = metrics_->last_captured_size();
    result.last_rendered_frame_size =
        video_renderer_.last_rendered_frame_size();
    result.samples = video_renderer_.TakeSamples();
    result.frames_captured = metrics_->captured_count();
    result.total_captured_pixels = metrics_->total_pixels();
    result.updated_captured_pixels = metrics_->updated_pixels();
    result.updated_area_percent =
        result.total_captured_pixels > 0
            ? (result.updated_captured_pixels * 100.0) /
                  result.total_captured_pixels
            : 0.0;

    PopulateSampleMetrics(result);

    result.stream_wall_ms =
        std::max(1.0, (effective_end_time - start_time).InMillisecondsF());
    result.delivered_fps =
        (result.samples.size() * 1000.0) / result.stream_wall_ms;
    result.achieved_bitrate_kbps =
        (static_cast<double>(result.total_encoded_bytes) * 8.0) /
        result.stream_wall_ms;
    return result;
  }

  VideoPipelineRunOptions options_;

  NoOpClipboardStub host_clipboard_stub_;
  NoOpHostStub host_stub_;
  NoOpInputStub host_input_stub_;
  NoOpClientStub client_stub_;
  NoOpClipboardStub client_clipboard_stub_;
  PipelineVideoRenderer video_renderer_;
  RecordingGatedVideoRenderer gated_renderer_{video_renderer_};

  scoped_refptr<CaptureMetricsState> metrics_ =
      base::MakeRefCounted<CaptureMetricsState>();
  scoped_refptr<RecordingWindowTimestampsSource> timestamps_source_ =
      base::MakeRefCounted<RecordingWindowTimestampsSource>();
  scoped_refptr<base::RefCountedData<bool>> capturer_destroyed_ =
      base::MakeRefCounted<base::RefCountedData<bool>>(false);
  base::RunLoop capturer_destroyed_loop_;

  // Ordered so `video_stream_` and `host_session_` are destroyed before
  // `host_connection_` if teardown exits early.
  std::unique_ptr<protocol::WebrtcConnectionToHost> client_connection_;
  std::unique_ptr<protocol::WebrtcConnectionToClient> host_connection_;
  std::unique_ptr<protocol::FakeSession> host_session_;
  std::unique_ptr<protocol::VideoStream> video_stream_;

  bool host_connected_ = false;
  bool client_connected_ = false;
  bool session_failed_ = false;
  bool tearing_down_ = false;
  bool sequence_loop_exited_ = false;
  base::OnceClosure on_both_connected_;
  base::RepeatingClosure active_loop_quit_;
  base::RepeatingClosure sequence_loop_quit_;
  base::OneShotTimer drain_timer_;
  base::TimeTicks effective_end_time_;
  base::WeakPtrFactory<SessionRunState> window_weak_factory_{this};
};

}  // namespace

VideoPipelineRunOptions::VideoPipelineRunOptions() = default;
VideoPipelineRunOptions::VideoPipelineRunOptions(
    const VideoPipelineRunOptions&) = default;
VideoPipelineRunOptions& VideoPipelineRunOptions::operator=(
    const VideoPipelineRunOptions&) = default;
VideoPipelineRunOptions::~VideoPipelineRunOptions() = default;

VideoPipelineRunResult::VideoPipelineRunResult() = default;
VideoPipelineRunResult::VideoPipelineRunResult(
    VideoPipelineRunResult&&) noexcept = default;
VideoPipelineRunResult& VideoPipelineRunResult::operator=(
    VideoPipelineRunResult&&) noexcept = default;
VideoPipelineRunResult::~VideoPipelineRunResult() = default;

VideoPipelineRunner::VideoPipelineRunner() = default;
VideoPipelineRunner::~VideoPipelineRunner() = default;

VideoPipelineRunResult VideoPipelineRunner::Run(
    const VideoPipelineRunOptions& options,
    std::unique_ptr<DesktopCapturer> desktop_capturer,
    TimedWindowCallback on_timed_window_started) {
  CHECK(on_timed_window_started);
  SessionRunState state(options);
  return state.Execute(std::move(desktop_capturer),
                       std::move(on_timed_window_started),
                       /*stop_after_delivered_frames=*/std::nullopt,
                       /*disable_run_loop_timeout=*/true);
}

VideoPipelineRunResult VideoPipelineRunner::RunUntilFramesDelivered(
    const VideoPipelineRunOptions& options,
    std::unique_ptr<DesktopCapturer> desktop_capturer,
    size_t target_delivered_frames) {
  SessionRunState state(options);
  return state.Execute(std::move(desktop_capturer),
                       /*on_timed_window_started=*/{}, target_delivered_frames,
                       /*disable_run_loop_timeout=*/false);
}

}  // namespace remoting::test
