// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/video_pipeline_benchmark_helpers.h"

#include <algorithm>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/values.h"
#include "remoting/base/session_options.h"
#include "remoting/protocol/desktop_capturer_wrapper.h"
#include "remoting/test/synthetic_video_capturer.h"
#include "remoting/test/video_pipeline_telemetry.h"

namespace remoting::test {

namespace {

base::DictValue LatencyStatsToDict(const LatencyStats& stats) {
  base::DictValue dict;
  dict.Set("count", base::saturated_cast<int>(stats.count));
  dict.Set("total_ms", stats.total_ms);
  dict.Set("mean_ms", stats.mean_ms);
  dict.Set("p50_ms", stats.p50_ms);
  dict.Set("p90_ms", stats.p90_ms);
  dict.Set("p99_ms", stats.p99_ms);
  dict.Set("max_ms", stats.max_ms);
  return dict;
}

void PrintPipelineResult(const PipelineBenchmarkSettings& settings,
                         const VideoBenchmarkEncoderConfig& encoder_config,
                         std::string_view capturer_name,
                         std::string_view scenario,
                         const webrtc::DesktopSize& size,
                         const VideoPipelineRunResult& result) {
  std::cout
      << "==================================================\n"
      << base::StringPrintf(
             "PIPELINE RESULTS: %s (%s, capturer=%.*s, %dx%d, %.*s, "
             "target %.2f FPS, client=%s)\n",
             encoder_config.name.c_str(),
             std::string(VideoBenchmarkCodecToString(encoder_config.codec))
                 .c_str(),
             static_cast<int>(capturer_name.size()), capturer_name.data(),
             size.width(), size.height(), static_cast<int>(scenario.size()),
             scenario.data(), settings.common.fps,
             std::string(ClientModeToString(settings.client_mode)).c_str())
      << "--------------------------------------------------\n"
      << base::StringPrintf(
             "Frames captured -> delivered: %zu -> %zu (updated area: "
             "%.2f%%)\n",
             result.frames_captured, result.samples.size(),
             result.updated_area_percent)
      << base::StringPrintf(
             "Stream Duration / FPS:        %.2f ms (%.2f delivered "
             "FPS)\n",
             result.stream_wall_ms, result.delivered_fps);
  if (capturer_name == "synthetic") {
    std::cout << "Capture Latency:              N/A (synthetic replay)\n";
  } else {
    std::cout << base::StringPrintf(
        "Capture Latency:              mean=%.2f ms | p90=%.2f ms | "
        "max=%.2f ms\n",
        result.capture_latency.mean_ms, result.capture_latency.p90_ms,
        result.capture_latency.max_ms);
  }
  std::cout << base::StringPrintf(
                   "Capture Overhead (IPC/Post):  mean=%.2f ms | p90=%.2f ms "
                   "| max=%.2f ms\n",
                   result.capture_overhead_latency.mean_ms,
                   result.capture_overhead_latency.p90_ms,
                   result.capture_overhead_latency.max_ms)
            << base::StringPrintf(
                   "Encode Queue Pending:         mean=%.2f ms | p90=%.2f ms "
                   "| max=%.2f ms\n",
                   result.encode_pending_latency.mean_ms,
                   result.encode_pending_latency.p90_ms,
                   result.encode_pending_latency.max_ms)
            << base::StringPrintf(
                   "Encode Latency:               mean=%.2f ms | p50=%.2f ms "
                   "| p90=%.2f ms | p99=%.2f ms | max=%.2f ms\n",
                   result.encode_latency.mean_ms, result.encode_latency.p50_ms,
                   result.encode_latency.p90_ms, result.encode_latency.p99_ms,
                   result.encode_latency.max_ms)
            << base::StringPrintf(
                   "Host Pipeline Total:          mean=%.2f ms | p50=%.2f ms "
                   "| p90=%.2f ms | p99=%.2f ms | max=%.2f ms\n",
                   result.host_pipeline_latency.mean_ms,
                   result.host_pipeline_latency.p50_ms,
                   result.host_pipeline_latency.p90_ms,
                   result.host_pipeline_latency.p99_ms,
                   result.host_pipeline_latency.max_ms);
  if (settings.client_mode == VideoPipelineClientMode::kFullDecodeAndRender) {
    std::cout << base::StringPrintf(
                     "Client YUV->RGB Latency:      mean=%.2f ms | p50=%.2f ms "
                     "| p90=%.2f ms | max=%.2f ms\n",
                     result.client_yuv_to_rgb_latency.mean_ms,
                     result.client_yuv_to_rgb_latency.p50_ms,
                     result.client_yuv_to_rgb_latency.p90_ms,
                     result.client_yuv_to_rgb_latency.max_ms)
              << base::StringPrintf(
                     "Client Render Latency:        mean=%.2f ms | p50=%.2f ms "
                     "| p90=%.2f ms | max=%.2f ms\n",
                     result.client_render_latency.mean_ms,
                     result.client_render_latency.p50_ms,
                     result.client_render_latency.p90_ms,
                     result.client_render_latency.max_ms);
  }
  std::cout << base::StringPrintf(
                   "Transmitted Bitrate:          %.2f kbps (WebRTC BWE: %d "
                   "kbps, total %.2f KiB, max frame %zu B, quality %.2f/100)\n",
                   result.achieved_bitrate_kbps, result.webrtc_bwe_kbps,
                   static_cast<double>(result.total_encoded_bytes) / 1024.0,
                   result.max_frame_bytes, result.mean_frame_quality)
            << "==================================================\n"
            << std::flush;
}

}  // namespace

PipelineBenchmarkSettings::PipelineBenchmarkSettings() = default;
PipelineBenchmarkSettings::PipelineBenchmarkSettings(
    const PipelineBenchmarkSettings&) = default;
PipelineBenchmarkSettings& PipelineBenchmarkSettings::operator=(
    const PipelineBenchmarkSettings&) = default;
PipelineBenchmarkSettings::PipelineBenchmarkSettings(
    PipelineBenchmarkSettings&&) = default;
PipelineBenchmarkSettings& PipelineBenchmarkSettings::operator=(
    PipelineBenchmarkSettings&&) = default;
PipelineBenchmarkSettings::~PipelineBenchmarkSettings() = default;

std::string_view ClientModeToString(VideoPipelineClientMode mode) {
  switch (mode) {
    case VideoPipelineClientMode::kTransportOnly:
      return "transport-only";
    case VideoPipelineClientMode::kFullDecodeAndRender:
      return "full";
  }
}

bool ParseClientMode(std::string_view str, VideoPipelineClientMode& out_mode) {
  const std::string lower = base::ToLowerASCII(str);
  if (lower == "transport-only") {
    out_mode = VideoPipelineClientMode::kTransportOnly;
    return true;
  }
  if (lower == "full") {
    out_mode = VideoPipelineClientMode::kFullDecodeAndRender;
    return true;
  }
  LOG(ERROR) << "Invalid client_mode '" << str
             << "'. Expected 'transport-only' or 'full'.";
  return false;
}

webrtc::SdpVideoFormat GetSdpVideoFormat(
    const VideoBenchmarkEncoderConfig& config) {
  switch (config.codec) {
    case VideoBenchmarkCodec::kVp8:
      return webrtc::SdpVideoFormat::VP8();
    case VideoBenchmarkCodec::kVp9:
      return config.profile == VideoBenchmarkProfile::k1
                 ? webrtc::SdpVideoFormat::VP9Profile1()
                 : webrtc::SdpVideoFormat::VP9Profile0();
    case VideoBenchmarkCodec::kAv1:
      return config.profile == VideoBenchmarkProfile::k1
                 ? webrtc::SdpVideoFormat::AV1Profile1()
                 : webrtc::SdpVideoFormat::AV1Profile0();
  }
}

VideoPipelineRunOptions BuildPipelineRunOptions(
    const PipelineBenchmarkSettings& settings,
    const VideoBenchmarkEncoderConfig& encoder_config,
    webrtc::ScreenId screen_id,
    size_t reserve_samples) {
  VideoPipelineRunOptions options;
  if (encoder_config.codec == VideoBenchmarkCodec::kVp9) {
    options.session_options.vp9_encoder_speed = encoder_config.encoder_speed;
  } else if (encoder_config.codec == VideoBenchmarkCodec::kAv1) {
    options.session_options.av1_encoder_speed = encoder_config.encoder_speed;
    options.session_options.av1_active_map = encoder_config.use_active_map;
  }
  options.preferred_video_format = GetSdpVideoFormat(encoder_config);
  options.client_mode = settings.client_mode;
  options.screen_id = screen_id;
  options.target_fps = std::max(1, base::ClampRound<int>(settings.common.fps));
  options.bitrate_kbps = encoder_config.bitrate_kbps;
  options.reserve_samples = reserve_samples;
  return options;
}

bool ValidateLoadedFrameCount(const VideoBenchmarkConfig& config,
                              std::string_view scenario,
                              const webrtc::DesktopSize& size,
                              size_t loaded_count) {
  if (loaded_count == 0u) {
    LOG(ERROR) << "No frames loaded for scenario '" << scenario << "' at "
               << size.width() << "x" << size.height() << ".";
    return false;
  }
  if (loaded_count < static_cast<size_t>(config.frames)) {
    if (config.frame_dir.empty()) {
      LOG(ERROR) << "Expected " << config.frames << " frames for scenario '"
                 << scenario << "' at " << size.width() << "x" << size.height()
                 << ", but only generated " << loaded_count << ".";
      return false;
    }
    LOG(WARNING) << "Requested " << config.frames << " frames from '"
                 << config.frame_dir << "', but only loaded " << loaded_count
                 << "; continuing with available frames.";
  }
  return true;
}

int ComputeBenchmarkExitCode(bool had_failure, bool has_results) {
  return (!had_failure && has_results) ? 0 : 1;
}

std::optional<base::DictValue> BuildPipelineResultDict(
    const PipelineBenchmarkSettings& settings,
    const VideoBenchmarkEncoderConfig& encoder_config,
    std::string_view capturer_name,
    std::string_view scenario,
    const webrtc::DesktopSize& size,
    const VideoPipelineRunResult& result) {
  if (result.session_failed) {
    LOG(ERROR) << "Pipeline benchmark session failed for encoder '"
               << encoder_config.name << "' (capturer=" << capturer_name
               << ", scenario=" << scenario << ", " << size.width() << "x"
               << size.height() << ").";
    return std::nullopt;
  }

  base::DictValue out;
  out.Set("encoder_name", encoder_config.name);
  out.Set("codec", VideoBenchmarkCodecToString(encoder_config.codec));
  if (encoder_config.codec != VideoBenchmarkCodec::kVp8) {
    out.Set("profile",
            encoder_config.profile == VideoBenchmarkProfile::k1 ? 1 : 0);
    out.Set("encoder_speed", encoder_config.encoder_speed);
  }
  if (encoder_config.codec == VideoBenchmarkCodec::kAv1) {
    out.Set("use_active_map", encoder_config.use_active_map);
  }
  if (encoder_config.bitrate_kbps > 0) {
    out.Set("target_bitrate_kbps", encoder_config.bitrate_kbps);
  }
  out.Set("capturer", capturer_name);
  out.Set("client_mode", ClientModeToString(settings.client_mode));
  out.Set("scenario", scenario);
  out.Set("width", size.width());
  out.Set("height", size.height());
  out.Set("target_fps", settings.common.fps);
  out.Set("frames_captured", base::saturated_cast<int>(result.frames_captured));
  out.Set("frames_delivered", base::saturated_cast<int>(result.samples.size()));
  out.Set("updated_area_percent", result.updated_area_percent);
  out.Set("stream_wall_ms", result.stream_wall_ms);
  out.Set("delivered_fps", result.delivered_fps);
  out.Set("achieved_bitrate_kbps", result.achieved_bitrate_kbps);
  out.Set("webrtc_bwe_kbps", result.webrtc_bwe_kbps);
  out.Set("total_encoded_bytes",
          static_cast<double>(result.total_encoded_bytes));
  out.Set("max_frame_bytes", static_cast<double>(result.max_frame_bytes));
  out.Set("mean_frame_quality", result.mean_frame_quality);
  if (capturer_name != "synthetic") {
    out.Set("capture_latency", LatencyStatsToDict(result.capture_latency));
  }
  out.Set("capture_overhead_latency",
          LatencyStatsToDict(result.capture_overhead_latency));
  out.Set("encode_pending_latency",
          LatencyStatsToDict(result.encode_pending_latency));
  out.Set("encode_latency", LatencyStatsToDict(result.encode_latency));
  out.Set("host_pipeline_latency",
          LatencyStatsToDict(result.host_pipeline_latency));
  if (settings.client_mode == VideoPipelineClientMode::kFullDecodeAndRender) {
    out.Set("client_yuv_to_rgb_latency",
            LatencyStatsToDict(result.client_yuv_to_rgb_latency));
    out.Set("client_render_latency",
            LatencyStatsToDict(result.client_render_latency));
  }
  return out;
}

std::optional<base::DictValue> SummarizeAndPrintPipelineResult(
    const PipelineBenchmarkSettings& settings,
    const VideoBenchmarkEncoderConfig& encoder_config,
    std::string_view capturer_name,
    std::string_view scenario,
    const webrtc::DesktopSize& size,
    const VideoPipelineRunResult& result) {
  std::optional<base::DictValue> out = BuildPipelineResultDict(
      settings, encoder_config, capturer_name, scenario, size, result);
  if (out.has_value()) {
    PrintPipelineResult(settings, encoder_config, capturer_name, scenario, size,
                        result);
  }
  return out;
}

std::optional<base::DictValue> RunSyntheticPipelineBenchmark(
    const PipelineBenchmarkSettings& settings,
    const VideoBenchmarkEncoderConfig& encoder_config,
    std::string_view scenario,
    const webrtc::DesktopSize& size,
    base::span<const std::unique_ptr<webrtc::SharedDesktopFrame>>
        preloaded_frames,
    base::TimeDelta drain_delay) {
  if (preloaded_frames.empty()) {
    return std::nullopt;
  }

  auto controller = base::MakeRefCounted<SyntheticCaptureController>(
      preloaded_frames, drain_delay);
  auto desktop_capturer = std::make_unique<DesktopCapturerWrapper>(
      std::make_unique<SyntheticDesktopCapturer>(controller),
      /*screen_id=*/0);

  VideoPipelineRunOptions options = BuildPipelineRunOptions(
      settings, encoder_config, /*screen_id=*/0, preloaded_frames.size() * 2);

  VideoPipelineRunner runner;
  VideoPipelineRunResult result =
      runner.Run(options, std::move(desktop_capturer),
                 base::BindOnce(&SyntheticCaptureController::BeginTimedSequence,
                                controller));

  return SummarizeAndPrintPipelineResult(settings, encoder_config, "synthetic",
                                         scenario, size, result);
}

}  // namespace remoting::test
