// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/video_pipeline_telemetry.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <optional>
#include <utility>
#include <vector>

#include "base/check.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_region.h"

namespace remoting::test {

namespace {

double ComputePercentileFromSorted(base::span<const double> sorted_values,
                                   double percentile) {
  if (sorted_values.empty()) {
    return 0.0;
  }
  double index = (percentile / 100.0) * (sorted_values.size() - 1);
  size_t lower = static_cast<size_t>(std::floor(index));
  size_t upper = static_cast<size_t>(std::ceil(index));
  double weight = index - lower;
  return std::lerp(sorted_values[lower], sorted_values[upper], weight);
}

int64_t ComputeUpdatedRegionPixels(const webrtc::DesktopRegion& region) {
  int64_t dirty_px = 0;
  for (webrtc::DesktopRegion::Iterator r(region); !r.IsAtEnd(); r.Advance()) {
    dirty_px += int64_t{r.rect().width()} * r.rect().height();
  }
  return dirty_px;
}

std::optional<double> SanitizeDelayToMs(base::TimeDelta delay) {
  if (delay.is_inf() || delay.is_negative()) {
    return std::nullopt;
  }
  return delay.InMillisecondsF();
}

}  // namespace

// TODO(joedow): Share `LatencyStats` and `ComputeLatencyStats()` with
// `remoting/codec/webrtc_video_encoder_benchmark.cc` instead of keeping a
// duplicate copy there.
LatencyStats ComputeLatencyStats(base::span<const double> values) {
  LatencyStats stats;
  stats.count = values.size();
  if (values.empty()) {
    return stats;
  }
  std::vector<double> sorted(values.begin(), values.end());
  std::ranges::sort(sorted);
  stats.total_ms = std::accumulate(sorted.begin(), sorted.end(), 0.0);
  stats.mean_ms = stats.total_ms / stats.count;
  stats.p50_ms = ComputePercentileFromSorted(sorted, 50.0);
  stats.p90_ms = ComputePercentileFromSorted(sorted, 90.0);
  stats.p99_ms = ComputePercentileFromSorted(sorted, 99.0);
  stats.max_ms = sorted.back();
  return stats;
}

// static
VideoPipelineFrameSample VideoPipelineFrameSample::FromFrameStats(
    const protocol::FrameStats& stats) {
  const auto& hs = stats.host_stats;
  const auto& cs = stats.client_stats;

  VideoPipelineFrameSample sample;
  sample.capture_ms = SanitizeDelayToMs(hs.capture_delay);
  sample.capture_overhead_ms = SanitizeDelayToMs(hs.capture_overhead_delay);
  sample.encode_pending_ms = SanitizeDelayToMs(hs.encode_pending_delay);
  sample.encode_ms = SanitizeDelayToMs(hs.encode_delay);
  if (!cs.time_decoded.is_null() && !cs.time_received.is_null()) {
    sample.client_rgb_ms =
        SanitizeDelayToMs(cs.time_decoded - cs.time_received);
  }
  if (!cs.time_rendered.is_null() && !cs.time_decoded.is_null()) {
    sample.client_render_ms =
        SanitizeDelayToMs(cs.time_rendered - cs.time_decoded);
  }
  sample.frame_size_bytes = static_cast<size_t>(std::max(0, hs.frame_size));
  if (hs.frame_quality >= 0) {
    sample.frame_quality = hs.frame_quality;
  }
  if (hs.bandwidth_estimate_kbps > 0) {
    sample.bandwidth_estimate_kbps = hs.bandwidth_estimate_kbps;
  }
  return sample;
}

CaptureMetricsState::CaptureMetricsState() = default;
CaptureMetricsState::~CaptureMetricsState() = default;

void CaptureMetricsState::BeginRecording() {
  captured_count_.store(0, std::memory_order_relaxed);
  total_pixels_.store(0, std::memory_order_relaxed);
  updated_pixels_.store(0, std::memory_order_relaxed);
  last_captured_width_.store(0, std::memory_order_relaxed);
  last_captured_height_.store(0, std::memory_order_relaxed);
  recording_active_.store(true, std::memory_order_release);
}

void CaptureMetricsState::StopRecording() {
  recording_active_.store(false, std::memory_order_relaxed);
}

bool CaptureMetricsState::IsRecording() const {
  return recording_active_.load(std::memory_order_acquire);
}

void CaptureMetricsState::RecordCapturedFrame(
    const webrtc::DesktopFrame& frame) {
  captured_count_.fetch_add(1, std::memory_order_relaxed);
  last_captured_width_.store(frame.size().width(), std::memory_order_relaxed);
  last_captured_height_.store(frame.size().height(), std::memory_order_relaxed);
  total_pixels_.fetch_add(int64_t{frame.size().width()} * frame.size().height(),
                          std::memory_order_relaxed);
  updated_pixels_.fetch_add(ComputeUpdatedRegionPixels(frame.updated_region()),
                            std::memory_order_relaxed);
}

MetricsRecordingDesktopCapturer::MetricsRecordingDesktopCapturer(
    std::unique_ptr<DesktopCapturer> inner,
    scoped_refptr<CaptureMetricsState> metrics)
    : metrics_(std::move(metrics)), inner_(std::move(inner)) {
  CHECK(metrics_);
  CHECK(inner_);
  DETACH_FROM_SEQUENCE(sequence_checker_);
}

MetricsRecordingDesktopCapturer::~MetricsRecordingDesktopCapturer() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void MetricsRecordingDesktopCapturer::Start(Callback* callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(callback);
  callback_ = callback;
  inner_->Start(this);
}

void MetricsRecordingDesktopCapturer::SetSharedMemoryFactory(
    std::unique_ptr<webrtc::SharedMemoryFactory> factory) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  inner_->SetSharedMemoryFactory(std::move(factory));
}

void MetricsRecordingDesktopCapturer::SelectSource(SourceId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  inner_->SelectSource(id);
}

void MetricsRecordingDesktopCapturer::CaptureFrame() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  inner_->CaptureFrame();
}

void MetricsRecordingDesktopCapturer::SetMaxFrameRate(uint32_t max_frame_rate) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  inner_->SetMaxFrameRate(max_frame_rate);
}

void MetricsRecordingDesktopCapturer::Pause(bool pause) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  inner_->Pause(pause);
}

void MetricsRecordingDesktopCapturer::BoostCaptureRate(
    base::TimeDelta capture_interval,
    base::TimeDelta duration) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  inner_->BoostCaptureRate(capture_interval, duration);
}

uint64_t MetricsRecordingDesktopCapturer::GetLastFrameTraceId() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return inner_->GetLastFrameTraceId();
}

void MetricsRecordingDesktopCapturer::OnFrameCaptureStart() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  callback_->OnFrameCaptureStart();
}

void MetricsRecordingDesktopCapturer::OnCaptureResult(
    webrtc::DesktopCapturer::Result result,
    std::unique_ptr<webrtc::DesktopFrame> frame) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (result == webrtc::DesktopCapturer::Result::SUCCESS && frame &&
      metrics_->IsRecording()) {
    metrics_->RecordCapturedFrame(*frame);
  }
  callback_->OnCaptureResult(result, std::move(frame));
}

}  // namespace remoting::test
