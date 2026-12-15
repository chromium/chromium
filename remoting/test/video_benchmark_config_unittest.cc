// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/video_benchmark_config.h"

#include <string>
#include <string_view>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/values.h"
#include "remoting/codec/webrtc_video_encoder_av1.h"
#include "remoting/codec/webrtc_video_encoder_vpx.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"

namespace remoting {

namespace {

TEST(VideoBenchmarkConfigTest, FormatsCodecStringsAndDefaultEncoderNames) {
  EXPECT_EQ(VideoBenchmarkCodecToString(VideoBenchmarkCodec::kAv1), "av1");
  EXPECT_EQ(VideoBenchmarkCodecToString(VideoBenchmarkCodec::kVp8), "vp8");
  EXPECT_EQ(VideoBenchmarkCodecToString(VideoBenchmarkCodec::kVp9), "vp9");

  VideoBenchmarkEncoderConfig av1_default;
  av1_default.codec = VideoBenchmarkCodec::kAv1;
  av1_default.profile = VideoBenchmarkProfile::k0;
  av1_default.encoder_speed = 11;
  av1_default.use_active_map = false;
  EXPECT_EQ(DefaultVideoBenchmarkEncoderName(av1_default), "av1_p0_s11_no_am");

  VideoBenchmarkEncoderConfig av1_p1_am;
  av1_p1_am.codec = VideoBenchmarkCodec::kAv1;
  av1_p1_am.profile = VideoBenchmarkProfile::k1;
  av1_p1_am.encoder_speed = 7;
  av1_p1_am.use_active_map = true;
  EXPECT_EQ(DefaultVideoBenchmarkEncoderName(av1_p1_am), "av1_p1_s7_am");

  VideoBenchmarkEncoderConfig vp9_p1;
  vp9_p1.codec = VideoBenchmarkCodec::kVp9;
  vp9_p1.profile = VideoBenchmarkProfile::k1;
  vp9_p1.encoder_speed = 5;
  EXPECT_EQ(DefaultVideoBenchmarkEncoderName(vp9_p1), "vp9_p1_s5");
}

TEST(VideoBenchmarkConfigTest, ParsesValidFullConfigAndReplacesDefaults) {
  constexpr std::string_view kJson = R"({
    "frames": 180,
    "fps": 60,
    "bitrate_kbps": 4500,
    "frame_dir": "/tmp/frames",
    "chrome_path": "/usr/bin/chrome",
    "output_json": "/tmp/out.json",
    "client_mode": "full",
    "sizes": ["32x32", "16384x16384"],
    "scenarios": ["desktop_clock", "desktop_workflow"],
    "encoders": [
      {
        "name": "custom_av1",
        "codec": "AV1",
        "profile": 1,
        "encoder_speed": 7,
        "use_active_map": true,
        "bitrate_kbps": 6000
      },
      {
        "codec": "av1",
        "encoder_speed": 11
      },
      {
        "codec": "av1",
        "use_active_map": false
      },
      {
        "codec": "vp9",
        "profile": 1,
        "encoder_speed": 5
      },
      {
        "codec": "vp9",
        "encoder_speed": 9
      },
      {
        "codec": "vp9"
      },
      {
        "codec": "vp8"
      }
    ]
  })";

  std::string captured_client_mode;
  auto extra_handler = base::BindRepeating(
      [](std::string* out_mode, std::string_view key,
         const base::Value& value) -> bool {
        if (key == "client_mode" && value.is_string()) {
          *out_mode = std::string(value.GetStr());
          return true;
        }
        return false;
      },
      base::Unretained(&captured_client_mode));

  // Pre-populate defaults to verify JSON lists replace rather than append.
  VideoBenchmarkConfig config;
  config.sizes = GetDefaultVideoBenchmarkSizes();
  config.scenarios = GetDefaultVideoBenchmarkScenarios();
  config.encoders = {VideoBenchmarkEncoderConfig()};

