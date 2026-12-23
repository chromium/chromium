// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/video_pipeline_telemetry.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "remoting/protocol/desktop_capturer.h"
#include "remoting/protocol/frame_stats.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/api/video/video_common.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_region.h"
#include "third_party/webrtc/modules/desktop_capture/shared_memory.h"

namespace remoting::test {

namespace {

class DummySharedMemoryFactory : public webrtc::SharedMemoryFactory {
 public:
  std::unique_ptr<webrtc::SharedMemory> CreateSharedMemory(
      size_t /*size*/) override {
    return nullptr;
  }
};

class StubDesktopCapturer : public DesktopCapturer {
 public:
  StubDesktopCapturer(webrtc::DesktopSize size, webrtc::DesktopRect dirty_rect)
      : size_(size), dirty_region_(dirty_rect) {}
  StubDesktopCapturer(webrtc::DesktopSize size,
                      const webrtc::DesktopRegion& dirty_region)
      : size_(size), dirty_region_(dirty_region) {}
  ~StubDesktopCapturer() override = default;

  void Start(Callback* callback) override { callback_ = callback; }

  void SetSharedMemoryFactory(
      std::unique_ptr<webrtc::SharedMemoryFactory> factory) override {
    shared_memory_factory_ = std::move(factory);
  }

  void SelectSource(SourceId id) override { selected_source_ = id; }

  void CaptureFrame() override {
    callback_->OnFrameCaptureStart();
    std::unique_ptr<webrtc::DesktopFrame> frame;
    if (!next_frame_null_) {
      frame = std::make_unique<webrtc::BasicDesktopFrame>(size_,
                                                          webrtc::FOURCC_ARGB);
      *frame->mutable_updated_region() = dirty_region_;
    }
    callback_->OnCaptureResult(next_result_, std::move(frame));
  }

  void SetMaxFrameRate(uint32_t max_frame_rate) override {
    max_frame_rate_ = max_frame_rate;
  }

  void Pause(bool pause) override { paused_ = pause; }

  void BoostCaptureRate(base::TimeDelta capture_interval,
                        base::TimeDelta duration) override {
    boost_capture_interval_ = capture_interval;
    boost_duration_ = duration;
  }

  uint64_t GetLastFrameTraceId() const override { return last_frame_trace_id_; }

  void set_next_result(webrtc::DesktopCapturer::Result result) {
    next_result_ = result;
  }
  void set_next_frame_null(bool is_null) { next_frame_null_ = is_null; }
  void set_last_frame_trace_id(uint64_t trace_id) {
    last_frame_trace_id_ = trace_id;
  }

  const webrtc::SharedMemoryFactory* shared_memory_factory() const {
    return shared_memory_factory_.get();
  }
  std::optional<SourceId> selected_source() const { return selected_source_; }
  std::optional<uint32_t> max_frame_rate() const { return max_frame_rate_; }
  std::optional<bool> paused() const { return paused_; }
  base::TimeDelta boost_capture_interval() const {
    return boost_capture_interval_;
  }
  base::TimeDelta boost_duration() const { return boost_duration_; }

 private:
  webrtc::DesktopSize size_;
  webrtc::DesktopRegion dirty_region_;
  raw_ptr<Callback> callback_ = nullptr;
  webrtc::DesktopCapturer::Result next_result_ =
      webrtc::DesktopCapturer::Result::SUCCESS;
  bool next_frame_null_ = false;
  std::unique_ptr<webrtc::SharedMemoryFactory> shared_memory_factory_;
  std::optional<SourceId> selected_source_;
  std::optional<uint32_t> max_frame_rate_;
  std::optional<bool> paused_;
  base::TimeDelta boost_capture_interval_;
  base::TimeDelta boost_duration_;
  uint64_t last_frame_trace_id_ = 0;
};

class CountingCapturerCallback : public webrtc::DesktopCapturer::Callback {
 public:
  void OnFrameCaptureStart() override { capture_start_count_++; }

  void OnCaptureResult(webrtc::DesktopCapturer::Result result,
                       std::unique_ptr<webrtc::DesktopFrame> frame) override {
    total_callbacks_++;
    last_result_ = result;
    last_frame_was_null_ = (frame == nullptr);
    if (result == webrtc::DesktopCapturer::Result::SUCCESS && frame) {
      delivered_count_++;
    }
  }

  int capture_start_count() const { return capture_start_count_; }
  int total_callbacks() const { return total_callbacks_; }
  int delivered_count() const { return delivered_count_; }
  webrtc::DesktopCapturer::Result last_result() const { return last_result_; }
  bool last_frame_was_null() const { return last_frame_was_null_; }

