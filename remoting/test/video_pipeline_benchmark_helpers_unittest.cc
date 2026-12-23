// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "remoting/test/video_pipeline_benchmark_helpers.h"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "remoting/test/video_benchmark_config.h"
#include "remoting/test/video_pipeline_runner.h"
#include "remoting/test/video_pipeline_telemetry.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_frame.h"
#include "third_party/webrtc/modules/desktop_capture/desktop_geometry.h"
#include "third_party/webrtc/modules/desktop_capture/shared_desktop_frame.h"

namespace remoting::test {

namespace {

TEST(VideoPipelineBenchmarkHelpersTest, ParsesAndFormatsClientMode) {
  VideoPipelineClientMode mode = VideoPipelineClientMode::kFullDecodeAndRender;
  EXPECT_TRUE(ParseClientMode("transport-only", mode));
  EXPECT_EQ(mode, VideoPipelineClientMode::kTransportOnly);
  EXPECT_EQ(ClientModeToString(mode), "transport-only");

  EXPECT_TRUE(ParseClientMode("FULL", mode));
  EXPECT_EQ(mode, VideoPipelineClientMode::kFullDecodeAndRender);
  EXPECT_EQ(ClientModeToString(mode), "full");

  EXPECT_FALSE(ParseClientMode("invalid", mode));
  EXPECT_EQ(mode, VideoPipelineClientMode::kFullDecodeAndRender);
}

TEST(VideoPipelineBenchmarkHelpersTest,
     BuildPipelineRunOptionsSetsCodecAndClampsFps) {
  PipelineBenchmarkSettings settings;
  settings.common.fps = 1e18;  // Exceeds INT_MAX; must clamp without UB.
  settings.client_mode = VideoPipelineClientMode::kFullDecodeAndRender;

  VideoBenchmarkEncoderConfig av1;
  av1.codec = VideoBenchmarkCodec::kAv1;
  av1.profile = VideoBenchmarkProfile::k1;
  av1.encoder_speed = 9;
  av1.use_active_map = true;
  av1.bitrate_kbps = 4000;

  VideoPipelineRunOptions av1_opts = BuildPipelineRunOptions(
      settings, av1, /*screen_id=*/42, /*reserve_samples=*/64);
  EXPECT_EQ(av1_opts.preferred_video_format,
            webrtc::SdpVideoFormat::AV1Profile1());
  EXPECT_EQ(av1_opts.session_options.av1_encoder_speed, 9);
  EXPECT_EQ(av1_opts.session_options.av1_active_map, true);
  EXPECT_FALSE(av1_opts.session_options.vp9_encoder_speed.has_value());
  EXPECT_EQ(av1_opts.target_fps, std::numeric_limits<int>::max());
  EXPECT_EQ(av1_opts.screen_id, 42);
  EXPECT_EQ(av1_opts.bitrate_kbps, 4000);
  EXPECT_EQ(av1_opts.reserve_samples, 64u);
  EXPECT_EQ(av1_opts.client_mode,
            VideoPipelineClientMode::kFullDecodeAndRender);

  // Fractional FPS rounds to nearest rather than truncating.
  settings.common.fps = 29.6;
  VideoBenchmarkEncoderConfig vp9;
  vp9.codec = VideoBenchmarkCodec::kVp9;
  vp9.profile = VideoBenchmarkProfile::k0;
  vp9.encoder_speed = 7;
  VideoPipelineRunOptions vp9_opts = BuildPipelineRunOptions(
      settings, vp9, /*screen_id=*/0, /*reserve_samples=*/16);
  EXPECT_EQ(vp9_opts.preferred_video_format,
            webrtc::SdpVideoFormat::VP9Profile0());
  EXPECT_EQ(vp9_opts.session_options.vp9_encoder_speed, 7);
  EXPECT_FALSE(vp9_opts.session_options.av1_encoder_speed.has_value());
  EXPECT_FALSE(vp9_opts.session_options.av1_active_map.has_value());
  EXPECT_EQ(vp9_opts.target_fps, 30);

  // Sub-1 FPS clamps to minimum 1; VP8 sets VP8 SDP format with no codec opts.
  settings.common.fps = 0.2;
  VideoBenchmarkEncoderConfig vp8;
  vp8.codec = VideoBenchmarkCodec::kVp8;
  VideoPipelineRunOptions vp8_opts = BuildPipelineRunOptions(
      settings, vp8, /*screen_id=*/0, /*reserve_samples=*/8);
  EXPECT_EQ(vp8_opts.preferred_video_format, webrtc::SdpVideoFormat::VP8());
  EXPECT_FALSE(vp8_opts.session_options.vp9_encoder_speed.has_value());
  EXPECT_FALSE(vp8_opts.session_options.av1_encoder_speed.has_value());
  EXPECT_EQ(vp8_opts.target_fps, 1);
}

TEST(VideoPipelineBenchmarkHelpersTest,
     ValidatesLoadedFrameCountsAndExitCodes) {
  VideoBenchmarkConfig generated;
  generated.frames = 10;
  const webrtc::DesktopSize size(640, 480);

  EXPECT_FALSE(ValidateLoadedFrameCount(generated, "desktop_clock", size, 0u));
  EXPECT_FALSE(ValidateLoadedFrameCount(generated, "desktop_clock", size, 9u));
  EXPECT_TRUE(ValidateLoadedFrameCount(generated, "desktop_clock", size, 10u));

  VideoBenchmarkConfig from_dir;
  from_dir.frames = 10;
  from_dir.frame_dir = base::FilePath::FromUTF8Unsafe("/tmp/frames");
  EXPECT_FALSE(
      ValidateLoadedFrameCount(from_dir, "user_provided_frames", size, 0u));
  EXPECT_TRUE(
      ValidateLoadedFrameCount(from_dir, "user_provided_frames", size, 4u));

  EXPECT_EQ(ComputeBenchmarkExitCode(/*had_failure=*/false,
                                     /*has_results=*/true),
            0);
  EXPECT_EQ(ComputeBenchmarkExitCode(/*had_failure=*/true,
                                     /*has_results=*/true),
            1);
  EXPECT_EQ(ComputeBenchmarkExitCode(/*had_failure=*/false,
                                     /*has_results=*/false),
            1);
  EXPECT_EQ(ComputeBenchmarkExitCode(/*had_failure=*/true,
                                     /*has_results=*/false),
            1);
}

TEST(VideoPipelineBenchmarkHelpersTest,
     BuildPipelineResultDictHandlesFailureAndCodecModeFields) {
  PipelineBenchmarkSettings settings;
  settings.common.fps = 30.0;
  settings.client_mode = VideoPipelineClientMode::kTransportOnly;

  VideoBenchmarkEncoderConfig vp8;
  vp8.name = "vp8_p0";
  vp8.codec = VideoBenchmarkCodec::kVp8;

  VideoPipelineRunResult failed_result;
  failed_result.session_failed = true;
  EXPECT_FALSE(
      BuildPipelineResultDict(settings, vp8, "synthetic", "desktop_clock",
                              webrtc::DesktopSize(640, 480), failed_result)
          .has_value());

  VideoPipelineRunResult ok_result;
  ok_result.frames_captured = 10;
  ok_result.samples.resize(7);
  ok_result.encode_latency.count = 7;
  ok_result.encode_latency.mean_ms = 4.25;
  ok_result.encode_latency.max_ms = 9.5;
  ok_result.client_render_latency.count = 7;
  ok_result.client_render_latency.mean_ms = 1.75;

  // VP8 synthetic transport-only: omits profile/speed/active_map/bitrate,
  // omits synthetic capture_latency and transport-only client latencies.
  std::optional<base::DictValue> vp8_dict =
      BuildPipelineResultDict(settings, vp8, "synthetic", "desktop_clock",
                              webrtc::DesktopSize(640, 480), ok_result);
  ASSERT_TRUE(vp8_dict.has_value());
  EXPECT_EQ(vp8_dict->FindStr("codec"), "vp8");
  EXPECT_EQ(vp8_dict->FindInt("frames_captured"), 10);
  EXPECT_EQ(vp8_dict->FindInt("frames_delivered"), 7);
  EXPECT_FALSE(vp8_dict->contains("profile"));
  EXPECT_FALSE(vp8_dict->contains("encoder_speed"));
  EXPECT_FALSE(vp8_dict->contains("use_active_map"));
  EXPECT_FALSE(vp8_dict->contains("target_bitrate_kbps"));
  EXPECT_FALSE(vp8_dict->contains("capture_latency"));
  EXPECT_FALSE(vp8_dict->contains("client_yuv_to_rgb_latency"));
  EXPECT_FALSE(vp8_dict->contains("client_render_latency"));
  const base::DictValue* encode_lat = vp8_dict->FindDict("encode_latency");
  ASSERT_NE(encode_lat, nullptr);
  EXPECT_EQ(encode_lat->FindInt("count"), 7);
  EXPECT_DOUBLE_EQ(encode_lat->FindDouble("mean_ms").value_or(0.0), 4.25);
  EXPECT_DOUBLE_EQ(encode_lat->FindDouble("max_ms").value_or(0.0), 9.5);

  // VP9: emits profile and encoder_speed, omits use_active_map.
  VideoBenchmarkEncoderConfig vp9;
  vp9.name = "vp9_p1_s7";
  vp9.codec = VideoBenchmarkCodec::kVp9;
  vp9.profile = VideoBenchmarkProfile::k1;
  vp9.encoder_speed = 7;
  vp9.bitrate_kbps = 3500;
  std::optional<base::DictValue> vp9_dict =
      BuildPipelineResultDict(settings, vp9, "x11", "desktop_clock",
                              webrtc::DesktopSize(640, 480), ok_result);
  ASSERT_TRUE(vp9_dict.has_value());
  EXPECT_EQ(vp9_dict->FindInt("profile"), 1);
  EXPECT_EQ(vp9_dict->FindInt("encoder_speed"), 7);
  EXPECT_FALSE(vp9_dict->contains("use_active_map"));
  EXPECT_EQ(vp9_dict->FindInt("target_bitrate_kbps"), 3500);
  EXPECT_TRUE(vp9_dict->contains("capture_latency"));

  // AV1 in full mode: emits all codec fields + both client latency dicts.
  settings.client_mode = VideoPipelineClientMode::kFullDecodeAndRender;
  VideoBenchmarkEncoderConfig av1;
  av1.name = "av1_p0_s10_am";
  av1.codec = VideoBenchmarkCodec::kAv1;
  av1.encoder_speed = 10;
  av1.use_active_map = true;
  std::optional<base::DictValue> av1_dict =
      BuildPipelineResultDict(settings, av1, "synthetic", "desktop_clock",
                              webrtc::DesktopSize(640, 480), ok_result);
  ASSERT_TRUE(av1_dict.has_value());
  EXPECT_EQ(av1_dict->FindInt("profile"), 0);
  EXPECT_EQ(av1_dict->FindInt("encoder_speed"), 10);
  EXPECT_EQ(av1_dict->FindBool("use_active_map"), true);
  EXPECT_TRUE(av1_dict->contains("client_yuv_to_rgb_latency"));
  const base::DictValue* render_lat =
      av1_dict->FindDict("client_render_latency");
  ASSERT_NE(render_lat, nullptr);
  EXPECT_DOUBLE_EQ(render_lat->FindDouble("mean_ms").value_or(0.0), 1.75);
}

TEST(VideoPipelineBenchmarkHelpersTest,
     RunSyntheticPipelineBenchmarkEmptyAndSmokeTest) {
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::MainThreadType::IO);