  ASSERT_TRUE(ParseVideoBenchmarkConfigJson(kJson, config, extra_handler));
  EXPECT_EQ(config.frames, 180);
  EXPECT_DOUBLE_EQ(config.fps, 60.0);
  EXPECT_EQ(config.bitrate_kbps, 4500);
  EXPECT_EQ(config.frame_dir, base::FilePath::FromUTF8Unsafe("/tmp/frames"));
  EXPECT_EQ(config.chrome_path,
            base::FilePath::FromUTF8Unsafe("/usr/bin/chrome"));
  EXPECT_EQ(config.output_json_path,
            base::FilePath::FromUTF8Unsafe("/tmp/out.json"));
  EXPECT_EQ(captured_client_mode, "full");

  ASSERT_EQ(config.sizes.size(), 2u);
  EXPECT_TRUE(config.sizes[0].equals(webrtc::DesktopSize(32, 32)));
  EXPECT_TRUE(config.sizes[1].equals(webrtc::DesktopSize(16384, 16384)));

  ASSERT_EQ(config.scenarios.size(), 2u);
  EXPECT_EQ(config.scenarios[0], "desktop_clock");
  EXPECT_EQ(config.scenarios[1], "desktop_workflow");

  ASSERT_EQ(config.encoders.size(), 7u);
  EXPECT_EQ(config.encoders[0].name, "custom_av1");
  EXPECT_EQ(config.encoders[0].codec, VideoBenchmarkCodec::kAv1);
  EXPECT_EQ(config.encoders[0].profile, VideoBenchmarkProfile::k1);
  EXPECT_EQ(config.encoders[0].color_space, VideoBenchmarkColorSpace::kI444);
  EXPECT_EQ(config.encoders[0].encoder_speed, 7);
  EXPECT_TRUE(config.encoders[0].use_active_map);
  EXPECT_EQ(config.encoders[0].bitrate_kbps, 6000);

  // AV1 omitting `use_active_map` defaults to false.
  EXPECT_EQ(config.encoders[1].name, "av1_p0_s11_no_am");
  EXPECT_FALSE(config.encoders[1].use_active_map);
  EXPECT_EQ(config.encoders[1].encoder_speed, 11);

  // AV1 explicit `use_active_map: false`.
  EXPECT_FALSE(config.encoders[2].use_active_map);
  EXPECT_EQ(config.encoders[2].encoder_speed,
            WebrtcVideoEncoderAV1::kDefaultEncoderSpeed);

  // VP9 with explicit profile 1 and lower-bound speed 5.
  EXPECT_EQ(config.encoders[3].name, "vp9_p1_s5");
  EXPECT_EQ(config.encoders[3].profile, VideoBenchmarkProfile::k1);
  EXPECT_EQ(config.encoders[3].color_space, VideoBenchmarkColorSpace::kI444);
  EXPECT_EQ(config.encoders[3].encoder_speed, 5);
  EXPECT_TRUE(config.encoders[3].use_active_map);

  // VP9 explicit upper-bound speed 9.
  EXPECT_EQ(config.encoders[4].codec, VideoBenchmarkCodec::kVp9);
  EXPECT_EQ(config.encoders[4].encoder_speed, 9);

  // VP9 omitting `encoder_speed` gets VP9 default speed.
  EXPECT_EQ(config.encoders[5].codec, VideoBenchmarkCodec::kVp9);
  EXPECT_EQ(config.encoders[5].encoder_speed,
            WebrtcVideoEncoderVpx::kVp9DefaultEncoderSpeed);
  EXPECT_EQ(config.encoders[5].bitrate_kbps, 4500);

  EXPECT_EQ(config.encoders[6].name, "vp8_p0");
  EXPECT_EQ(config.encoders[6].codec, VideoBenchmarkCodec::kVp8);
  EXPECT_EQ(config.encoders[6].encoder_speed,
            WebrtcVideoEncoderVpx::kVp8DefaultEncoderSpeed);
  EXPECT_TRUE(config.encoders[6].use_active_map);
  EXPECT_EQ(config.encoders[6].bitrate_kbps, 4500);

