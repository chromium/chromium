// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_TEST_VIDEO_PIPELINE_BENCHMARK_HELPERS_H_
#define REMOTING_TEST_VIDEO_PIPELINE_BENCHMARK_HELPERS_H_

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/containers/span.h"
#include "base/time/time.h"
#include "base/values.h"
#include "remoting/test/synthetic_video_capturer.h"
#include "remoting/test/video_benchmark_config.h"
#include "remoting/test/video_pipeline_runner.h"
#include "third_party/webrtc/api/video_codecs/sdp_video_format.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_capture_types.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "third_party/webrtc/modules/desktop_capture/shared_desktop_frame.h"

namespace remoting::test {

struct PipelineBenchmarkSettings {
  PipelineBenchmarkSettings();
  PipelineBenchmarkSettings(const PipelineBenchmarkSettings&);
  PipelineBenchmarkSettings& operator=(const PipelineBenchmarkSettings&);
  PipelineBenchmarkSettings(PipelineBenchmarkSettings&&);
  PipelineBenchmarkSettings& operator=(PipelineBenchmarkSettings&&);
  ~PipelineBenchmarkSettings();

  VideoBenchmarkConfig common;
  VideoPipelineClientMode client_mode = VideoPipelineClientMode::kTransportOnly;
};

std::string_view ClientModeToString(VideoPipelineClientMode mode);

// Parses "transport-only" or "full" (case-insensitive) into `out_mode`. Leaves
// `out_mode` unchanged and returns `false` on unrecognized values.
bool ParseClientMode(std::string_view str, VideoPipelineClientMode& out_mode);

webrtc::SdpVideoFormat GetSdpVideoFormat(
    const VideoBenchmarkEncoderConfig& config);

VideoPipelineRunOptions BuildPipelineRunOptions(
    const PipelineBenchmarkSettings& settings,
    const VideoBenchmarkEncoderConfig& encoder_config,
    webrtc::ScreenId screen_id,
    size_t reserve_samples);

// Validates that `loaded_count` satisfies `config.frames`. Always fails if
// `loaded_count == 0`. When `config.frame_dir` is empty (generated scenarios),
// fails if fewer than `config.frames` were generated; when `--frame-dir` is
// used, logs a warning and accepts partial loads.
bool ValidateLoadedFrameCount(const VideoBenchmarkConfig& config,
                              std::string_view scenario,
                              const webrtc::DesktopSize& size,
                              size_t loaded_count);

// Returns 0 iff at least one benchmark run produced results and none failed.
int ComputeBenchmarkExitCode(bool had_failure, bool has_results);

// Builds the JSON result object for a completed pipeline run without printing
// to stdout. Returns `std::nullopt` (and logs an error) if
// `result.session_failed` is true.
std::optional<base::DictValue> BuildPipelineResultDict(
    const PipelineBenchmarkSettings& settings,
    const VideoBenchmarkEncoderConfig& encoder_config,
    std::string_view capturer_name,
    std::string_view scenario,
    const webrtc::DesktopSize& size,
    const VideoPipelineRunResult& result);

// Prints a human-readable summary and returns the JSON result object via
// `BuildPipelineResultDict`. Returns `std::nullopt` on `result.session_failed`.
std::optional<base::DictValue> SummarizeAndPrintPipelineResult(
    const PipelineBenchmarkSettings& settings,
    const VideoBenchmarkEncoderConfig& encoder_config,
    std::string_view capturer_name,
    std::string_view scenario,
    const webrtc::DesktopSize& size,
    const VideoPipelineRunResult& result);

// Runs a synthetic end-to-end pipeline benchmark against `preloaded_frames`.
// Returns `std::nullopt` if `preloaded_frames` is empty or the session fails.
std::optional<base::DictValue> RunSyntheticPipelineBenchmark(
    const PipelineBenchmarkSettings& settings,
    const VideoBenchmarkEncoderConfig& encoder_config,
    std::string_view scenario,
    const webrtc::DesktopSize& size,
    base::span<const std::unique_ptr<webrtc::SharedDesktopFrame>>
        preloaded_frames,
    base::TimeDelta drain_delay =
        SyntheticCaptureController::kDefaultPostSequenceDrainDelay);

}  // namespace remoting::test

#endif  // REMOTING_TEST_VIDEO_PIPELINE_BENCHMARK_HELPERS_H_