  PipelineBenchmarkSettings settings;
  settings.common.fps = 30.0;
  settings.client_mode = VideoPipelineClientMode::kTransportOnly;

  VideoBenchmarkEncoderConfig vp8;
  vp8.name = "vp8_p0";
  vp8.codec = VideoBenchmarkCodec::kVp8;

  std::vector<std::unique_ptr<webrtc::SharedDesktopFrame>> empty_frames;
  EXPECT_FALSE(RunSyntheticPipelineBenchmark(settings, vp8, "empty",
                                             webrtc::DesktopSize(128, 128),
                                             empty_frames)
                   .has_value());

  constexpr int kSmokeFrameCount = 10;
  std::vector<std::unique_ptr<webrtc::SharedDesktopFrame>> frames;
  const webrtc::DesktopSize size(128, 128);
  for (int i = 0; i < kSmokeFrameCount; ++i) {
    auto frame = std::make_unique<webrtc::BasicDesktopFrame>(size);
    *frame->GetFrameDataAtPos({i, 0}) = static_cast<uint8_t>(0x40 + i * 0x10);
    frame->mutable_updated_region()->SetRect(
        webrtc::DesktopRect::MakeSize(size));
    frames.push_back(webrtc::SharedDesktopFrame::Wrap(std::move(frame)));
  }