  // ExtraTopLevelKeyHandler returning false rejects the config.
  EXPECT_FALSE(ParseVideoBenchmarkConfigJson(R"({"client_mode": 5})", config,
                                             extra_handler));
  EXPECT_FALSE(ParseVideoBenchmarkConfigJson(R"({"unknown_extra": "x"})",
                                             config, extra_handler));
}

TEST(VideoBenchmarkConfigTest,
     ExpandsAllScenariosAndPropagatesOrPreservesBitrate) {
  VideoBenchmarkConfig config;
  config.bitrate_kbps = 5000;
  VideoBenchmarkEncoderConfig default_enc;
  default_enc.codec = VideoBenchmarkCodec::kAv1;
  default_enc.bitrate_kbps = 2500;
  config.encoders = {default_enc};

  // Omitting top-level bitrate_kbps preserves preset per-encoder bitrates even
  // when `config.bitrate_kbps` was already non-zero.
  ASSERT_TRUE(
      ParseVideoBenchmarkConfigJson(R"({"scenarios": ["all"]})", config));
  EXPECT_EQ(config.scenarios, GetDefaultVideoBenchmarkScenarios());
  ASSERT_EQ(config.encoders.size(), 1u);
  EXPECT_EQ(config.encoders[0].bitrate_kbps, 2500);

  // Specifying top-level bitrate_kbps propagates when encoders is omitted.
  ASSERT_TRUE(
      ParseVideoBenchmarkConfigJson(R"({"bitrate_kbps": 3200})", config));
  EXPECT_EQ(config.encoders[0].bitrate_kbps, 3200);
}

TEST(VideoBenchmarkConfigTest, LoadsFromFileAndAppliesCommonSwitches) {
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath config_path = temp_dir.GetPath().AppendASCII("bench.json");
  ASSERT_TRUE(base::WriteFile(config_path, R"({
    "frames": 25,
    "fps": 24.5,
    "chrome_path": "/json/chrome",
    "output_json": "/json/out.json",
    "scenarios": ["desktop_clock"]
  })"));

  VideoBenchmarkConfig config;
  ASSERT_TRUE(LoadVideoBenchmarkConfigFile(config_path, config));
  EXPECT_EQ(config.frames, 25);
  EXPECT_DOUBLE_EQ(config.fps, 24.5);

  // No switches: JSON paths and scenarios remain untouched.
  base::CommandLine empty_cmd(base::CommandLine::NO_PROGRAM);
  ApplyVideoBenchmarkCommonSwitches(empty_cmd, config);
  EXPECT_EQ(config.chrome_path, base::FilePath::FromUTF8Unsafe("/json/chrome"));
  EXPECT_EQ(config.output_json_path,
            base::FilePath::FromUTF8Unsafe("/json/out.json"));
  ASSERT_EQ(config.scenarios.size(), 1u);
  EXPECT_EQ(config.scenarios[0], "desktop_clock");

  // JSON frame_dir alone forces user_provided_frames.
  config.frame_dir = base::FilePath::FromUTF8Unsafe("/json/frames");
  ApplyVideoBenchmarkCommonSwitches(empty_cmd, config);
  ASSERT_EQ(config.scenarios.size(), 1u);
  EXPECT_EQ(config.scenarios[0], "user_provided_frames");

  // CLI switches override JSON paths.
  base::CommandLine cmd(base::CommandLine::NO_PROGRAM);
  cmd.AppendSwitchASCII("frame-dir", "/data/frames");
  cmd.AppendSwitchASCII("chrome-path", "/opt/chrome");
  cmd.AppendSwitchASCII("output-json", "/tmp/result.json");
  ApplyVideoBenchmarkCommonSwitches(cmd, config);
  EXPECT_EQ(config.frame_dir, base::FilePath::FromUTF8Unsafe("/data/frames"));
  EXPECT_EQ(config.chrome_path, base::FilePath::FromUTF8Unsafe("/opt/chrome"));
  EXPECT_EQ(config.output_json_path,
            base::FilePath::FromUTF8Unsafe("/tmp/result.json"));
  ASSERT_EQ(config.scenarios.size(), 1u);
  EXPECT_EQ(config.scenarios[0], "user_provided_frames");

  EXPECT_FALSE(LoadVideoBenchmarkConfigFile(
      temp_dir.GetPath().AppendASCII("missing.json"), config));

  base::FilePath invalid_path = temp_dir.GetPath().AppendASCII("invalid.json");
  ASSERT_TRUE(base::WriteFile(invalid_path, R"({"frames": 0})"));
  EXPECT_FALSE(LoadVideoBenchmarkConfigFile(invalid_path, config));
}

