// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_TEST_VIDEO_PIPELINE_BENCHMARK_HELPERS_H_
#define REMOTING_TEST_VIDEO_PIPELINE_BENCHMARK_HELPERS_H_

#include <cstddef>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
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

// Returns `result.last_captured_frame_size` when non-empty, otherwise
// `fallback_size`. Ensures reported dimensions reflect actual captured display
// frames even in transport-only mode where the sink renderer is 2x2.
webrtc::DesktopSize ResolveReportedCaptureSize(
    const webrtc::DesktopSize& fallback_size,
    const VideoPipelineRunResult& result);

// Serializes timed browser workflow actions and the final stop-and-drain
// callback on a single sequence. Because synchronous CDP actions pump a
// nestable `base::RunLoop`, a later phase timer or duration timer can fire
// while an earlier action is still in flight; queuing guarantees zero
// re-entrancy and preserves phases that fire while another action is active.
// If the run duration elapses while an action is still in flight or phases
// remain queued or unfired, remaining phases are skipped, an error is logged,
// and `had_action_failure()` is set to true. Each instance is single-use: once
// stopped by `CancelAll()` or duration expiry, it must not be rescheduled.
class SerializedWorkflowScheduler {
 public:
  using NavigateCallback = base::RepeatingCallback<bool(std::string_view)>;
  using PauseCallback = base::RepeatingCallback<bool(double)>;

  SerializedWorkflowScheduler();
  SerializedWorkflowScheduler(const SerializedWorkflowScheduler&) = delete;
  SerializedWorkflowScheduler& operator=(const SerializedWorkflowScheduler&) =
      delete;
  ~SerializedWorkflowScheduler();

  // Enqueues `action` for serialized FIFO execution. If another action is
  // currently running (e.g., inside a nested RunLoop), `action` executes
  // immediately after the in-flight action unwinds.
  void EnqueueAction(base::OnceClosure action);

  // Schedules the `desktop_workflow` live browser phases across `duration`
  // (20% scroll_vertical, 45% pause, 55% moving_window, 75% chaos_stress,
  // 85% desktop_clock). `duration` must be positive and finite, both callbacks
  // must be non-null, and the scheduler must not already be stopped.
  void ScheduleDesktopWorkflowPhases(base::TimeDelta duration,
                                     NavigateCallback navigate_cb,
                                     PauseCallback pause_cb);

  // Schedules `stop_and_drain(drain_delay)` at `duration`. Must be called at
  // most once before the scheduler is stopped, with a non-null callback. When
  // it fires, cancels any unfired/queued phase actions (recording an error in
  // `had_action_failure()` if an action is still in flight or any phases were
  // skipped) and invokes `stop_and_drain` once any in-flight action finishes.
  void StartDurationTimer(
      base::TimeDelta duration,
      base::TimeDelta drain_delay,
      VideoPipelineRunner::StopAndDrainCallback stop_and_drain);

  // Stops all timers and clears any queued actions.
  // - If `stop_and_drain` has not run yet, dropping it triggers
  //   `StopCallbackGuard` in `video_pipeline_runner.cc`, ending the recording
  //   window immediately with no drain (a mid-run cancel yields a truncated run
  //   with `session_failed == false`).
  // - Permanently marks the scheduler stopped (`stop_requested_`), so later
  //   `EnqueueAction()` calls on this instance are ignored.
  void CancelAll();

  bool had_action_failure() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return had_action_failure_;
  }

 private:
  // Cancels remaining phase timers and queued actions (recording a failure if
  // an action is still in flight or any phases were skipped) and schedules
  // `stop_and_drain(drain_delay)` once any in-flight action finishes.
  void OnDurationElapsed(
      base::TimeDelta drain_delay,
      VideoPipelineRunner::StopAndDrainCallback stop_and_drain);

  // Executes queued actions in FIFO order without re-entrancy, then invokes
  // `pending_stop_action_` if the run duration elapsed while draining.
  void DrainQueue();

  SEQUENCE_CHECKER(sequence_checker_);
  bool running_action_ = false;
  bool stop_requested_ = false;
  bool had_action_failure_ = false;
  std::deque<base::OnceClosure> pending_actions_;
  base::OnceClosure pending_stop_action_;
  std::vector<std::unique_ptr<base::OneShotTimer>> phase_timers_;
  base::OneShotTimer duration_timer_;
};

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