  std::optional<base::DictValue> result = RunSyntheticPipelineBenchmark(
      settings, vp8, "smoke", size, frames, base::Milliseconds(500));
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->FindStr("capturer"), "synthetic");
  EXPECT_EQ(result->FindStr("scenario"), "smoke");
  EXPECT_GE(result->FindInt("frames_captured").value_or(0), kSmokeFrameCount);
  EXPECT_GT(result->FindInt("frames_delivered").value_or(0), 0);
  EXPECT_GT(result->FindDouble("total_encoded_bytes").value_or(0.0), 0.0);
}

TEST(VideoPipelineBenchmarkHelpersTest,
     ResolveReportedCaptureSizePrefersCapturedFrameSize) {
  const webrtc::DesktopSize fallback(1920, 1080);
  VideoPipelineRunResult empty_result;
  EXPECT_TRUE(
      ResolveReportedCaptureSize(fallback, empty_result).equals(fallback));

  VideoPipelineRunResult captured_result;
  captured_result.last_captured_frame_size = webrtc::DesktopSize(2560, 1440);
  EXPECT_TRUE(ResolveReportedCaptureSize(fallback, captured_result)
                  .equals(webrtc::DesktopSize(2560, 1440)));
}

// Verifies that an action enqueued while an earlier action is pumping a
// nestable RunLoop is queued rather than executed re-entrantly, and runs
// immediately after the outer action completes.
TEST(SerializedWorkflowSchedulerTest,
     SerializesTimerFiringInsideNestedRunLoopWithoutReentrancyOrDrops) {
  base::test::TaskEnvironment task_environment;

  SerializedWorkflowScheduler scheduler;
  std::vector<std::string> events;
  int active_count = 0;
  int max_active_count = 0;

  scheduler.EnqueueAction(base::BindLambdaForTesting([&]() {
    ++active_count;
    max_active_count = std::max(max_active_count, active_count);
    events.push_back("action1_start");

    base::RunLoop nested_loop(base::RunLoop::Type::kNestableTasksAllowed);
    // Simulate a second phase timer firing while action 1 is still pumping its
    // nested RunLoop.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindLambdaForTesting([&]() {
          events.push_back("timer2_fired");
          scheduler.EnqueueAction(base::BindLambdaForTesting([&]() {
            ++active_count;
            max_active_count = std::max(max_active_count, active_count);
            events.push_back("action2_start");
            events.push_back("action2_end");
            --active_count;
          }));
        }));
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, nested_loop.QuitClosure());
    nested_loop.Run();

    events.push_back("action1_end");
    --active_count;
  }));

  EXPECT_EQ(max_active_count, 1);
  ASSERT_EQ(events.size(), 5u);
  EXPECT_EQ(events[0], "action1_start");
  EXPECT_EQ(events[1], "timer2_fired");
  EXPECT_EQ(events[2], "action1_end");
  EXPECT_EQ(events[3], "action2_start");
  EXPECT_EQ(events[4], "action2_end");
}