struct InvalidConfigCase {
  const char* name;
  const char* json;
};

class InvalidVideoBenchmarkConfigTest
    : public ::testing::TestWithParam<InvalidConfigCase> {};

TEST_P(InvalidVideoBenchmarkConfigTest, RejectsInvalidJson) {
  VideoBenchmarkConfig config;
  EXPECT_FALSE(ParseVideoBenchmarkConfigJson(GetParam().json, config))
      << "Case: " << GetParam().name;
}

INSTANTIATE_TEST_SUITE_P(
    ValidationFailures,
    InvalidVideoBenchmarkConfigTest,
    ::testing::Values(
        InvalidConfigCase{"malformed_json", "{"},
        InvalidConfigCase{"non_object_root", "[]"},
        InvalidConfigCase{"unknown_top_key", R"({"bogus": 1})"},
        InvalidConfigCase{"frames_zero", R"({"frames": 0})"},
        InvalidConfigCase{"frames_negative", R"({"frames": -5})"},
        InvalidConfigCase{"frames_string", R"({"frames": "120"})"},
        InvalidConfigCase{"fps_zero", R"({"fps": 0})"},
        InvalidConfigCase{"fps_negative", R"({"fps": -30.0})"},
        InvalidConfigCase{"fps_string", R"({"fps": "30"})"},
        InvalidConfigCase{"bitrate_zero", R"({"bitrate_kbps": 0})"},
        InvalidConfigCase{"bitrate_negative", R"({"bitrate_kbps": -1})"},
        InvalidConfigCase{"bitrate_string", R"({"bitrate_kbps": "5000"})"},
        InvalidConfigCase{"frame_dir_non_string", R"({"frame_dir": 123})"},
        InvalidConfigCase{"chrome_path_non_string", R"({"chrome_path": true})"},
        InvalidConfigCase{"output_json_non_string", R"({"output_json": []})"},
        InvalidConfigCase{"sizes_non_list", R"({"sizes": "1920x1080"})"},
        InvalidConfigCase{"sizes_empty", R"({"sizes": []})"},
        InvalidConfigCase{"sizes_non_string", R"({"sizes": [1080]})"},
        InvalidConfigCase{"sizes_bad_format", R"({"sizes": ["1920"]})"},
        InvalidConfigCase{"sizes_three_parts",
                          R"({"sizes": ["1920x1080x60"]})"},
        InvalidConfigCase{"sizes_double_x", R"({"sizes": ["1920xx1080"]})"},
        InvalidConfigCase{"sizes_leading_x", R"({"sizes": ["x1920x1080"]})"},
        InvalidConfigCase{"sizes_trailing_x", R"({"sizes": ["1920x1080x"]})"},
        InvalidConfigCase{"sizes_whitespace_between_x",
                          R"({"sizes": ["1920x x1080"]})"},
        InvalidConfigCase{"sizes_non_numeric", R"({"sizes": ["1920xabc"]})"},
        InvalidConfigCase{"sizes_width_too_small", R"({"sizes": ["31x1080"]})"},
        InvalidConfigCase{"sizes_height_too_small",
                          R"({"sizes": ["1920x31"]})"},
        InvalidConfigCase{"sizes_width_too_large",
                          R"({"sizes": ["16385x1080"]})"},
        InvalidConfigCase{"sizes_height_too_large",
                          R"({"sizes": ["1920x16385"]})"},
        InvalidConfigCase{"scenarios_non_list", R"({"scenarios": "all"})"},
        InvalidConfigCase{"scenarios_empty", R"({"scenarios": []})"},
        InvalidConfigCase{"scenarios_empty_entry", R"({"scenarios": [""]})"},
        InvalidConfigCase{"scenarios_non_string", R"({"scenarios": [1]})"},
        InvalidConfigCase{"scenarios_all_mixed_first",
                          R"({"scenarios": ["all", "desktop_clock"]})"},
        InvalidConfigCase{"scenarios_all_mixed_last",
                          R"({"scenarios": ["desktop_clock", "all"]})"},
        InvalidConfigCase{"encoders_non_list", R"({"encoders": {}})"},
        InvalidConfigCase{"encoders_empty", R"({"encoders": []})"},
        InvalidConfigCase{"encoders_non_dict", R"({"encoders": ["vp9"]})"},
        InvalidConfigCase{"encoder_unknown_key",
                          R"({"encoders": [{"codec": "vp9", "extra": 1}]})"},
        InvalidConfigCase{"encoder_missing_codec",
                          R"({"encoders": [{"profile": 0}]})"},
        InvalidConfigCase{"encoder_unsupported_h264",
                          R"({"encoders": [{"codec": "h264"}]})"},
        InvalidConfigCase{
            "encoder_profile_string",
            R"({"encoders": [{"codec": "vp9", "profile": "1"}]})"},
        InvalidConfigCase{"encoder_profile_negative",
                          R"({"encoders": [{"codec": "vp9", "profile": -1}]})"},
        InvalidConfigCase{"encoder_profile_out_of_range",
                          R"({"encoders": [{"codec": "vp9", "profile": 2}]})"},
        InvalidConfigCase{"encoder_vp8_profile_1",
                          R"({"encoders": [{"codec": "vp8", "profile": 1}]})"},
        InvalidConfigCase{
            "encoder_speed_string",
            R"({"encoders": [{"codec": "av1", "encoder_speed": "10"}]})"},
        InvalidConfigCase{
            "encoder_av1_speed_too_low",
            R"({"encoders": [{"codec": "av1", "encoder_speed": 6}]})"},
        InvalidConfigCase{
            "encoder_av1_speed_too_high",
            R"({"encoders": [{"codec": "av1", "encoder_speed": 99}]})"},
        InvalidConfigCase{
            "encoder_vp9_speed_too_low",
            R"({"encoders": [{"codec": "vp9", "encoder_speed": 4}]})"},
        InvalidConfigCase{
            "encoder_vp9_speed_too_high",
            R"({"encoders": [{"codec": "vp9", "encoder_speed": 99}]})"},
        InvalidConfigCase{
            "encoder_vp8_speed_unsupported",
            R"({"encoders": [{"codec": "vp8", "encoder_speed": 5}]})"},
        InvalidConfigCase{
            "encoder_active_map_non_bool",
            R"({"encoders": [{"codec": "av1", "use_active_map": 1}]})"},
        InvalidConfigCase{
            "encoder_active_map_non_av1",
            R"({"encoders": [{"codec": "vp9", "use_active_map": false}]})"},
        InvalidConfigCase{
            "encoder_bitrate_zero",
            R"({"encoders": [{"codec": "vp9", "bitrate_kbps": 0}]})"},
        InvalidConfigCase{
            "encoder_bitrate_negative",
            R"({"encoders": [{"codec": "vp9", "bitrate_kbps": -1}]})"},
        InvalidConfigCase{"encoder_name_empty",
                          R"({"encoders": [{"codec": "vp9", "name": ""}]})"},
        InvalidConfigCase{"encoder_name_non_string",
                          R"({"encoders": [{"codec": "vp9", "name": 42}]})"}));

}  // namespace

}  // namespace remoting
