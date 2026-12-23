// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_TEST_VIDEO_PIPELINE_TELEMETRY_H_
#define REMOTING_TEST_VIDEO_PIPELINE_TELEMETRY_H_

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "remoting/protocol/desktop_capturer.h"
#include "remoting/protocol/frame_stats.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capturer.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "third_party/webrtc/modules/desktop_capture/shared_memory.h"

namespace remoting::test {

struct LatencyStats {
  size_t count = 0;
  double total_ms = 0.0;
  double mean_ms = 0.0;
  double p50_ms = 0.0;
  double p90_ms = 0.0;
  double p99_ms = 0.0;
  double max_ms = 0.0;
};

// Computes summary statistics and linear-interpolated percentiles over
// `values` (in milliseconds).
LatencyStats ComputeLatencyStats(base::span<const double> values);

struct VideoPipelineFrameSample {
  static VideoPipelineFrameSample FromFrameStats(
      const protocol::FrameStats& stats);

  std::optional<double> capture_ms;
  std::optional<double> capture_overhead_ms;
  std::optional<double> encode_pending_ms;
  std::optional<double> encode_ms;
  std::optional<double> client_rgb_ms;
  std::optional<double> client_render_ms;
  size_t frame_size_bytes = 0;
  std::optional<int> frame_quality;
  std::optional<int> bandwidth_estimate_kbps;
};

// Thread-safe capture counters shared between `MetricsRecordingDesktopCapturer`
// on the capture sequence and a test harness on the main sequence.
class CaptureMetricsState
    : public base::RefCountedThreadSafe<CaptureMetricsState> {
 public:
  CaptureMetricsState();

  // Resets counters and begins a new recording window. When reusing an instance
  // across windows, callers must ensure the capture sequence is idle (no
  // in-flight `RecordCapturedFrame()` calls) before calling `BeginRecording()`.
  void BeginRecording();
  // Stops recording new frames. Callers should stop or flush the capture
  // sequence before reading final counters via the getters below to avoid
  // racing with an in-flight `RecordCapturedFrame()` or observing a torn
  // snapshot across counters.
  void StopRecording();
  bool IsRecording() const;
  void RecordCapturedFrame(const webrtc::DesktopFrame& frame);

  // Relaxed counter getters; call after stopping/flushing the capture sequence
  // to obtain a consistent final snapshot.
  size_t captured_count() const {
    return captured_count_.load(std::memory_order_relaxed);
  }
  int64_t total_pixels() const {
    return total_pixels_.load(std::memory_order_relaxed);
  }
  int64_t updated_pixels() const {
    return updated_pixels_.load(std::memory_order_relaxed);
  }
  webrtc::DesktopSize last_captured_size() const {
    return webrtc::DesktopSize(
        last_captured_width_.load(std::memory_order_relaxed),
        last_captured_height_.load(std::memory_order_relaxed));
  }

 private:
  friend class base::RefCountedThreadSafe<CaptureMetricsState>;
  ~CaptureMetricsState();

  std::atomic<bool> recording_active_{false};
  std::atomic<size_t> captured_count_{0};
  std::atomic<int64_t> total_pixels_{0};
  std::atomic<int64_t> updated_pixels_{0};
  std::atomic<int> last_captured_width_{0};
  std::atomic<int> last_captured_height_{0};
};

// Wraps any `DesktopCapturer` to count captured frames and updated-region area
// during the active recording window without altering production scheduling.
// May be constructed on any sequence; all subsequent method calls, `inner_`
// callbacks, and destruction must run on a single capture sequence.
class MetricsRecordingDesktopCapturer
    : public DesktopCapturer,
      public webrtc::DesktopCapturer::Callback {
 public:
  MetricsRecordingDesktopCapturer(std::unique_ptr<DesktopCapturer> inner,
                                  scoped_refptr<CaptureMetricsState> metrics);
  MetricsRecordingDesktopCapturer(const MetricsRecordingDesktopCapturer&) =
      delete;
  MetricsRecordingDesktopCapturer& operator=(
      const MetricsRecordingDesktopCapturer&) = delete;
  ~MetricsRecordingDesktopCapturer() override;

  // DesktopCapturer implementation.
  void Start(Callback* callback) override;
  void SetSharedMemoryFactory(
      std::unique_ptr<webrtc::SharedMemoryFactory> factory) override;
  void SelectSource(SourceId id) override;
  void CaptureFrame() override;
  void SetMaxFrameRate(uint32_t max_frame_rate) override;
  void Pause(bool pause) override;
  void BoostCaptureRate(base::TimeDelta capture_interval,
                        base::TimeDelta duration) override;
  uint64_t GetLastFrameTraceId() const override;

 private:
  // webrtc::DesktopCapturer::Callback implementation.
  void OnFrameCaptureStart() override;
  void OnCaptureResult(webrtc::DesktopCapturer::Result result,
                       std::unique_ptr<webrtc::DesktopFrame> frame) override;

  scoped_refptr<CaptureMetricsState> metrics_;
  SEQUENCE_CHECKER(sequence_checker_);
  raw_ptr<Callback> callback_ GUARDED_BY_CONTEXT(sequence_checker_) = nullptr;
  // Declared last so `inner_` is destroyed before the other members while it
  // still holds `this` as its `Callback*`.
  std::unique_ptr<DesktopCapturer> inner_ GUARDED_BY_CONTEXT(sequence_checker_);
};

}  // namespace remoting::test

#endif  // REMOTING_TEST_VIDEO_PIPELINE_TELEMETRY_H_