// Verifies that ScheduleDesktopWorkflowPhases fires all 5 workflow phases in
// chronological order before the duration timer triggers stop-and-drain, and
// records false-returning callbacks in had_action_failure().
TEST(SerializedWorkflowSchedulerTest,
     RunsDesktopWorkflowPhasesInOrderAndRecordsActionFailures) {
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);

  SerializedWorkflowScheduler scheduler;
  std::vector<std::string> log;
  std::optional<base::TimeDelta> observed_drain;

  scheduler.ScheduleDesktopWorkflowPhases(
      base::Seconds(10),
      base::BindRepeating(
          [](std::vector<std::string>* out, std::string_view scenario) -> bool {
            out->push_back("nav:" + std::string(scenario));
            return scenario != "chaos_stress";
          },
          &log),
      base::BindRepeating(
          [](std::vector<std::string>* out, double secs) -> bool {
            out->push_back(base::StringPrintf("pause:%.2f", secs));
            return true;
          },
          &log));
  scheduler.StartDurationTimer(
      base::Seconds(10), base::Milliseconds(250),
      base::BindOnce([](std::optional<base::TimeDelta>* out,
                        base::TimeDelta drain) { *out = drain; },
                     &observed_drain));

  task_environment.FastForwardBy(base::Seconds(10));

  ASSERT_EQ(log.size(), 5u);
  EXPECT_EQ(log[0], "nav:scroll_vertical");
  EXPECT_EQ(log[1], "pause:2.50");
  EXPECT_EQ(log[2], "nav:moving_window");
  EXPECT_EQ(log[3], "nav:chaos_stress");
  EXPECT_EQ(log[4], "nav:desktop_clock");
  EXPECT_TRUE(scheduler.had_action_failure());
  ASSERT_TRUE(observed_drain.has_value());
  EXPECT_EQ(*observed_drain, base::Milliseconds(250));
}

