// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_TEST_VIDEO_BENCHMARK_CONFIG_H_
#define REMOTING_TEST_VIDEO_BENCHMARK_CONFIG_H_

// Shared configuration types, defaults, and JSON/command-line parsers for
// Chrome Remote Desktop video benchmarks (standalone encoder and end-to-end
// pipeline benchmarks).
//
// Benchmark-specific options, execution harnesses, and capture/transport state
// do not belong here; callers parse benchmark-specific JSON keys via
// `ExtraTopLevelKeyHandler`.

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "remoting/codec/webrtc_video_encoder_av1.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"

namespace base {
class CommandLine;
class DictValue;
class Value;
}  // namespace base

namespace remoting {

enum class VideoBenchmarkCodec {
  kAv1,
  kVp8,
  kVp9,
};

enum class VideoBenchmarkProfile {
  k0,
  k1,
};

enum class VideoBenchmarkColorSpace {
  kI420,
  kI444,
};

// Settings for a single video encoder entry evaluated by a benchmark.
// Populated either directly by callers or via
// `ParseVideoBenchmarkEncoderConfig()` / `ParseVideoBenchmarkConfigJson()`.
struct VideoBenchmarkEncoderConfig {
  VideoBenchmarkEncoderConfig();
  VideoBenchmarkEncoderConfig(const VideoBenchmarkEncoderConfig&);
  VideoBenchmarkEncoderConfig& operator=(const VideoBenchmarkEncoderConfig&);
  VideoBenchmarkEncoderConfig(VideoBenchmarkEncoderConfig&&) noexcept;
  VideoBenchmarkEncoderConfig& operator=(VideoBenchmarkEncoderConfig&&);
  ~VideoBenchmarkEncoderConfig();

  std::string name;
  VideoBenchmarkCodec codec = VideoBenchmarkCodec::kAv1;
  VideoBenchmarkProfile profile = VideoBenchmarkProfile::k0;
  VideoBenchmarkColorSpace color_space = VideoBenchmarkColorSpace::kI420;
  int encoder_speed = WebrtcVideoEncoderAV1::kDefaultEncoderSpeed;
  bool use_active_map = false;
  // Target bitrate in kbps. `0` is a sentinel meaning "unspecified" (JSON
  // parsing rejects non-positive values).
  int bitrate_kbps = 0;
};

// Shared top-level configuration for a video benchmark run.
// `sizes`, `scenarios`, and `encoders` start empty so callers can seed
// benchmark-specific defaults before invoking `ParseVideoBenchmarkConfigJson()`
// or `LoadVideoBenchmarkConfigFile()`, and then apply CLI overrides with
// `ApplyVideoBenchmarkCommonSwitches()`.
struct VideoBenchmarkConfig {
  VideoBenchmarkConfig();
  VideoBenchmarkConfig(const VideoBenchmarkConfig&);
  VideoBenchmarkConfig& operator=(const VideoBenchmarkConfig&);
  VideoBenchmarkConfig(VideoBenchmarkConfig&&) noexcept;
  VideoBenchmarkConfig& operator=(VideoBenchmarkConfig&&);
  ~VideoBenchmarkConfig();

  int frames = 100;
  double fps = 30.0;
  // Default target bitrate in kbps applied to encoders parsed from JSON (or to
  // pre-populated `encoders` when `"bitrate_kbps"` is explicitly set in JSON
  // and `"encoders"` is omitted). `0` is a sentinel meaning "unspecified"
  // (JSON parsing rejects non-positive values).
  int bitrate_kbps = 0;
  std::vector<webrtc::DesktopSize> sizes;
  std::vector<std::string> scenarios;
  std::vector<VideoBenchmarkEncoderConfig> encoders;
  base::FilePath frame_dir;
  base::FilePath chrome_path;
  base::FilePath output_json_path;
};

// Optional callback invoked for benchmark-specific top-level JSON keys not
// handled by `ParseVideoBenchmarkConfigJson`. Invoked during top-level key
// validation before common fields are parsed; returning `false` rejects the
// key or its value and aborts config parsing.
using ExtraTopLevelKeyHandler =
    base::RepeatingCallback<bool(std::string_view key,
                                 const base::Value& value)>;

// Returns the lowercase canonical codec string ("av1", "vp8", or "vp9").
std::string_view VideoBenchmarkCodecToString(VideoBenchmarkCodec codec);

// Builds the default human-readable encoder label derived from `config`'s
// codec, profile, speed, and active-map settings.
std::string DefaultVideoBenchmarkEncoderName(
    const VideoBenchmarkEncoderConfig& config);

// Returns the default list of single-regime synthetic benchmark scenarios.
std::vector<std::string> GetDefaultVideoBenchmarkScenarios();

// Returns the default list of benchmark resolutions (1080p, 1440p, 4K).
std::vector<webrtc::DesktopSize> GetDefaultVideoBenchmarkSizes();

// Parses a "WxH" resolution string, enforcing minimum and maximum supported
// frame dimensions. Returns `std::nullopt` on failure.
std::optional<webrtc::DesktopSize> ParseSizeWxH(std::string_view size_str);

// Parses a single encoder JSON object, applying `default_bitrate_kbps` when
// per-encoder `bitrate_kbps` is omitted. Returns `std::nullopt` on failure.
std::optional<VideoBenchmarkEncoderConfig> ParseVideoBenchmarkEncoderConfig(
    const base::DictValue& dict,
    int default_bitrate_kbps);

// Parses a JSON benchmark config string into in-out `config`. Present list
// keys (`sizes`, `scenarios`, `encoders`) replace any pre-populated defaults;
// an explicit top-level `"bitrate_kbps"` propagates to pre-populated
// `config.encoders` only when `"encoders"` is omitted. `extra_key_handler` (if
// non-null) runs before common keys are validated. On `false`, `config` may be
// partially mutated.
bool ParseVideoBenchmarkConfigJson(
    std::string_view json_content,
    VideoBenchmarkConfig& config,
    const ExtraTopLevelKeyHandler& extra_key_handler = {});

// Reads `config_path` and delegates to `ParseVideoBenchmarkConfigJson`. Logs
// `config_path` on read or parse failure.
bool LoadVideoBenchmarkConfigFile(
    const base::FilePath& config_path,
    VideoBenchmarkConfig& config,
    const ExtraTopLevelKeyHandler& extra_key_handler = {});

// Applies `--frame-dir`, `--chrome-path`, and `--output-json` overrides from
// `cmd_line` to `config`. Whenever `config.frame_dir` is non-empty (whether
// set via JSON or `--frame-dir`), replaces `config.scenarios` with
// `{"user_provided_frames"}`.
void ApplyVideoBenchmarkCommonSwitches(const base::CommandLine& cmd_line,
                                       VideoBenchmarkConfig& config);

}  // namespace remoting

#endif  // REMOTING_TEST_VIDEO_BENCHMARK_CONFIG_H_
