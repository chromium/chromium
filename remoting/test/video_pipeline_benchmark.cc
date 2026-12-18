// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/test/task_environment.h"
#include "base/test/test_timeouts.h"
#include "base/values.h"
#include "remoting/codec/webrtc_video_encoder_vpx.h"
#include "remoting/test/frame_generator/composite_workflow_frame_generator.h"
#include "remoting/test/frame_generator/differ_frame_generator.h"
#include "remoting/test/frame_generator/file_frame_generator.h"
#include "remoting/test/frame_generator/frame_generator.h"
#include "remoting/test/frame_generator/headless_frame_generator.h"
#include "remoting/test/video_benchmark_config.h"
#include "remoting/test/video_pipeline_benchmark_helpers.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "third_party/webrtc/modules/desktop_capture/shared_desktop_frame.h"

namespace remoting {

namespace {

constexpr int kDefaultPipelineFrames = 120;

std::vector<std::unique_ptr<webrtc::SharedDesktopFrame>> LoadFrames(
    const VideoBenchmarkConfig& config,
    const std::string& scenario,
    const webrtc::DesktopSize& size) {
  std::unique_ptr<FrameGenerator> raw_generator;
  if (!config.frame_dir.empty()) {
    raw_generator =
        std::make_unique<FileFrameGenerator>(config.frame_dir, size);
  } else if (scenario == "desktop_workflow") {
    auto workflow = std::make_unique<CompositeWorkflowFrameGenerator>(
        config.frames, config.fps, size, config.chrome_path);
    if (!workflow->Initialize()) {
      LOG(ERROR)
          << "Failed to initialize composite desktop_workflow generator.";
      return {};
    }
    raw_generator = std::move(workflow);
  } else {
    auto headless = std::make_unique<HeadlessFrameGenerator>(
        scenario, size, config.frames, config.fps);
    if (!config.chrome_path.empty()) {
      headless->SetChromePath(config.chrome_path);
    }
    if (!headless->Initialize()) {
      LOG(ERROR) << "Failed to initialize headless frame generator for '"
                 << scenario << "'.";
      return {};
    }
    raw_generator = std::move(headless);
  }

  DifferFrameGenerator differ(std::move(raw_generator));
  std::vector<std::unique_ptr<webrtc::SharedDesktopFrame>> frames;
  frames.reserve(static_cast<size_t>(config.frames));
  for (int i = 0; i < config.frames; ++i) {
    std::unique_ptr<webrtc::DesktopFrame> frame = differ.GenerateFrame();
    if (!frame) {
      break;
    }
    frames.push_back(webrtc::SharedDesktopFrame::Wrap(std::move(frame)));
  }

  if (!test::ValidateLoadedFrameCount(config, scenario, size, frames.size())) {
    return {};
  }
  return frames;
}

void PrintHelp(const char* executable_name) {
  std::cout << "Usage: " << executable_name << R"( [options]

End-to-end CRD WebRTC capture -> encode -> RTP/UDP transmission -> client
benchmark harness using `VideoPipelineRunner`.

Options:
  --config=<path>                  Path to JSON benchmark configuration file
  --client-mode=transport-only|full
                                   'transport-only' (default) terminates real
                                   RTP/SRTP/UDP + FrameStats with a 2x2 sink
                                   decoder; 'full' runs software decode +
                                   WebrtcVideoRendererAdapter YUV->RGB
  --chrome-path=<path>             Override path to Chrome/Chromium binary
  --frame-dir=<path>               Override path to pre-generated PNG frames
  --output-json=<path>             Write benchmark results to JSON file
  --help                           Print this help message
)";
}

std::optional<test::PipelineBenchmarkSettings> InitializeConfig(
    const base::CommandLine& cmd_line) {
  test::PipelineBenchmarkSettings settings;
  settings.common.frames = kDefaultPipelineFrames;
  settings.common.sizes = {{1920, 1080}};
  settings.common.scenarios = {"desktop_workflow"};

  VideoBenchmarkEncoderConfig default_encoder;
  default_encoder.codec = VideoBenchmarkCodec::kVp9;
  default_encoder.encoder_speed =
      WebrtcVideoEncoderVpx::kVp9DefaultEncoderSpeed;
  default_encoder.use_active_map = true;
  default_encoder.name = DefaultVideoBenchmarkEncoderName(default_encoder);
  settings.common.encoders = {default_encoder};

  auto extra_key_handler = base::BindRepeating(
      [](test::VideoPipelineClientMode* client_mode_out, std::string_view key,
         const base::Value& value) -> bool {
        if (key == "client_mode") {
          if (!value.is_string()) {
            LOG(ERROR) << "'client_mode' must be a string.";
            return false;
          }
          return test::ParseClientMode(value.GetStr(), *client_mode_out);
        }
        return false;
      },
      base::Unretained(&settings.client_mode));

  if (cmd_line.HasSwitch("config") &&
      !LoadVideoBenchmarkConfigFile(cmd_line.GetSwitchValuePath("config"),
                                    settings.common, extra_key_handler)) {
    return std::nullopt;
  }

  if (cmd_line.HasSwitch("client-mode") &&
      !test::ParseClientMode(cmd_line.GetSwitchValueASCII("client-mode"),
                             settings.client_mode)) {
    return std::nullopt;
  }

  ApplyVideoBenchmarkCommonSwitches(cmd_line, settings.common);
  return settings;
}

}  // namespace

}  // namespace remoting

int main(int argc, char** argv) {
  base::CommandLine::Init(argc, argv);
  const base::CommandLine& cmd_line = *base::CommandLine::ForCurrentProcess();

  if (cmd_line.HasSwitch("help")) {
    remoting::PrintHelp(argv[0]);
    return 0;
  }

  std::optional<remoting::test::PipelineBenchmarkSettings> settings =
      remoting::InitializeConfig(cmd_line);
  if (!settings.has_value()) {
    return 1;
  }

  TestTimeouts::Initialize();
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);

  base::ListValue all_results;
  bool had_failure = false;
  for (const auto& scenario : settings->common.scenarios) {
    for (const auto& size : settings->common.sizes) {
      auto preloaded_frames =
          remoting::LoadFrames(settings->common, scenario, size);
      if (preloaded_frames.empty()) {
        had_failure = true;
        continue;
      }

      for (const auto& encoder_config : settings->common.encoders) {
        std::optional<base::DictValue> run_result =
            remoting::test::RunSyntheticPipelineBenchmark(
                *settings, encoder_config, scenario, size, preloaded_frames);
        if (run_result.has_value()) {
          all_results.Append(std::move(*run_result));
        } else {
          had_failure = true;
        }
      }
    }
  }

  const bool has_results = !all_results.empty();
  if (!settings->common.output_json_path.empty() && has_results) {
    base::DictValue root_output;
    root_output.Set("results", std::move(all_results));
    std::string json_output;
    if (base::JSONWriter::WriteWithOptions(
            root_output, base::JSONWriter::OPTIONS_PRETTY_PRINT,
            &json_output) &&
        base::WriteFile(settings->common.output_json_path, json_output)) {
      std::cout << "Wrote pipeline benchmark results to "
                << settings->common.output_json_path << std::endl;
    } else {
      LOG(ERROR) << "Failed to write JSON results to "
                 << settings->common.output_json_path;
      return 1;
    }
  }

  const int exit_code =
      remoting::test::ComputeBenchmarkExitCode(had_failure, has_results);
  if (exit_code != 0) {
    LOG(ERROR) << "One or more pipeline benchmark runs failed.";
  }
  return exit_code;
}