// Verifies that when the duration timer fires mid-action, queued follow-up
// phases are skipped (marking had_action_failure() true) and stop-and-drain
// executes only after the in-flight action unwinds.
TEST(SerializedWorkflowSchedulerTest,
     DurationTimerMidActionSkipsQueuedPhasesAndRunsStopAfterUnwind) {
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);

  SerializedWorkflowScheduler scheduler;
  std::vector<std::string> events;

  scheduler.StartDurationTimer(
      base::Milliseconds(50), base::Milliseconds(100),
      base::BindOnce(
          [](std::vector<std::string>* out, base::TimeDelta drain) {
            out->push_back(base::StringPrintf(
                "stop:%dms", static_cast<int>(drain.InMilliseconds())));
          },
          &events));

  scheduler.EnqueueAction(base::BindLambdaForTesting([&]() {
    events.push_back("inflight_start");
    scheduler.EnqueueAction(base::BindLambdaForTesting(
        [&]() { events.push_back("should_be_skipped"); }));
    // FastForwardBy pumps a nestable RunLoop that fires the 50 ms duration
    // timer while this outer action is still in flight.
    task_environment.FastForwardBy(base::Milliseconds(100));
    events.push_back("inflight_end");
  }));

  ASSERT_EQ(events.size(), 3u);
  EXPECT_EQ(events[0], "inflight_start");
  EXPECT_EQ(events[1], "inflight_end");
  EXPECT_EQ(events[2], "stop:100ms");
  EXPECT_TRUE(scheduler.had_action_failure());
}

