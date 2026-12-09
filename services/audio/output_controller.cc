// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/audio/output_controller.h"

#include <inttypes.h>
#include <stdio.h>

#include <algorithm>
#include <string>
#include <utility>

#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/dcheck_is_on.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/numerics/safe_conversions.h"
#include "base/power_monitor/power_monitor.h"
#include "base/strings/stringprintf.h"
#include "base/strings/to_string.h"
#include "base/threading/platform_thread.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "media/audio/audio_device_description.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_timestamp_helper.h"
#include "media/base/media_switches.h"
#include "media/media_buildflags.h"
#include "services/audio/device_listener_output_stream.h"

namespace audio {

namespace {

// Requests data before reading in OutputController::OnMoreData, which may
// reduce audio output latency but may increase the probability of audio
// glitches.
BASE_FEATURE(kAudioOutputControllerRequestBeforeRead,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Time in seconds between two successive measurements of audio power levels.
constexpr base::TimeDelta kPowerMonitorLogInterval = base::Seconds(15);

// Maximum time since the last `power_monitor_.Scan()` call before the cached
// power reading is considered stale and silence is reported instead.
constexpr base::TimeDelta kPowerMonitorStaleThreshold = base::Seconds(1);

// Time in seconds between two successive glitch stat logs.
constexpr base::TimeDelta kGlitchStatsLogInterval = base::Seconds(15);

const char* StateToString(OutputController::State state) {
  switch (state) {
    case OutputController::kEmpty:
      return "empty";
    case OutputController::kCreated:
      return "created";
    case OutputController::kPlaying:
      return "playing";
    case OutputController::kPaused:
      return "paused";
    case OutputController::kClosed:
      return "closed";
    case OutputController::kError:
      return "error";
  }
  return "unknown";
}

const char* ErrorTypeToString(
    media::AudioOutputStream::AudioSourceCallback::ErrorType type) {
  switch (type) {
    case media::AudioOutputStream::AudioSourceCallback::ErrorType::kUnknown:
      return "Unknown";
    case media::AudioOutputStream::AudioSourceCallback::ErrorType::
        kDeviceChange:
      return "DeviceChange";
  }
  return "Invalid";
}

bool ShouldMonitorAudioLevels() {
#if BUILDFLAG(IS_IOS)
  return false;
#else
  return true;
#endif
}

}  // namespace

OutputController::ErrorStatisticsTracker::ErrorStatisticsTracker(
    OutputController* controller)
    : controller_(controller),
      start_time_(base::TimeTicks::Now()),
      last_periodic_log_time_(start_time_),
      on_more_io_data_called_(0),
      task_runner_(base::SingleThreadTaskRunner::GetCurrentDefault()) {
  weak_this_ = weak_ptr_factory_.GetWeakPtr();
  // WedgeCheck() will look to see if |on_more_io_data_called_| is true after
  // the timeout expires and log this as a UMA stat. If the stream is
  // paused/closed before the timer fires, nothing is logged.
  wedge_timer_.Start(FROM_HERE, base::Seconds(5), this,
                     &ErrorStatisticsTracker::WedgeCheck);
}

OutputController::ErrorStatisticsTracker::~ErrorStatisticsTracker() {
  base::TimeTicks now = base::TimeTicks::Now();
  const base::TimeDelta duration = now - start_time_;
  UMA_HISTOGRAM_LONG_TIMES("Media.OutputStreamDuration", duration);
  UMA_HISTOGRAM_BOOLEAN("Media.AudioOutputController.CallbackError",
                        error_during_callback_);
  if (controller_) {
    LogGlitchStats("StopStream", now, /*post_to_task_runner=*/false);
    controller_->SendLogMessage(
        base::StringPrintf("StopStream => (error_during_callback=%s)",
                           base::ToString(error_during_callback_).c_str()));
  }
}

void OutputController::ErrorStatisticsTracker::RegisterError() {
  error_during_callback_ = true;
}

void OutputController::ErrorStatisticsTracker::OnMoreDataCalled(
    const media::AudioGlitchInfo& glitch_info) {
  glitch_info_ += glitch_info;
  // Indicate that we haven't wedged (at least not indefinitely, WedgeCheck()
  // may have already fired if OnMoreData() took an abnormal amount of time).
  // Since this thread is the only writer of |on_more_io_data_called_| once the
  // thread starts, it's safe to compare and then increment.
  if (on_more_io_data_called_.IsZero())
    on_more_io_data_called_.Increment();

  base::TimeTicks now = base::TimeTicks::Now();
  if (controller_ && now - last_periodic_log_time_ >= kGlitchStatsLogInterval) {
    last_periodic_log_time_ = now;
    LogGlitchStats("OnMoreData", now, /*post_to_task_runner=*/true);
  }
}

void OutputController::ErrorStatisticsTracker::WedgeCheck() {
  UMA_HISTOGRAM_BOOLEAN("Media.AudioOutputControllerPlaybackStartupSuccess",
                        on_more_io_data_called_.IsOne());
  if (on_more_io_data_called_.IsOne()) {
    if (controller_)
      controller_->SendLogMessage("WedgeCheck => (stream is alive)");
  }
}
void OutputController::ErrorStatisticsTracker::LogGlitchStats(
    const char* call_name,
    base::TimeTicks now,
    bool post_to_task_runner) {
  const base::TimeDelta total_duration = now - start_time_;
  const double glitch_percentage =
      total_duration.is_zero()
          ? 0
          : glitch_info_.duration.InSecondsF() / total_duration.InSecondsF();
  if (!post_to_task_runner) {
    DCHECK(task_runner_->BelongsToCurrentThread());
    DoLogGlitchStats(call_name, total_duration, glitch_info_,
                     glitch_percentage);
    return;
  }
  task_runner_->PostTask(
      FROM_HERE, base::BindOnce(&ErrorStatisticsTracker::DoLogGlitchStats,
                                weak_this_, call_name, total_duration,
                                glitch_info_, glitch_percentage));
}

void OutputController::ErrorStatisticsTracker::DoLogGlitchStats(
    const char* call_name,
    base::TimeDelta total_duration,
    media::AudioGlitchInfo glitch_info,
    double glitch_percentage) {
  controller_->SendLogMessage(
      base::StringPrintf("%s => (duration=%" PRId64 " sec)", call_name,
                         total_duration.InSeconds()));
  controller_->SendLogMessage(base::StringPrintf(
      "%s => (glitches=[%s], glitch_percentage=%.3f%%)", call_name,
      glitch_info.ToString().c_str(), glitch_percentage * 100));
}

OutputController::OutputController(
    media::AudioManager* audio_manager,
    EventHandler* handler,
    const media::AudioParameters& params,
    const std::string& output_device_id,
    SyncReader* sync_reader,
    ManagedDeviceOutputStreamCreateCallback
        managed_device_output_stream_create_callback)
    : id_(base::UnguessableToken::Create()),
      audio_manager_(audio_manager),
      params_(params),
      managed_device_output_stream_create_callback_(
          std::move(managed_device_output_stream_create_callback)),
      handler_(handler),
      task_runner_(audio_manager->GetTaskRunner()),
      construction_time_(base::TimeTicks::Now()),
      output_device_id_(output_device_id),
      stream_(nullptr),
      disable_local_output_(false),
      volume_(1.0),
      state_(kEmpty),
      sync_reader_(sync_reader),
      power_monitor_(params.sample_rate(),
                     base::Milliseconds(std::to_underlying(
                         kPowerMeasurementTimeConstantMillis))),
      request_before_read_(base::FeatureList::IsEnabled(
          kAudioOutputControllerRequestBeforeRead)),
      will_monitor_audio_levels_(ShouldMonitorAudioLevels()) {
  DCHECK(audio_manager);
  DCHECK(handler_);
  DCHECK(sync_reader_);
  DCHECK(task_runner_);
}

OutputController::~OutputController() {
  DCHECK(task_runner_->BelongsToCurrentThread());
  DCHECK_EQ(kClosed, state_);
  DCHECK_EQ(nullptr, stream_);
#if DCHECK_IS_ON()
  {
    base::AutoLock lock(snooper_lock_);
    DCHECK(snoopers_.empty());
  }
#endif
  UMA_HISTOGRAM_LONG_TIMES("Media.AudioOutputController.LifeTime",
                           base::TimeTicks::Now() - construction_time_);
}

bool OutputController::CreateStream() {
  DCHECK(task_runner_->BelongsToCurrentThread());
  SCOPED_UMA_HISTOGRAM_TIMER("Media.AudioOutputController.CreateTime");
  SendLogMessage(
      base::StringPrintf("%s([state=%s])", __func__, StateToString(state_)));
  RecreateStream(RecreateReason::INITIAL_STREAM);
  SendLogMessage(
      base::StringPrintf("%s => (state=%s)", __func__, StateToString(state_)));
  return state_ == kCreated;
}

// static
void OutputController::ReportStreamCreationUma(
    OutputController::RecreateReason reason,
    StreamCreationResult result) {
  switch (reason) {
    case RecreateReason::INITIAL_STREAM:
      UMA_HISTOGRAM_ENUMERATION(
          "Media.AudioOutputController."
          "ProxyStreamCreationResultForDeviceChange",
          result);
      return;
    case RecreateReason::DEVICE_CHANGE:
      UMA_HISTOGRAM_ENUMERATION(
          "Media.AudioOutputController.ProxyStreamCreationResult", result);
      return;
    case RecreateReason::LOCAL_OUTPUT_TOGGLE:
      return;  // Not counted in UMAs.
  }
  return;
}

// static
const char* OutputController::RecreateReasonToString(
    OutputController::RecreateReason reason) {
  switch (reason) {
    case RecreateReason::INITIAL_STREAM:
      return "INITIAL_STREAM";
    case RecreateReason::DEVICE_CHANGE:
      return "DEVICE_CHANGE";
    case RecreateReason::LOCAL_OUTPUT_TOGGLE:
      return "LOCAL_OUTPUT_TOGGLE";
  }
  return "Invalid";
}

void OutputController::RecreateStream(OutputController::RecreateReason reason) {
  DCHECK(task_runner_->BelongsToCurrentThread());
  TRACE_EVENT1("audio", "OutputController::RecreateStream", "reason",
               RecreateReasonToString(reason));

  std::string device_name = audio_manager_->GetDeviceNameFromCache(
      output_device_id_, /*is_input=*/false);
  SendLogMessage(base::StringPrintf(
      "RecreateStream({reason=%s}, {device_name=%s}, "
      "{params=[%s]}, [state=%s])",
      RecreateReasonToString(reason), device_name.c_str(),
      params_.AsHumanReadableString().c_str(), StateToString(state_)));

  // Close() can be called before Create() is executed.
  if (state_ == kClosed)
    return;

  StopCloseAndClearStream();
  DCHECK_EQ(kEmpty, state_);

  if (params_.IsBitstreamFormat() &&
      (disable_local_output_ ||
       base::CommandLine::ForCurrentProcess()->HasSwitch(
           switches::kDisableAudioOutput))) {
    if (!fake_bitstream_bus_) {
      fake_bitstream_bus_ = media::AudioBus::Create(params_);
    }
  } else {
    fake_bitstream_bus_.reset();
  }

  if (disable_local_output_) {
    TRACE_EVENT0("audio", "OutputController::RecreateStream_FakeAllocation");
    SendLogMessage(base::StringPrintf(
        "%s => (WARNING: local output disabled, using a fake stream)",
        __func__));
    // Create a fake AudioOutputStream that will continue pumping the audio
    // data, but does not play it out anywhere. Pumping the audio data is
    // necessary because video playback is synchronized to the audio stream and
    // will freeze otherwise.
    media::AudioParameters mute_params = params_;
    mute_params.set_format(media::AudioParameters::AUDIO_FAKE);
    stream_ = audio_manager_->MakeAudioOutputStream(
        mute_params, std::string(),
        /*log_callback, not used*/ base::DoNothing());
  } else if (managed_device_output_stream_create_callback_) {
    TRACE_EVENT0("audio", "OutputController::RecreateStream_ManagedAllocation");
    stream_ = managed_device_output_stream_create_callback_.Run(
        output_device_id_, params_,
        base::BindRepeating(&OutputController::ProcessDeviceChange,
                            base::Unretained(this)));
  } else {
    TRACE_EVENT0("audio", "OutputController::RecreateStream_ProxyAllocation");
    media::AudioOutputStream* stream =
        audio_manager_->MakeAudioOutputStreamProxy(params_, output_device_id_);
    if (stream) {
      // ProcessDeviceChange must close |stream_|.
      stream_ = new DeviceListenerOutputStream(
          audio_manager_, stream,
          base::BindRepeating(&OutputController::ProcessDeviceChange,
                              base::Unretained(this)));
    }
  }

  if (!stream_) {
    SendLogMessage(base::StringPrintf(
        "%s => (ERROR: failed to create output stream)", __func__));
    state_ = kError;
    ReportStreamCreationUma(reason, StreamCreationResult::kCreateFailed);
    handler_->OnControllerError();
    return;
  }

  bool open_success = false;
  {
    TRACE_EVENT0("audio", "OutputController::RecreateStream_Open");
    open_success = stream_->Open();
  }

  if (!open_success) {
    SendLogMessage(base::StringPrintf(
        "%s => (ERROR: failed to open the created output stream)", __func__));
    StopCloseAndClearStream();
    state_ = kError;
    ReportStreamCreationUma(reason, StreamCreationResult::kOpenFailed);
    handler_->OnControllerError();
    return;
  }

  // Finally set the state to kCreated. Note that, it is possible that the
  // stream is fake in this state due to the fallback mechanism in the audio
  // output dispatcher which falls back to a fake stream if audio parameters
  // are invalid or if a physical stream can't be opened for some reason.
  state_ = kCreated;
  ReportStreamCreationUma(reason, StreamCreationResult::kOk);

  // We have successfully opened the stream. Set the initial volume.
  stream_->SetVolume(volume_);
}

void OutputController::Play() {
  DCHECK(task_runner_->BelongsToCurrentThread());
  SCOPED_UMA_HISTOGRAM_TIMER("Media.AudioOutputController.PlayTime");
  TRACE_EVENT0("audio", "OutputController::Play");
  SendLogMessage(
      base::StringPrintf("%s([state=%s])", __func__, StateToString(state_)));

  // We can start from created or paused state.
  if (state_ != kCreated && state_ != kPaused)
    return;

  StartStream();
}

void OutputController::StartStream() {
  DCHECK(task_runner_->BelongsToCurrentThread());
  SCOPED_UMA_HISTOGRAM_TIMER("Media.AudioOutputController.StartStreamTime");
  TRACE_EVENT0("audio", "OutputController::StartStream");
  DCHECK(state_ == kCreated || state_ == kPaused);

  if (!request_before_read_) {
    // Ask for first packet.
    sync_reader_->RequestMoreData(base::TimeDelta(), base::TimeTicks(), {});
  }

  state_ = kPlaying;
  SendLogMessage(
      base::StringPrintf("%s => (state=%s)", __func__, StateToString(state_)));

  if (will_monitor_audio_levels_) {
    last_audio_level_log_time_ = base::TimeTicks::Now();
  }

  stats_tracker_.emplace(this);

  stream_->Start(this);

  handler_->OnControllerPlaying();
}

void OutputController::StopStream() {
  DCHECK(task_runner_->BelongsToCurrentThread());
  SCOPED_UMA_HISTOGRAM_TIMER("Media.AudioOutputController.StopStreamTime");
  TRACE_EVENT0("audio", "OutputController::StopStream");

  if (state_ == kPlaying) {
    stream_->Stop();
    // Destructor of ErrorStatisticsTracker also adds a log message.
    stats_tracker_.reset();

    if (will_monitor_audio_levels_) {
      LogAudioPowerLevel(__func__);
    }

    // A stopped stream is silent, and power_montior_.Scan() is no longer being
    // called; so we must reset the power monitor.
    power_monitor_.Reset();
    {
      base::AutoLock lock(power_lock_);
      last_power_monitor_scan_time_ = base::TimeTicks();
    }

    state_ = kPaused;
  }
}

void OutputController::Pause() {
  DCHECK(task_runner_->BelongsToCurrentThread());
  SCOPED_UMA_HISTOGRAM_TIMER("Media.AudioOutputController.PauseTime");
  TRACE_EVENT0("audio", "OutputController::Pause");
  SendLogMessage(
      base::StringPrintf("%s([state=%s])", __func__, StateToString(state_)));

  StopStream();

  if (state_ != kPaused) {
    return;
  }

  handler_->OnControllerPaused();
  SendLogMessage(
      base::StringPrintf("%s => (state=%s)", __func__, StateToString(state_)));
}

void OutputController::Flush() {
  DCHECK(task_runner_->BelongsToCurrentThread());
  TRACE_EVENT0("audio", "OutputController::Flush");
  SendLogMessage(
      base::StringPrintf("%s([state=%s])", __func__, StateToString(state_)));

  if (state_ == kPlaying) {
    handler_->OnControllerError();
    return;
  }

  if (stream_) {
    stream_->Flush();
  }
  SendLogMessage(
      base::StringPrintf("%s => (state=%s)", __func__, StateToString(state_)));
}

void OutputController::Close() {
  DCHECK(task_runner_->BelongsToCurrentThread());
  SCOPED_UMA_HISTOGRAM_TIMER("Media.AudioOutputController.CloseTime");
  TRACE_EVENT0("audio", "OutputController::Close");
  SendLogMessage(
      base::StringPrintf("%s([state=%s])", __func__, StateToString(state_)));

  if (state_ != kClosed) {
    StopCloseAndClearStream();
    sync_reader_->Close();
    state_ = kClosed;
  }
  SendLogMessage(
      base::StringPrintf("%s => (state=%s)", __func__, StateToString(state_)));
}

void OutputController::SetVolume(double volume) {
  DCHECK(task_runner_->BelongsToCurrentThread());
  SendLogMessage(base::StringPrintf("%s({volume=%.2f} [state=%s])", __func__,
                                    volume, StateToString(state_)));

  // Saves the volume to a member first. We may not be able to set the volume
  // right away but when the stream is created we'll set the volume.
  volume_ = volume;

  switch (state_) {
    case kCreated:
    case kPlaying:
    case kPaused:
      stream_->SetVolume(volume_);
      break;
    default:
      break;
  }
}

int OutputController::OnMoreData(base::TimeDelta delay,
                                 base::TimeTicks delay_timestamp,
                                 const media::AudioGlitchInfo& glitch_info,
                                 media::AudioBus* dest) {
  return OnMoreData(delay, delay_timestamp, glitch_info, dest, false);
}

int OutputController::OnMoreData(base::TimeDelta delay,
                                 base::TimeTicks delay_timestamp,
                                 const media::AudioGlitchInfo& glitch_info,
                                 media::AudioBus* dest,
                                 bool is_mixing) {
  TRACE_EVENT("audio", "OutputController::OnMoreData", "this",
              static_cast<void*>(this), "delay_timestamp (ms)",
              (delay_timestamp - base::TimeTicks()).InMillisecondsF(),
              "playout_delay (ms)", delay.InMillisecondsF());
  glitch_info.MaybeAddTraceEvent();

  stats_tracker_->OnMoreDataCalled(glitch_info);

  if (request_before_read_) {
    sync_reader_->RequestMoreData(delay, delay_timestamp, glitch_info);
  }

  // When local output is disabled (muting or `--disable-audio-output`), a
  // `FakeAudioOutputStream` pumps `OnMoreData()` with an `AUDIO_FAKE` (PCM)
  // `AudioBus`. Substitute `fake_bitstream_bus_` so `SyncReader::Read()` and
  // the delay math below still receive a bitstream `AudioBus`.
  if (params_.IsBitstreamFormat() && !dest->is_bitstream_format()) {
    CHECK(fake_bitstream_bus_);
    dest = fake_bitstream_bus_.get();
  }

  const bool received_data = sync_reader_->Read(dest, is_mixing);

  const base::TimeTicks reference_time = delay_timestamp + delay;

  if (!dest->is_bitstream_format()) {
    base::AutoLock lock(snooper_lock_);
    if (!snoopers_.empty()) {
      TRACE_EVENT1("audio", "OutputController::BroadcastDataToSnoopers",
                   "reference_time (ms)",
                   (reference_time - base::TimeTicks()).InMillisecondsF());
      for (Snooper* snooper : snoopers_) {
        snooper->OnData(*dest, reference_time, volume_);
      }
    }
  }

  const int frames =
      dest->is_bitstream_format() ? dest->GetBitstreamFrames() : dest->frames();
  if (!request_before_read_) {
    delay += media::AudioTimestampHelper::FramesToTime(frames,
                                                       params_.sample_rate());

    sync_reader_->RequestMoreData(delay, delay_timestamp, glitch_info);
  }

#if !BUILDFLAG(ENABLE_PASSTHROUGH_AUDIO_CODECS)
  constexpr bool is_bitstream = false;
#else
  const bool is_bitstream = params_.IsBitstreamFormat();
#endif

  // Skip scanning `dest` when it's zero'ed to due to timeout glitches. This
  // gives more accurate results from `power_monitor_`.
  if (will_monitor_audio_levels_ && received_data && !is_bitstream) {
    // Note: this code path should never be hit when using bitstream streams.
    // Scan doesn't expect compressed audio, so it may go out of bounds trying
    // to read |frames| frames of PCM data.
    CHECK(!params_.IsBitstreamFormat());
    power_monitor_.Scan(*dest, frames);

    const auto now = base::TimeTicks::Now();
    {
      base::AutoLock lock(power_lock_);
      last_power_monitor_scan_time_ = now;
    }
    if ((now - last_audio_level_log_time_) > kPowerMonitorLogInterval) {
      LogAudioPowerLevel(__func__);
      last_audio_level_log_time_ = now;
    }
  }

  return frames;
}

void OutputController::SendLogMessage(const std::string& message) {
  if (!handler_) {
    return;
  }
  handler_->OnLog(base::StringPrintf("AOC::%s [id=%s]", message.c_str(),
                                     id_.ToString().c_str()));
}

void OutputController::LogAudioPowerLevel(const char* call_name) {
  std::pair<float, bool> power_and_clip =
      power_monitor_.ReadCurrentPowerAndClip();
  SendLogMessage(base::StringPrintf("%s => (average audio level=%.2f dBFS)",
                                    call_name, power_and_clip.first));
}

void OutputController::OnError(ErrorType type) {
  DCHECK(task_runner_->BelongsToCurrentThread());
  SendLogMessage(base::StringPrintf("%s({type=%s} [state=%s])", __func__,
                                    ErrorTypeToString(type),
                                    StateToString(state_)));
  TRACE_EVENT1("audio", "OutputController::OnError", "type",
               ErrorTypeToString(type));
  DLOG(ERROR) << "OutputController::OnError";
  if (state_ != kClosed) {
    if (stats_tracker_)
      stats_tracker_->RegisterError();
    handler_->OnControllerError();
  }
}

void OutputController::StopCloseAndClearStream() {
  DCHECK(task_runner_->BelongsToCurrentThread());
  TRACE_EVENT0("audio", "OutputController::StopCloseAndClearStream");

  // Allow calling unconditionally and bail if we don't have a stream_ to close.
  if (stream_) {
    StopStream();
    stream_->Close();
    stream_ = nullptr;
  }

  state_ = kEmpty;
}

const media::AudioParameters& OutputController::GetAudioParameters() const {
  return params_;
}

void OutputController::StartSnooping(Snooper* snooper) {
  DCHECK(task_runner_->BelongsToCurrentThread());
  DCHECK(snooper);

  // The list will only update on this thread, and only be read on the realtime
  // audio thread.
  base::AutoLock lock(snooper_lock_);
  DCHECK(!std::ranges::contains(snoopers_, snooper));
  snoopers_.push_back(snooper);
}

void OutputController::StopSnooping(Snooper* snooper) {
  DCHECK(task_runner_->BelongsToCurrentThread());

  // The list will only update on this thread, and only be read on the realtime
  // audio thread.
  // We also don't care about ordering, so swap and pop rather than erase.
  base::AutoLock lock(snooper_lock_);
  const auto it = std::ranges::find(snoopers_, snooper);
  CHECK(it != snoopers_.end());
  *it = snoopers_.back();
  snoopers_.pop_back();
}

void OutputController::StartMuting() {
  DCHECK(task_runner_->BelongsToCurrentThread());
  SendLogMessage(
      base::StringPrintf("%s([state=%s])", __func__, StateToString(state_)));

  if (!disable_local_output_) {
    ToggleLocalOutput();
  }
}

void OutputController::StopMuting() {
  DCHECK(task_runner_->BelongsToCurrentThread());
  SendLogMessage(
      base::StringPrintf("%s([state=%s])", __func__, StateToString(state_)));

  if (disable_local_output_) {
    ToggleLocalOutput();
  }
}

void OutputController::ToggleLocalOutput() {
  DCHECK(task_runner_->BelongsToCurrentThread());
  SCOPED_UMA_HISTOGRAM_TIMER(
      "Media.AudioOutputController.ToggleLocalOutputTime");

  disable_local_output_ = !disable_local_output_;

  SendLogMessage(base::StringPrintf(
      "%s({disable_local_output=%s} [state=%s])", __func__,
      base::ToString(disable_local_output_).c_str(), StateToString(state_)));

  // If there is an active |stream_|, close it and re-create either: 1) a fake
  // stream to prevent local audio output, or 2) a normal AudioOutputStream.
  if (stream_) {
    const bool restore_playback = (state_ == kPlaying);
    RecreateStream(RecreateReason::LOCAL_OUTPUT_TOGGLE);
    if (state_ == kCreated && restore_playback)
      StartStream();
  }
}

void OutputController::ProcessDeviceChange() {
  DCHECK(task_runner_->BelongsToCurrentThread());
  const base::TimeTicks start_time = base::TimeTicks::Now();
  SendLogMessage(
      base::StringPrintf("%s([state=%s])", __func__, StateToString(state_)));
  TRACE_EVENT0("audio", "OutputController::ProcessDeviceChange");

  DCHECK(!disable_local_output_);

  // TODO(dalecurtis): Notify the renderer side that a device change has
  // occurred.  Currently querying the hardware information here will lead to
  // crashes on OSX.  See http://crbug.com/158170.

  const bool restore_playback = (state_ == kPlaying);
  RecreateStream(RecreateReason::DEVICE_CHANGE);
  if (state_ == kCreated && restore_playback)
    StartStream();

  // Device changes can coincide with system sleep/wake (e.g. closing a laptop
  // lid or unplugging a dock). Field traces show that ProcessDeviceChange can
  // start just before suspend or after suspend has already been initiated (e.g.
  // during a ThreadController::Suspended interval), freezing the audio thread
  // mid-operation until the machine resumes.
  //
  // Because TimeTicks advances during sleep, the elapsed duration accumulates
  // the entire sleep period. Comparing GetLastSystemResumeTime() > `start_time`
  // detects that the operation spanned a suspend/resume cycle:
  // - If still suspended, GetLastSystemResumeTime() returns TimeTicks::Max().
  // - Once resumed, it returns the wake timestamp (which is > `start_time`).
  // - If no system suspend/resume was observed, it returns an empty time.
  bool was_suspended = false;
  if (base::PowerMonitor::GetInstance()->IsInitialized()) {
    was_suspended =
        base::PowerMonitor::GetInstance()->GetLastSystemResumeTime() >
        start_time;
  }

  // Record execution latency excluding intervals where the machine entered
  // system sleep / suspend.
  const base::TimeDelta elapsed = base::TimeTicks::Now() - start_time;
  if (!was_suspended) {
    base::UmaHistogramMediumTimes(
        "Media.AudioOutputController.ProcessDeviceChangeTime2", elapsed);
  }
}

std::pair<float, bool> OutputController::ReadCurrentPowerAndClip() {
  DCHECK(will_monitor_audio_levels_);
  base::TimeTicks last_scan;
  {
    base::AutoLock lock(power_lock_);
    last_scan = last_power_monitor_scan_time_;
  }
  const base::TimeDelta stale_threshold =
      std::max(params_.GetBufferDuration() * 2, kPowerMonitorStaleThreshold);
  if (last_scan.is_null() ||
      (base::TimeTicks::Now() - last_scan) > stale_threshold) {
    return {media::AudioPowerMonitor::zero_power(), false};
  }
  return power_monitor_.ReadCurrentPowerAndClip();
}

void OutputController::SwitchAudioOutputDeviceId(
    const std::string& new_output_device_id) {
  DCHECK(task_runner_->BelongsToCurrentThread());
  if (output_device_id_ == new_output_device_id) {
    return;
  }

  output_device_id_ = new_output_device_id;
  ProcessDeviceChange();
}

}  // namespace audio
