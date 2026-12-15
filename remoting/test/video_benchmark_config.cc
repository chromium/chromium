// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/video_benchmark_config.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/containers/fixed_flat_set.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/logging.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/values.h"
#include "remoting/codec/webrtc_video_encoder.h"
#include "remoting/codec/webrtc_video_encoder_av1.h"
#include "remoting/codec/webrtc_video_encoder_vpx.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"

namespace remoting {

namespace {

bool ParseOptionalPathField(const base::DictValue& root,
                            std::string_view key,
                            base::FilePath& out_path) {
  const base::Value* value = root.Find(key);
  if (!value) {
    return true;
  }
  if (!value->is_string()) {
    LOG(ERROR) << "'" << key << "' must be a string.";
    return false;
  }
  out_path = base::FilePath::FromUTF8Unsafe(value->GetStr());
  return true;
}

}  // namespace

VideoBenchmarkEncoderConfig::VideoBenchmarkEncoderConfig() = default;
VideoBenchmarkEncoderConfig::VideoBenchmarkEncoderConfig(
    const VideoBenchmarkEncoderConfig&) = default;
VideoBenchmarkEncoderConfig& VideoBenchmarkEncoderConfig::operator=(
    const VideoBenchmarkEncoderConfig&) = default;
VideoBenchmarkEncoderConfig::VideoBenchmarkEncoderConfig(
    VideoBenchmarkEncoderConfig&&) noexcept = default;
VideoBenchmarkEncoderConfig& VideoBenchmarkEncoderConfig::operator=(
    VideoBenchmarkEncoderConfig&&) = default;
VideoBenchmarkEncoderConfig::~VideoBenchmarkEncoderConfig() = default;

VideoBenchmarkConfig::VideoBenchmarkConfig() = default;
VideoBenchmarkConfig::VideoBenchmarkConfig(const VideoBenchmarkConfig&) =
    default;
VideoBenchmarkConfig& VideoBenchmarkConfig::operator=(
    const VideoBenchmarkConfig&) = default;
VideoBenchmarkConfig::VideoBenchmarkConfig(VideoBenchmarkConfig&&) noexcept =
    default;
VideoBenchmarkConfig& VideoBenchmarkConfig::operator=(VideoBenchmarkConfig&&) =
    default;
VideoBenchmarkConfig::~VideoBenchmarkConfig() = default;

std::string_view VideoBenchmarkCodecToString(VideoBenchmarkCodec codec) {
  switch (codec) {
    case VideoBenchmarkCodec::kAv1:
      return "av1";
    case VideoBenchmarkCodec::kVp8:
      return "vp8";
    case VideoBenchmarkCodec::kVp9:
      return "vp9";
  }
}

std::string DefaultVideoBenchmarkEncoderName(
    const VideoBenchmarkEncoderConfig& config) {
  const int profile_num = (config.profile == VideoBenchmarkProfile::k1) ? 1 : 0;
  switch (config.codec) {
    case VideoBenchmarkCodec::kAv1:
      return base::StringPrintf("av1_p%d_s%d_%s", profile_num,
                                config.encoder_speed,
                                config.use_active_map ? "am" : "no_am");
    case VideoBenchmarkCodec::kVp9:
      return base::StringPrintf("vp9_p%d_s%d", profile_num,
                                config.encoder_speed);
    case VideoBenchmarkCodec::kVp8:
      return "vp8_p0";
  }
}

std::vector<std::string> GetDefaultVideoBenchmarkScenarios() {
  return {"desktop_clock", "scroll_vertical", "scroll_horizontal",
          "moving_window", "busy_developer",  "low_motion",
          "high_motion",   "chaos_stress"};
}

std::vector<webrtc::DesktopSize> GetDefaultVideoBenchmarkSizes() {
  return {{1920, 1080}, {2560, 1440}, {3840, 2160}};
}

std::optional<webrtc::DesktopSize> ParseSizeWxH(std::string_view size_str) {
  static constexpr int kMaxDimension = 16384;
  std::vector<std::string_view> dims = base::SplitStringPiece(
      size_str, "x", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
  if (dims.size() != 2) {
    LOG(ERROR) << "Invalid size '" << size_str
               << "'. Expected 'WxH' format (e.g., '1920x1080').";
    return std::nullopt;
  }
  int width = 0;
  int height = 0;
  if (!base::StringToInt(dims[0], &width) ||
      !base::StringToInt(dims[1], &height) ||
      width < WebrtcVideoEncoder::kMinDimension || width > kMaxDimension ||
      height < WebrtcVideoEncoder::kMinDimension || height > kMaxDimension) {
    LOG(ERROR) << "Invalid size dimensions '" << size_str
               << "'. Width and height must be integers between "
               << WebrtcVideoEncoder::kMinDimension << " and " << kMaxDimension
               << ".";
    return std::nullopt;
  }
  return webrtc::DesktopSize(width, height);
}

std::optional<VideoBenchmarkEncoderConfig> ParseVideoBenchmarkEncoderConfig(
    const base::DictValue& dict,
    int default_bitrate_kbps) {
  static constexpr auto kAllowedKeys = base::MakeFixedFlatSet<std::string_view>(
      {"name", "codec", "profile", "encoder_speed", "use_active_map",
       "bitrate_kbps"});
  for (const auto [key, _] : dict) {
    if (!kAllowedKeys.contains(key)) {
      LOG(ERROR) << "Unknown key '" << key << "' in encoder configuration.";
      return std::nullopt;
    }
  }

  VideoBenchmarkEncoderConfig out_config;
  std::optional<std::string_view> codec = dict.FindStr("codec");
  if (!codec.has_value()) {
    LOG(ERROR) << "Encoder configuration is missing required 'codec' string.";
    return std::nullopt;
  }
  std::string codec_str = base::ToLowerASCII(*codec);
  if (codec_str == "av1") {
    out_config.codec = VideoBenchmarkCodec::kAv1;
  } else if (codec_str == "vp8") {
    out_config.codec = VideoBenchmarkCodec::kVp8;
  } else if (codec_str == "vp9") {
    out_config.codec = VideoBenchmarkCodec::kVp9;
  } else {
    LOG(ERROR) << "Invalid codec '" << *codec
               << "'. Supported codecs: av1, vp8, vp9.";
    return std::nullopt;
  }

  int profile_val = 0;
  if (const base::Value* profile_value = dict.Find("profile")) {
    if (!profile_value->is_int()) {
      LOG(ERROR) << "'profile' must be an integer (0 or 1).";
      return std::nullopt;
    }
    profile_val = profile_value->GetInt();
    if (profile_val != 0 && profile_val != 1) {
      LOG(ERROR) << "Invalid profile " << profile_val
                 << ". Only 0 and 1 are supported.";
      return std::nullopt;
    }
  }
  if (out_config.codec == VideoBenchmarkCodec::kVp8 && profile_val != 0) {
    LOG(ERROR) << "VP8 only supports profile 0.";
    return std::nullopt;
  }
  out_config.profile = (profile_val == 1) ? VideoBenchmarkProfile::k1
                                          : VideoBenchmarkProfile::k0;
  out_config.color_space = (out_config.profile == VideoBenchmarkProfile::k1)
                               ? VideoBenchmarkColorSpace::kI444
                               : VideoBenchmarkColorSpace::kI420;

  if (const base::Value* speed_value = dict.Find("encoder_speed")) {
    if (!speed_value->is_int()) {
      LOG(ERROR) << "'encoder_speed' must be an integer.";
      return std::nullopt;
    }
    const int speed = speed_value->GetInt();
    if (out_config.codec == VideoBenchmarkCodec::kAv1) {
      if (speed < WebrtcVideoEncoderAV1::kMinEncoderSpeed ||
          speed > WebrtcVideoEncoderAV1::kMaxEncoderSpeed) {
        LOG(ERROR) << "AV1 encoder_speed must be between "
                   << WebrtcVideoEncoderAV1::kMinEncoderSpeed << " and "
                   << WebrtcVideoEncoderAV1::kMaxEncoderSpeed << " (got "
                   << speed << ").";
        return std::nullopt;
      }
      out_config.encoder_speed = speed;
    } else if (out_config.codec == VideoBenchmarkCodec::kVp9) {
      if (speed < WebrtcVideoEncoderVpx::kVp9MinEncoderSpeed ||
          speed > WebrtcVideoEncoderVpx::kVp9MaxEncoderSpeed) {
        LOG(ERROR) << "VP9 encoder_speed must be between "
                   << WebrtcVideoEncoderVpx::kVp9MinEncoderSpeed << " and "
                   << WebrtcVideoEncoderVpx::kVp9MaxEncoderSpeed << " (got "
                   << speed << ").";
        return std::nullopt;
      }
      out_config.encoder_speed = speed;
    } else {
      LOG(ERROR) << "VP8 does not support configurable 'encoder_speed'.";
      return std::nullopt;
    }
  } else {
    switch (out_config.codec) {
      case VideoBenchmarkCodec::kAv1:
        out_config.encoder_speed = WebrtcVideoEncoderAV1::kDefaultEncoderSpeed;
        break;
      case VideoBenchmarkCodec::kVp9:
        out_config.encoder_speed =
            WebrtcVideoEncoderVpx::kVp9DefaultEncoderSpeed;
        break;
      case VideoBenchmarkCodec::kVp8:
        out_config.encoder_speed =
            WebrtcVideoEncoderVpx::kVp8DefaultEncoderSpeed;
        break;
    }
  }

  if (const base::Value* active_map_value = dict.Find("use_active_map")) {
    if (!active_map_value->is_bool()) {
      LOG(ERROR) << "'use_active_map' must be a boolean.";
      return std::nullopt;
    }
    if (out_config.codec != VideoBenchmarkCodec::kAv1) {
      LOG(ERROR) << "'use_active_map' can only be configured for AV1 (always "
                    "enabled for VP8 and VP9).";
      return std::nullopt;
    }
    out_config.use_active_map = active_map_value->GetBool();
  } else {
    out_config.use_active_map = (out_config.codec != VideoBenchmarkCodec::kAv1);
  }

  out_config.bitrate_kbps = default_bitrate_kbps;
  if (const base::Value* bitrate_value = dict.Find("bitrate_kbps")) {
    if (!bitrate_value->is_int() || bitrate_value->GetInt() <= 0) {
      LOG(ERROR) << "'bitrate_kbps' must be a positive integer.";
      return std::nullopt;
    }
    out_config.bitrate_kbps = bitrate_value->GetInt();
  }

  if (const base::Value* name_value = dict.Find("name")) {
    if (!name_value->is_string() || name_value->GetStr().empty()) {
      LOG(ERROR) << "'name' must be a non-empty string when specified.";
      return std::nullopt;
    }
    out_config.name = std::string(name_value->GetStr());
  } else {
    out_config.name = DefaultVideoBenchmarkEncoderName(out_config);
  }

  return out_config;
}

bool ParseVideoBenchmarkConfigJson(
    std::string_view json_content,
    VideoBenchmarkConfig& config,
    const ExtraTopLevelKeyHandler& extra_key_handler) {
  base::JSONReader::Result parsed =
      base::JSONReader::ReadAndReturnValueWithError(
          json_content, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  if (!parsed.has_value()) {
    LOG(ERROR) << "Failed to parse JSON config (line " << parsed.error().line
               << ", col " << parsed.error().column
               << "): " << parsed.error().message;
    return false;
  }
  if (!parsed->is_dict()) {
    LOG(ERROR) << "Root of JSON config must be an object.";
    return false;
  }

  const base::DictValue& root = parsed->GetDict();
  static constexpr auto kCommonTopKeys =
      base::MakeFixedFlatSet<std::string_view>(
          {"frames", "fps", "bitrate_kbps", "sizes", "scenarios", "encoders",
           "frame_dir", "chrome_path", "output_json"});
  for (const auto [key, value] : root) {
    if (kCommonTopKeys.contains(key)) {
      continue;
    }
    if (!extra_key_handler || !extra_key_handler.Run(key, value)) {
      LOG(ERROR) << "Unknown or invalid top-level key '" << key
                 << "' in JSON config.";
      return false;
    }
  }

  if (const base::Value* frames_val = root.Find("frames")) {
    if (!frames_val->is_int() || frames_val->GetInt() <= 0) {
      LOG(ERROR) << "'frames' must be a positive integer.";
      return false;
    }
    config.frames = frames_val->GetInt();
  }

  if (const base::Value* fps_val = root.Find("fps")) {
    // base::Value cannot hold non-finite doubles.
    if ((!fps_val->is_double() && !fps_val->is_int()) ||
        fps_val->GetDouble() <= 0.0) {
      LOG(ERROR) << "'fps' must be a positive number.";
      return false;
    }
    config.fps = fps_val->GetDouble();
  }

  bool has_top_level_bitrate = false;
  if (const base::Value* bitrate_val = root.Find("bitrate_kbps")) {
    if (!bitrate_val->is_int() || bitrate_val->GetInt() <= 0) {
      LOG(ERROR) << "'bitrate_kbps' must be a positive integer.";
      return false;
    }
    config.bitrate_kbps = bitrate_val->GetInt();
    has_top_level_bitrate = true;
  }

  if (!ParseOptionalPathField(root, "frame_dir", config.frame_dir) ||
      !ParseOptionalPathField(root, "chrome_path", config.chrome_path) ||
      !ParseOptionalPathField(root, "output_json", config.output_json_path)) {
    return false;
  }

  if (const base::Value* sizes_val = root.Find("sizes")) {
    if (!sizes_val->is_list() || sizes_val->GetList().empty()) {
      LOG(ERROR) << "'sizes' must be a non-empty array of 'WxH' strings.";
      return false;
    }
    config.sizes.clear();
    for (const base::Value& item : sizes_val->GetList()) {
      if (!item.is_string()) {
        LOG(ERROR) << "Each entry in 'sizes' must be a 'WxH' string.";
        return false;
      }
      std::optional<webrtc::DesktopSize> parsed_size =
          ParseSizeWxH(item.GetStr());
      if (!parsed_size.has_value()) {
        return false;
      }
      config.sizes.push_back(*parsed_size);
    }
  }

  if (const base::Value* scenarios_val = root.Find("scenarios")) {
    if (!scenarios_val->is_list() || scenarios_val->GetList().empty()) {
      LOG(ERROR) << "'scenarios' must be a non-empty array of strings.";
      return false;
    }
    const base::ListValue& scenarios_list = scenarios_val->GetList();
    config.scenarios.clear();
    for (const base::Value& item : scenarios_list) {
      if (!item.is_string() || item.GetStr().empty()) {
        LOG(ERROR) << "Each entry in 'scenarios' must be a non-empty string.";
        return false;
      }
      if (item.GetStr() == "all") {
        if (scenarios_list.size() != 1u) {
          LOG(ERROR) << "'all' cannot be combined with other entries in "
                        "'scenarios'.";
          return false;
        }
        config.scenarios = GetDefaultVideoBenchmarkScenarios();
        break;
      }
      config.scenarios.emplace_back(item.GetStr());
    }
  }

  if (const base::Value* encoders_val = root.Find("encoders")) {
    if (!encoders_val->is_list() || encoders_val->GetList().empty()) {
      LOG(ERROR) << "'encoders' must be a non-empty array of encoder objects.";
      return false;
    }
    config.encoders.clear();
    for (const base::Value& item : encoders_val->GetList()) {
      if (!item.is_dict()) {
        LOG(ERROR) << "Each entry in 'encoders' must be a JSON object.";
        return false;
      }
      std::optional<VideoBenchmarkEncoderConfig> encoder_config =
          ParseVideoBenchmarkEncoderConfig(item.GetDict(), config.bitrate_kbps);
      if (!encoder_config.has_value()) {
        return false;
      }
      config.encoders.push_back(std::move(*encoder_config));
    }
  } else if (has_top_level_bitrate) {
    for (auto& encoder_config : config.encoders) {
      encoder_config.bitrate_kbps = config.bitrate_kbps;
    }
  }

  return true;
}

bool LoadVideoBenchmarkConfigFile(
    const base::FilePath& config_path,
    VideoBenchmarkConfig& config,
    const ExtraTopLevelKeyHandler& extra_key_handler) {
  std::string json_content;
  if (!base::ReadFileToString(config_path, &json_content)) {
    LOG(ERROR) << "Failed to read config file: " << config_path;
    return false;
  }
  if (!ParseVideoBenchmarkConfigJson(json_content, config, extra_key_handler)) {
    LOG(ERROR) << "Invalid JSON benchmark config file: " << config_path;
    return false;
  }
  return true;
}

void ApplyVideoBenchmarkCommonSwitches(const base::CommandLine& cmd_line,
                                       VideoBenchmarkConfig& config) {
  if (cmd_line.HasSwitch("frame-dir")) {
    config.frame_dir = cmd_line.GetSwitchValuePath("frame-dir");
  }
  if (cmd_line.HasSwitch("chrome-path")) {
    config.chrome_path = cmd_line.GetSwitchValuePath("chrome-path");
  }
  if (cmd_line.HasSwitch("output-json")) {
    config.output_json_path = cmd_line.GetSwitchValuePath("output-json");
  }
  if (!config.frame_dir.empty()) {
    config.scenarios = {"user_provided_frames"};
  }
}

}  // namespace remoting