// Verifies that pumping a genuinely nested RunLoop inside a scheduled phase
// timer callback past the run duration safely clears phase_timers_ (destroying
// the active timer), flags skipped phases, and runs stop-and-drain on unwind.
TEST(SerializedWorkflowSchedulerTest,
     NestedRunLoopInsidePhaseTimerDestroysTimersSafelyOnDurationElapsed) {
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);

  SerializedWorkflowScheduler scheduler;
  std::vector<std::string> events;

  scheduler.ScheduleDesktopWorkflowPhases(
      base::Seconds(10),
      base::BindLambdaForTesting([&](std::string_view scenario) -> bool {
        events.push_back("nav:" + std::string(scenario) + ":start");
        if (scenario == "scroll_vertical") {
          // Pump a genuinely nested RunLoop inside the 20% phase timer's
          // callback until past the 10 s duration so later phase timers queue
          // and OnDurationElapsed() destroys all phase_timers_ (including the
          // active timer) before this action unwinds.
          base::RunLoop nested_loop(base::RunLoop::Type::kNestableTasksAllowed);
          base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
              FROM_HERE, nested_loop.QuitClosure(), base::Seconds(9));
          nested_loop.Run();
        }
        events.push_back("nav:" + std::string(scenario) + ":end");
        return true;
      }),
      base::BindLambdaForTesting(
          [&](double /*benchmark_time_seconds*/) -> bool {
            events.push_back("pause");
            return true;
          }));
  scheduler.StartDurationTimer(
      base::Seconds(10), base::Milliseconds(250),
      base::BindLambdaForTesting([&](base::TimeDelta drain) {
        events.push_back(base::StringPrintf(
            "stop:%dms", static_cast<int>(drain.InMilliseconds())));
      }));

  task_environment.FastForwardBy(base::Seconds(2));

  ASSERT_EQ(events.size(), 3u);
  EXPECT_EQ(events[0], "nav:scroll_vertical:start");
  EXPECT_EQ(events[1], "nav:scroll_vertical:end");
  EXPECT_EQ(events[2], "stop:250ms");
  EXPECT_TRUE(scheduler.had_action_failure());
}

// Verifies that when the final workflow phase (desktop_clock at 85% of
// duration, with zero subsequent phases queued or unfired) overruns the
// duration deadline, had_action_failure() is set and stop-and-drain runs after
// the in-flight phase unwinds.
TEST(SerializedWorkflowSchedulerTest,
     InFlightFinalPhasePastDurationMarksActionFailure) {
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);

  SerializedWorkflowScheduler scheduler;
  std::vector<std::string> events;

  scheduler.ScheduleDesktopWorkflowPhases(
      base::Seconds(10),
      base::BindLambdaForTesting([&](std::string_view scenario) -> bool {
        events.push_back("nav:" + std::string(scenario));
        if (scenario == "desktop_clock") {
          // Pump a nested RunLoop past the 10 s duration from the final phase
          // so no queued or unfired phases remain when OnDurationElapsed runs.
          base::RunLoop nested_loop(base::RunLoop::Type::kNestableTasksAllowed);
          base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
              FROM_HERE, nested_loop.QuitClosure(), base::Seconds(2));
          nested_loop.Run();
        }
        return true;
      }),
      base::BindLambdaForTesting(
          [&](double /*benchmark_time_seconds*/) -> bool {
            events.push_back("pause");
            return true;
          }));
  scheduler.StartDurationTimer(
      base::Seconds(10), base::Milliseconds(250),
      base::BindLambdaForTesting([&](base::TimeDelta drain) {
        events.push_back(base::StringPrintf(
            "stop:%dms", static_cast<int>(drain.InMilliseconds())));
      }));

  task_environment.FastForwardBy(base::Seconds(9));

  ASSERT_EQ(events.size(), 6u);
  EXPECT_EQ(events[0], "nav:scroll_vertical");
  EXPECT_EQ(events[1], "pause");
  EXPECT_EQ(events[2], "nav:moving_window");
  EXPECT_EQ(events[3], "nav:chaos_stress");
  EXPECT_EQ(events[4], "nav:desktop_clock");
  EXPECT_EQ(events[5], "stop:250ms");
  EXPECT_TRUE(scheduler.had_action_failure());
}

}  // namespace

}  // namespace remoting::test