 private:
  int capture_start_count_ = 0;
  int total_callbacks_ = 0;
  int delivered_count_ = 0;
  webrtc::DesktopCapturer::Result last_result_ =
      webrtc::DesktopCapturer::Result::ERROR_PERMANENT;
  bool last_frame_was_null_ = true;
};

}  // namespace

TEST(LatencyStatsTest, EmptyValues) {
  const LatencyStats stats = ComputeLatencyStats({});
  EXPECT_EQ(stats.count, 0u);
  EXPECT_DOUBLE_EQ(stats.total_ms, 0.0);
  EXPECT_DOUBLE_EQ(stats.mean_ms, 0.0);
  EXPECT_DOUBLE_EQ(stats.p50_ms, 0.0);
  EXPECT_DOUBLE_EQ(stats.p90_ms, 0.0);
  EXPECT_DOUBLE_EQ(stats.p99_ms, 0.0);
  EXPECT_DOUBLE_EQ(stats.max_ms, 0.0);
}

TEST(LatencyStatsTest, SingleValue) {
  static constexpr std::array<double, 1> kSamples = {42.5};
  const LatencyStats stats = ComputeLatencyStats(kSamples);
  EXPECT_EQ(stats.count, 1u);
  EXPECT_DOUBLE_EQ(stats.total_ms, 42.5);
  EXPECT_DOUBLE_EQ(stats.mean_ms, 42.5);
  EXPECT_DOUBLE_EQ(stats.p50_ms, 42.5);
  EXPECT_DOUBLE_EQ(stats.p90_ms, 42.5);
  EXPECT_DOUBLE_EQ(stats.p99_ms, 42.5);
  EXPECT_DOUBLE_EQ(stats.max_ms, 42.5);
}

TEST(LatencyStatsTest, PercentilesAndMean) {
  static constexpr std::array<double, 5> kSamples = {50.0, 10.0, 40.0, 20.0,
                                                     30.0};
  const LatencyStats stats = ComputeLatencyStats(kSamples);
  EXPECT_EQ(stats.count, 5u);
  EXPECT_DOUBLE_EQ(stats.total_ms, 150.0);
  EXPECT_DOUBLE_EQ(stats.mean_ms, 30.0);
  EXPECT_DOUBLE_EQ(stats.p50_ms, 30.0);
  EXPECT_DOUBLE_EQ(stats.p90_ms, 46.0);
  EXPECT_DOUBLE_EQ(stats.p99_ms, 49.6);
  EXPECT_DOUBLE_EQ(stats.max_ms, 50.0);
}

TEST(VideoPipelineFrameSampleTest, ConvertsHostAndClientFrameStats) {
  const base::TimeTicks base_time =
      base::TimeTicks() + base::Milliseconds(1000);
  protocol::FrameStats stats;
  stats.host_stats.capture_delay = base::Milliseconds(2);
  stats.host_stats.capture_overhead_delay = base::TimeDelta::Max();
  stats.host_stats.encode_pending_delay = base::Milliseconds(1);
  stats.host_stats.encode_delay = base::Milliseconds(4);
  stats.host_stats.frame_size = 2048;
  stats.host_stats.frame_quality = 75;
  stats.host_stats.bandwidth_estimate_kbps = 15000;
  stats.client_stats.time_received = base_time;
  stats.client_stats.time_decoded = base_time + base::Milliseconds(3);
  stats.client_stats.time_rendered = base_time + base::Milliseconds(5);

  const VideoPipelineFrameSample sample =
      VideoPipelineFrameSample::FromFrameStats(stats);
  ASSERT_TRUE(sample.capture_ms.has_value());
  EXPECT_DOUBLE_EQ(*sample.capture_ms, 2.0);
  EXPECT_EQ(sample.capture_overhead_ms, std::nullopt);
  ASSERT_TRUE(sample.encode_pending_ms.has_value());
  EXPECT_DOUBLE_EQ(*sample.encode_pending_ms, 1.0);
  ASSERT_TRUE(sample.encode_ms.has_value());
  EXPECT_DOUBLE_EQ(*sample.encode_ms, 4.0);
  ASSERT_TRUE(sample.client_rgb_ms.has_value());
  EXPECT_DOUBLE_EQ(*sample.client_rgb_ms, 3.0);
  ASSERT_TRUE(sample.client_render_ms.has_value());
  EXPECT_DOUBLE_EQ(*sample.client_render_ms, 2.0);
  EXPECT_EQ(sample.frame_size_bytes, 2048u);
  EXPECT_EQ(sample.frame_quality, 75);
  EXPECT_EQ(sample.bandwidth_estimate_kbps, 15000);
}

TEST(VideoPipelineFrameSampleTest, HandlesUnknownNegativeAndOutOfOrderValues) {
  const base::TimeTicks base_time =
      base::TimeTicks() + base::Milliseconds(1000);

  // Default-constructed FrameStats has TimeDelta::Max() host delays and null
  // client timestamps.
  protocol::FrameStats unknown_stats;
  unknown_stats.host_stats.capture_delay = base::Milliseconds(-5);
  unknown_stats.host_stats.frame_size = -128;
  const VideoPipelineFrameSample unknown_sample =
      VideoPipelineFrameSample::FromFrameStats(unknown_stats);
  EXPECT_EQ(unknown_sample.capture_ms, std::nullopt);
  EXPECT_EQ(unknown_sample.capture_overhead_ms, std::nullopt);
  EXPECT_EQ(unknown_sample.encode_pending_ms, std::nullopt);
  EXPECT_EQ(unknown_sample.encode_ms, std::nullopt);
  EXPECT_EQ(unknown_sample.client_rgb_ms, std::nullopt);
  EXPECT_EQ(unknown_sample.client_render_ms, std::nullopt);
  EXPECT_EQ(unknown_sample.frame_size_bytes, 0u);
  EXPECT_EQ(unknown_sample.frame_quality, std::nullopt);
  EXPECT_EQ(unknown_sample.bandwidth_estimate_kbps, std::nullopt);

  // Out-of-order client timestamps produce negative deltas and map to nullopt.
  // Zero frame_quality is valid (quantizer == 63), while 0 kbps BWE is treated
  // as absent because WebrtcVideoEncoderWrapper requires non-zero bitrates.
  protocol::FrameStats inverted_client_stats;
  inverted_client_stats.host_stats.frame_quality = 0;
  inverted_client_stats.host_stats.bandwidth_estimate_kbps = 0;
  inverted_client_stats.client_stats.time_received =
      base_time + base::Milliseconds(10);
  inverted_client_stats.client_stats.time_decoded =
      base_time + base::Milliseconds(4);
  inverted_client_stats.client_stats.time_rendered = base_time;
  const VideoPipelineFrameSample inverted_sample =
      VideoPipelineFrameSample::FromFrameStats(inverted_client_stats);
  EXPECT_EQ(inverted_sample.client_rgb_ms, std::nullopt);
  EXPECT_EQ(inverted_sample.client_render_ms, std::nullopt);
  EXPECT_EQ(inverted_sample.frame_quality, 0);
  EXPECT_EQ(inverted_sample.bandwidth_estimate_kbps, std::nullopt);
}

TEST(MetricsRecordingDesktopCapturerTest, RecordsOnlyWhileActiveAndResets) {
  auto metrics = base::MakeRefCounted<CaptureMetricsState>();
  CountingCapturerCallback callback;
  auto inner = std::make_unique<StubDesktopCapturer>(
      webrtc::DesktopSize(100, 80),
      webrtc::DesktopRect::MakeXYWH(10, 10, 40, 30));
  MetricsRecordingDesktopCapturer capturer(std::move(inner), metrics);
  capturer.Start(&callback);

  // Warm-up frame before `BeginRecording()` is forwarded to `callback` without
  // incrementing `metrics`.
  capturer.CaptureFrame();
  EXPECT_EQ(callback.delivered_count(), 1);
  EXPECT_EQ(metrics->captured_count(), 0u);

  metrics->BeginRecording();
  capturer.CaptureFrame();
  EXPECT_EQ(callback.delivered_count(), 2);
  EXPECT_EQ(metrics->captured_count(), 1u);
  EXPECT_EQ(metrics->total_pixels(), 8000);
  EXPECT_EQ(metrics->updated_pixels(), 1200);
  EXPECT_TRUE(
      metrics->last_captured_size().equals(webrtc::DesktopSize(100, 80)));

  metrics->StopRecording();
  capturer.CaptureFrame();
  EXPECT_EQ(callback.delivered_count(), 3);
  EXPECT_EQ(metrics->captured_count(), 1u);

  // A subsequent recording window resets the counters instead of accumulating.
  metrics->BeginRecording();
  EXPECT_EQ(metrics->captured_count(), 0u);
  EXPECT_EQ(metrics->total_pixels(), 0);
  EXPECT_EQ(metrics->updated_pixels(), 0);
  EXPECT_TRUE(metrics->last_captured_size().is_empty());
  capturer.CaptureFrame();
  EXPECT_EQ(metrics->captured_count(), 1u);
}

TEST(MetricsRecordingDesktopCapturerTest,
     ForwardsWithoutCountingOnErrorOrNullFrame) {
  auto metrics = base::MakeRefCounted<CaptureMetricsState>();
  CountingCapturerCallback callback;
  auto inner = std::make_unique<StubDesktopCapturer>(
      webrtc::DesktopSize(64, 64), webrtc::DesktopRect::MakeXYWH(0, 0, 16, 16));
  StubDesktopCapturer* raw_inner = inner.get();
  MetricsRecordingDesktopCapturer capturer(std::move(inner), metrics);
  capturer.Start(&callback);
  metrics->BeginRecording();

  // Non-SUCCESS result with a frame must be forwarded without counting.
  raw_inner->set_next_result(webrtc::DesktopCapturer::Result::ERROR_TEMPORARY);
  raw_inner->set_next_frame_null(false);
  capturer.CaptureFrame();
  EXPECT_EQ(callback.total_callbacks(), 1);
  EXPECT_EQ(callback.last_result(),
            webrtc::DesktopCapturer::Result::ERROR_TEMPORARY);
  EXPECT_FALSE(callback.last_frame_was_null());
  EXPECT_EQ(metrics->captured_count(), 0u);
  EXPECT_EQ(metrics->total_pixels(), 0);
  EXPECT_EQ(metrics->updated_pixels(), 0);

  // SUCCESS result with a null frame must also be forwarded without counting.
  raw_inner->set_next_result(webrtc::DesktopCapturer::Result::SUCCESS);
  raw_inner->set_next_frame_null(true);
  capturer.CaptureFrame();
  EXPECT_EQ(callback.total_callbacks(), 2);
  EXPECT_EQ(callback.last_result(), webrtc::DesktopCapturer::Result::SUCCESS);
  EXPECT_TRUE(callback.last_frame_was_null());
  EXPECT_EQ(metrics->captured_count(), 0u);
  EXPECT_EQ(metrics->total_pixels(), 0);
  EXPECT_EQ(metrics->updated_pixels(), 0);
}

TEST(MetricsRecordingDesktopCapturerTest, ForwardsControlCallsAndCaptureStart) {
  auto metrics = base::MakeRefCounted<CaptureMetricsState>();
  CountingCapturerCallback callback;
  auto inner = std::make_unique<StubDesktopCapturer>(
      webrtc::DesktopSize(32, 32), webrtc::DesktopRect::MakeXYWH(0, 0, 8, 8));
  StubDesktopCapturer* raw_inner = inner.get();
  MetricsRecordingDesktopCapturer capturer(std::move(inner), metrics);
  capturer.Start(&callback);

  auto factory = std::make_unique<DummySharedMemoryFactory>();
  const webrtc::SharedMemoryFactory* raw_factory = factory.get();
  capturer.SetSharedMemoryFactory(std::move(factory));
  EXPECT_EQ(raw_inner->shared_memory_factory(), raw_factory);

  capturer.SelectSource(42);
  EXPECT_EQ(raw_inner->selected_source(), 42);

  capturer.SetMaxFrameRate(60u);
  EXPECT_EQ(raw_inner->max_frame_rate(), 60u);

  capturer.Pause(true);
  EXPECT_EQ(raw_inner->paused(), true);
  capturer.Pause(false);
  EXPECT_EQ(raw_inner->paused(), false);

  capturer.BoostCaptureRate(base::Milliseconds(8), base::Milliseconds(250));
  EXPECT_EQ(raw_inner->boost_capture_interval(), base::Milliseconds(8));
  EXPECT_EQ(raw_inner->boost_duration(), base::Milliseconds(250));

  constexpr uint64_t kTraceId = 0x123456789ABCDEF0ULL;
  raw_inner->set_last_frame_trace_id(kTraceId);
  EXPECT_EQ(capturer.GetLastFrameTraceId(), kTraceId);

  capturer.CaptureFrame();
  EXPECT_EQ(callback.capture_start_count(), 1);
}

TEST(MetricsRecordingDesktopCapturerTest, AccumulatesMultiRectUpdatedRegion) {
  auto metrics = base::MakeRefCounted<CaptureMetricsState>();
  CountingCapturerCallback callback;
  webrtc::DesktopRegion region;
  region.AddRect(webrtc::DesktopRect::MakeXYWH(0, 0, 20, 10));
  region.AddRect(webrtc::DesktopRect::MakeXYWH(50, 40, 30, 20));
  auto inner = std::make_unique<StubDesktopCapturer>(
      webrtc::DesktopSize(100, 80), region);
  MetricsRecordingDesktopCapturer capturer(std::move(inner), metrics);
  capturer.Start(&callback);

  metrics->BeginRecording();
  capturer.CaptureFrame();
  EXPECT_EQ(metrics->captured_count(), 1u);
  EXPECT_EQ(metrics->total_pixels(), 8000);
  EXPECT_EQ(metrics->updated_pixels(), 800);
}

}  // namespace remoting::test
