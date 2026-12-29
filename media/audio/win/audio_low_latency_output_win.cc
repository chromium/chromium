// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/audio/win/audio_low_latency_output_win.h"

#include <objbase.h>

#include <Functiondiscoverykeys_devpkey.h>
#include <audiopolicy.h>
#include <inttypes.h>

#include <algorithm>
#include <climits>
#include <cmath>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/metrics/histogram.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/bind_post_task.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "base/trace_event/typed_macros.h"
#include "media/audio/audio_device_description.h"
#include "media/audio/win/audio_manager_win.h"
#include "media/audio/win/audio_session_event_listener_win.h"
#include "media/audio/win/avrt_wrapper_win.h"
#include "media/audio/win/core_audio_util_win.h"
#include "media/base/amplitude_peak_detector.h"
#include "media/base/audio_bus.h"
#include "media/base/audio_glitch_info.h"
#include "media/base/audio_sample_types.h"
#include "media/base/audio_timestamp_helper.h"
#include "media/base/limits.h"
#include "media/base/media_switches.h"
#include "media/base/win/mf_helpers.h"

using base::win::ScopedCoMem;
using base::win::ScopedCOMInitializer;

namespace media {

namespace {

constexpr char kOpenFailureHistogram[] = "Media.Audio.Output.Win.OpenError2";
constexpr char kStartFailureHistogram[] = "Media.Audio.Output.Win.StartError2";
constexpr char kStopFailureHistogram[] = "Media.Audio.Output.Win.StopError2";
constexpr char kRunFailureHistogram[] = "Media.Audio.Output.Win.RunError2";
constexpr char kRenderFailureHistogram[] =
    "Media.Audio.Output.Win.RenderError2";

void RecordAudioFailure(const char* histogram, HRESULT hr) {
  base::UmaHistogramSparse(histogram, hr);
}

// Which parts of the Windows audio session volume reduce the level of an output
// stream when it is opened. Mute is independent of the volumes: Windows keeps
// the volumes while a session is muted, so each volume state exists both
// unmuted and muted. "Below 1.0" means below kReducedVolumeThreshold (0.99).
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(AudioOutputSessionVolumeState)
enum class AudioOutputSessionVolumeState {
  // Not muted; the session volume and all channel volumes are 1.0.
  kDefault = 0,
  // Not muted; only the session volume (the app's slider in the volume mixer)
  // is below 1.0.
  kSessionVolumeReduced = 1,
  // Not muted; only one or more channel volumes are below 1.0. Not shown in
  // the volume mixer.
  kChannelVolumeReduced = 2,
  // Not muted; both the session volume and one or more channel volumes are
  // below 1.0.
  kBothReduced = 3,
  // Muted; all volumes are 1.0.
  kMutedDefault = 4,
  // Muted; only the session volume is below 1.0.
  kMutedSessionVolumeReduced = 5,
  // Muted; only one or more channel volumes are below 1.0.
  kMutedChannelVolumeReduced = 6,
  // Muted; both the session volume and one or more channel volumes are below
  // 1.0.
  kMutedBothReduced = 7,
  // A Windows API call failed, or returned an invalid channel count or a
  // non-finite volume.
  kQueryFailed = 8,
  kMaxValue = kQueryFailed,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/media/enums.xml:AudioOutputSessionVolumeState)

AudioOutputSessionVolumeState GetSessionVolumeState(
    bool session_muted,
    bool session_volume_reduced,
    bool channel_volume_reduced) {
  if (session_volume_reduced && channel_volume_reduced) {
    return session_muted ? AudioOutputSessionVolumeState::kMutedBothReduced
                         : AudioOutputSessionVolumeState::kBothReduced;
  }
  if (session_volume_reduced) {
    return session_muted
               ? AudioOutputSessionVolumeState::kMutedSessionVolumeReduced
               : AudioOutputSessionVolumeState::kSessionVolumeReduced;
  }
  if (channel_volume_reduced) {
    return session_muted
               ? AudioOutputSessionVolumeState::kMutedChannelVolumeReduced
               : AudioOutputSessionVolumeState::kChannelVolumeReduced;
  }
  return session_muted ? AudioOutputSessionVolumeState::kMutedDefault
                       : AudioOutputSessionVolumeState::kDefault;
}

void RecordSessionVolumeState(AudioOutputSessionVolumeState state) {
  base::UmaHistogramEnumeration("Media.Audio.Output.Win.SessionVolumeState",
                                state);
}

// A session or channel volume counts as reduced below this value, so that
// small rounding steps (e.g. 254/255 = 0.996, stored for some Bluetooth
// devices) are not reported as reductions.
constexpr float kReducedVolumeThreshold = 0.99f;

// Channel volumes that differ by at most this much count as equal.
constexpr float kEqualChannelVolumeTolerance = 0.005f;

// Converts a linear volume into an attenuation in whole dB, clamped to
// [0, kMaxAttenuationDb]. 0 means less than 0.5 dB; kMaxAttenuationDb means
// kMaxAttenuationDb or more (including a volume of 0).
constexpr int kMaxAttenuationDb = 100;
int VolumeToAttenuationDb(float volume) {
  // Also catches NaN.
  if (!(volume > 0.0f)) {
    return kMaxAttenuationDb;
  }
  return std::clamp(static_cast<int>(std::lround(-20.0 * std::log10(volume))),
                    0, kMaxAttenuationDb);
}

void RecordSessionAttenuation(std::string_view component, float volume) {
  base::UmaHistogramExactLinear(
      base::StrCat({"Media.Audio.Output.Win.SessionAttenuation.", component}),
      VolumeToAttenuationDb(volume), kMaxAttenuationDb + 1);
}

// Converts a COM error into a human-readable string.
std::string ErrorToString(HRESULT hresult) {
  return CoreAudioUtil::ErrorToString(hresult);
}

const char* RoleToString(const ERole role) {
  switch (role) {
    case eConsole:
      return "Console";
    case eMultimedia:
      return "Multimedia";
    case eCommunications:
      return "Communications";
    default:
      return "Unsupported";
  }
}

// The two 5.1 layouts differ only in the name of the surround pair. Channel
// count and channel order are the same.
bool Is5Point1(ChannelLayout layout) {
  return layout == CHANNEL_LAYOUT_5_1 || layout == CHANNEL_LAYOUT_5_1_BACK;
}

}  // namespace

// static
AUDCLNT_SHAREMODE
WASAPIAudioOutputStream::GetShareMode() {
  const base::CommandLine* cmd_line = base::CommandLine::ForCurrentProcess();
  if (cmd_line->HasSwitch(switches::kEnableExclusiveAudio))
    return AUDCLNT_SHAREMODE_EXCLUSIVE;
  return AUDCLNT_SHAREMODE_SHARED;
}

// static
ChannelConfig WASAPIAudioOutputStream::ResolveChannelMask(
    const AudioParameters& params,
    ChannelConfig device_channel_config,
    int device_channels) {
  // Preserve the endpoint's channel mask when the stream matches the endpoint
  // layout (including 5.1 vs 5.1_BACK), or when the endpoint reports a
  // vendor-specific unmapped mask for the same channel count (see
  // https://crbug.com/41068706).
  const ChannelLayout device_layout =
      ChannelConfigToChannelLayout(device_channel_config);
  if (params.channel_layout() == device_layout ||
      (params.channels() == device_channels &&
       (device_layout == CHANNEL_LAYOUT_UNSUPPORTED ||
        params.channel_layout() == CHANNEL_LAYOUT_DISCRETE ||
        (Is5Point1(params.channel_layout()) && Is5Point1(device_layout))))) {
    return device_channel_config;
  }
  // Without a mask for the stream layout, the endpoint mask is only usable for
  // the same number of channels.
  return CoreAudioUtil::ChannelLayoutToChannelConfig(params.channel_layout())
      .value_or(params.channels() == device_channels
                    ? device_channel_config
                    : KSAUDIO_SPEAKER_DIRECTOUT);
}

// Encapsulates glitch detection, buffer underrun checks, recovery window
// tracking, and metric reporting for WASAPIAudioOutputStream.
//
// Playout Glitch Detection Architecture:
// 1. Dual Condition Verification:
//    In shared mode, a glitch is reported only when:
//    a) The render callback was delayed (hardware clock fell behind real time
//       by more than half a buffer duration, e.g. > 5ms for 10ms packets), AND
//    b) The hardware endpoint buffer ran dry (queued padding dropped below
//       one packet). This avoids false alarms during harmless OS scheduler
//       jitter (e.g. common Bluetooth 15-7-8ms cadences) when the buffer still
//       has audio playing.
//    In exclusive mode, there is no intermediate OS audio engine buffer, so
//    any timing gap (a) directly triggers a glitch without checking padding.
// 2. Measuring Full Glitch Duration During Refill (Recovery Window):
//    Why it is needed:
//    When a physical stall occurs, the audio buffer empties. Once rendering
//    resumes, the client refills the buffer across several callbacks while the
//    hardware playout position catches up. Checking "buffer empty" on each
//    callback alone cuts off measurement too early: writing just one refill
//    packet raises padding above zero immediately, which would cause subsequent
//    refill delays to be ignored and under-report the true lost audio.
//
//    Start condition:
//    Opened when playout falls behind (gap > threshold) accompanied or
//    immediately preceded by an empty buffer (padding < 1 packet).
//
//    Stop condition:
//    Closed when the playout clock catches back up to real time (gap <= 0),
//    or when the countdown expires (kRecoveryWindowCallbacks). When closed,
//    the full cumulative lost duration is reported as a single glitch.
WASAPIAudioOutputStream::GlitchDetector::GlitchDetector(
    base::TimeDelta buffer_duration)
    : glitch_threshold_(buffer_duration / 2),
      glitch_reporter_(SystemGlitchReporter::StreamType::kRender) {}

WASAPIAudioOutputStream::GlitchDetector::~GlitchDetector() = default;

void WASAPIAudioOutputStream::GlitchDetector::Reset() {
  initialized_ = false;
  last_device_position_ = 0;
  last_qpc_position_ = 0;
  recovery_window_countdown_ = 0;
  recent_empty_buffer_countdown_ = 0;
  accumulated_glitch_duration_ = base::TimeDelta();
  glitch_info_accumulator_.GetAndReset();
  glitch_reporter_.GetLongTermStatsAndReset();
}

void WASAPIAudioOutputStream::GlitchDetector::ProcessRenderCallback(
    uint64_t device_position,
    uint64_t qpc_position,
    uint64_t device_frequency,
    uint32_t current_padding_frames,
    size_t packet_size_frames,
    bool is_shared_mode) {
  if (device_frequency == 0) {
    return;
  }

  if (!initialized_) {
    // First callback: seed baseline positions without checking for glitches.
    initialized_ = true;
    last_device_position_ = device_position;
    last_qpc_position_ = qpc_position;
    return;
  }

  if (device_position < last_device_position_) {
    // Audio clock position should be monotonic, but buggy drivers can jump
    // back.
    TRACE_EVENT_INSTANT(TRACE_DISABLED_BY_DEFAULT("audio"),
                        "position decrease");
  }

  // Measure how much audio the hardware played out since the last callback.
  // Guard against position underflow if a driver clock jumped backward.
  base::TimeDelta position_time_increase =
      device_position < last_device_position_
          ? base::TimeDelta()
          : media::AudioTimestampHelper::FramesToTime(
                device_position - last_device_position_, device_frequency);

  // Measure how much real wall-clock time passed (QPC in 100ns units).
  base::TimeDelta qpc_position_time_increase =
      qpc_position < last_qpc_position_
          ? base::TimeDelta()
          : base::Microseconds((qpc_position - last_qpc_position_) / 10);

  TRACE_EVENT(TRACE_DISABLED_BY_DEFAULT("audio"), "gap estimation",
              [&](perfetto::EventContext ctx) {
                auto* event =
                    ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();
                auto* data = event->set_win_render_audio_from_source();
                data->set_iaudioclock_stream_position_increase_ms(
                    position_time_increase.InMilliseconds());
                data->set_iaudioclock_qpc_position_increase_ms(
                    qpc_position_time_increase.InMilliseconds());
              });

  // Timing gap: positive if real time advanced faster than audio played.
  base::TimeDelta gap_duration =
      qpc_position_time_increase - position_time_increase;

  const bool playout_fell_behind = gap_duration > glitch_threshold_;
  base::TimeDelta glitch_duration_to_report;

  if (base::FeatureList::IsEnabled(media::kWasapiImproveGlitchDetection)) {
    const bool in_recovery_window = recovery_window_countdown_ > 0;

    if (!in_recovery_window) {
      // Heuristic 1 (Empty buffer check):
      // Each render callback is scheduled one packet duration (e.g. 10ms)
      // apart. In shared mode, if the unread audio remaining in the endpoint
      // buffer (`current_padding_frames`) is less than one packet
      // (`packet_size_frames`), the hardware will exhaust all buffered audio
      // before the next callback arrives. In exclusive mode, there is no
      // intermediate OS buffer padding, so any timing gap is treated as a
      // potential underrun.
      const bool buffer_is_empty =
          !is_shared_mode || (current_padding_frames < packet_size_frames);

      if (buffer_is_empty) {
        // Heuristic 2 (Recent empty buffer carryover):
        // When the buffer runs empty on callback N,
        // `IAudioClock::GetPosition()` may not reflect the stall immediately on
        // callback N. Because the client writes a refill packet during callback
        // N, `current_padding_frames` will no longer be zero on callback N+1
        // when the resulting playout position gap actually registers. Setting a
        // 2-callback countdown ensures that an empty buffer on callback N is
        // remembered on callback N+1.
        recent_empty_buffer_countdown_ = kRecentEmptyBufferCallbacks;
      }

      const bool has_recent_empty_buffer = recent_empty_buffer_countdown_ > 0;

      if (playout_fell_behind && has_recent_empty_buffer) {
        // Delayed callback accompanied or immediately preceded by an empty
        // buffer: an underrun has occurred.
        // Open recovery window to track the buffer refill phase and
        // accumulate any additional lost audio until playout resynchronizes.
        recovery_window_countdown_ = kRecoveryWindowCallbacks;
        recent_empty_buffer_countdown_ = 0;
        accumulated_glitch_duration_ = gap_duration;
        TRACE_EVENT_INSTANT(TRACE_DISABLED_BY_DEFAULT("audio"), "glitch");
      } else if (recent_empty_buffer_countdown_ > 0) {
        recent_empty_buffer_countdown_--;
      }
    } else {
      // Recovery phase: the client is refilling the buffer, but the hardware
      // playout clock may still be lagging behind real time.
      recovery_window_countdown_--;

      if (gap_duration > base::TimeDelta()) {
        accumulated_glitch_duration_ += gap_duration;
      }

      if (recovery_window_countdown_ <= 0 ||
          gap_duration <= base::TimeDelta()) {
        // Playout has recovered (or the recovery window timed out).
        // Commit the single unified glitch with the full accumulated lost
        // duration, and ensure empty-buffer state does not leak.
        recovery_window_countdown_ = 0;
        recent_empty_buffer_countdown_ = 0;
        glitch_duration_to_report = accumulated_glitch_duration_;
        accumulated_glitch_duration_ = base::TimeDelta();
      }
    }
  } else if (playout_fell_behind) {
    // Legacy behavior: trigger on timing gap alone regardless of buffer state.
    glitch_duration_to_report = gap_duration;
    TRACE_EVENT_INSTANT(TRACE_DISABLED_BY_DEFAULT("audio"), "glitch");
  }

  glitch_reporter_.UpdateStats(glitch_duration_to_report);
  if (glitch_duration_to_report.is_positive()) {
    glitch_info_accumulator_.Add(AudioGlitchInfo::SingleBoundedSystemGlitch(
        glitch_duration_to_report, AudioGlitchInfo::Direction::kRender));
  }

  last_device_position_ = device_position;
  last_qpc_position_ = qpc_position;
}

AudioGlitchInfo
WASAPIAudioOutputStream::GlitchDetector::GetGlitchInfoAndReset() {
  return glitch_info_accumulator_.GetAndReset();
}

SystemGlitchReporter::Stats
WASAPIAudioOutputStream::GlitchDetector::GetLongTermStatsAndReset() {
  // If a stream ends while still in a recovery window, flush whatever was
  // accumulated to UMA before returning stats:
  if (recovery_window_countdown_ > 0 &&
      accumulated_glitch_duration_.is_positive()) {
    recovery_window_countdown_ = 0;
    recent_empty_buffer_countdown_ = 0;
    glitch_reporter_.UpdateStats(accumulated_glitch_duration_);
    accumulated_glitch_duration_ = base::TimeDelta();
  }
  return glitch_reporter_.GetLongTermStatsAndReset();
}

WASAPIAudioOutputStream::WASAPIAudioOutputStream(
    AudioManagerWin* manager,
    const std::string& device_id,
    const AudioParameters& params,
    ERole device_role,
    AudioManager::LogCallback log_callback)
    : id_(base::UnguessableToken::Create()),
      creating_thread_id_(base::PlatformThread::CurrentId()),
      manager_(manager),
      glitch_detector_(
          std::make_unique<GlitchDetector>(params.GetBufferDuration())),
      format_(),
      params_(params),
      opened_(false),
      volume_(1.0),
      packet_size_frames_(0),
      requested_iaudioclient3_buffer_size_(0),
      packet_size_bytes_(0),
      endpoint_buffer_size_frames_(0),
      device_id_(device_id),
      device_role_(device_role),
      share_mode_(GetShareMode()),
      num_written_frames_(0),
      source_(nullptr),
      log_callback_(std::move(log_callback)) {
  DCHECK(manager_);
#if BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)
  if (params.format() == AudioParameters::AUDIO_BITSTREAM_DTS)
    DCHECK_EQ(GetShareMode(), AUDCLNT_SHAREMODE_EXCLUSIVE);
#endif  // BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)

  // The empty string is used to indicate a default device and the
  // |device_role_| member controls whether that's the default or default
  // communications device.
  DCHECK_NE(device_id_, AudioDeviceDescription::kDefaultDeviceId);
  DCHECK_NE(device_id_, AudioDeviceDescription::kCommunicationsDeviceId);

  // An empty `device_id_` means the default device for `device_role`. Look up
  // the name with the matching virtual device ID, so that the log shows e.g.
  // "Communications - <name>" instead of "Default - Unknown".
  std::string name_lookup_id = device_id_;
  if (name_lookup_id.empty()) {
    name_lookup_id = device_role == eCommunications
                         ? AudioDeviceDescription::kCommunicationsDeviceId
                         : AudioDeviceDescription::kDefaultDeviceId;
  }
  std::string device_name =
      manager_->GetDeviceNameFromCache(name_lookup_id, /*is_input=*/false);
  SendLogMessage(base::StrCat({__func__, "({device_name=", device_name,
                               "}, {params=[", params.AsHumanReadableString(),
                               "]}, {role=", RoleToString(device_role), "})"}));

  // Load the Avrt DLL if not already loaded. Required to support MMCSS.
  bool avrt_init = avrt::Initialize();
  if (!avrt_init)
    SendLogMessage(
        base::StrCat({__func__, " => (WARNING: failed to load Avrt.dll)"}));

  // The param passed in may not be for audio offload, and we need to force
  // disable audio offload if the param is not preferred for it.
  audio_bus_ = AudioBus::Create(params);

  AudioParameters::HardwareCapabilities hardware_capabilities =
      params.hardware_capabilities().value_or(
          AudioParameters::HardwareCapabilities());

  // Only request an explicit buffer size if we are requesting the non-default
  // and the minimum supported by the hardware, everything else uses the older
  // IAudioClient API.
  if (params.frames_per_buffer() !=
          hardware_capabilities.default_frames_per_buffer &&
      params.frames_per_buffer() ==
          hardware_capabilities.min_frames_per_buffer) {
    requested_iaudioclient3_buffer_size_ =
        hardware_capabilities.min_frames_per_buffer;
  }

  // All events are auto-reset events and non-signaled initially.

  // Create the event which the audio engine will signal each time
  // a buffer becomes ready to be processed by the client.
  audio_samples_render_event_.Set(CreateEvent(nullptr, FALSE, FALSE, nullptr));
  DCHECK(audio_samples_render_event_.is_valid());

  // Create the event which will be set in Stop() when capturing shall stop.
  stop_render_event_.Set(CreateEvent(nullptr, FALSE, FALSE, nullptr));
  DCHECK(stop_render_event_.is_valid());
}

WASAPIAudioOutputStream::~WASAPIAudioOutputStream() {
  DCHECK_EQ(GetCurrentThreadId(), creating_thread_id_.raw());

  StopAudioSessionEventListener();
}

bool WASAPIAudioOutputStream::Open() {
  TRACE_EVENT0("audio", "WASAPIAudioOutputStream::Open");
  DCHECK_EQ(GetCurrentThreadId(), creating_thread_id_.raw());
  SendLogMessage(
      base::StrCat({__func__, "([opened=", opened_ ? "true" : "false", "])"}));
  if (opened_)
    return true;

  DCHECK(!audio_client_.Get());
  DCHECK(!audio_render_client_.Get());

  enable_audio_offload_ = params_.RequireOffload();
  if (enable_audio_offload_ &&
      (params_.latency_tag() != AudioLatency::Type::kPlayback ||
       params_.IsBitstreamFormat())) {
    // Fail fast for audio offload request on latency-senstive streams, so
    // they can switch to non-offload mode immediately. Also we must avoid
    // audio offload for bitstream formats. AudioRendererImpl has already
    // guaranteed this, the check here is just for extra safety.
    SendLogMessage(base::StrCat(
        {__func__,
         " => (INFO: Not enrolling into audio offload for stream without "
         "latency tag set to kPlayback, or the stream is in bitstream "
         "format."}));
    return false;
  }

  const bool communications_device =
      device_id_.empty() ? (device_role_ == eCommunications) : false;

  HRESULT hr = S_OK;
  Microsoft::WRL::ComPtr<IAudioClient> audio_client(
      CoreAudioUtil::CreateClient(device_id_, eRender, device_role_, hr));
  if (!audio_client.Get()) {
    RecordAudioFailure(kOpenFailureHistogram, hr);
    SendLogMessage(base::StrCat({__func__, " => (ERROR: CAU::CreateClient=[",
                                 ErrorToString(hr), "])"}));
    return false;
  }

  if (share_mode_ == AUDCLNT_SHAREMODE_SHARED && enable_audio_offload_) {
    enable_audio_offload_ =
        CoreAudioUtil::EnableOffloadForClient(audio_client.Get());
    if (!enable_audio_offload_) {
      SendLogMessage(base::StrCat(
          {__func__, " => (INFO: Not enrolling into audio offload."}));
      // Return here to allow falling back to non-offload mode.
      return false;
    }
  }

  // Query the endpoint's shared-mode mix format so SetupWaveFormat() preserves
  // vendor-specific masks when matching hardware while deriving the stream's
  // own mask for narrower channel layouts.
  WAVEFORMATEXTENSIBLE mix_format = {};
  ChannelConfig device_channel_config = 0;
  int device_channels = 0;
  hr = CoreAudioUtil::GetSharedModeMixFormat(audio_client.Get(), &mix_format);
  if (SUCCEEDED(hr)) {
    device_channel_config =
        CoreAudioUtil::GetChannelConfigFromWaveFormat(&mix_format);
    device_channels = mix_format.Format.nChannels;
  } else {
    SendLogMessage(
        base::StrCat({__func__, " => (WARNING: CAU::GetSharedModeMixFormat=[",
                      ErrorToString(hr), "])"}));
  }

  // Setup wave format after possible audio offload enabling.
  SetupWaveFormat(device_channel_config, device_channels);

  // Extra sanity to ensure that the provided device format is still valid.
  if (!CoreAudioUtil::IsFormatSupported(audio_client.Get(), share_mode_,
                                        &format_, hr)) {
    RecordAudioFailure(kOpenFailureHistogram, hr);
    SendLogMessage(
        base::StrCat({__func__, " => (ERROR: CAU::IsFormatSupported=[",
                      ErrorToString(hr), "])"}));
    return false;
  }

  if (share_mode_ == AUDCLNT_SHAREMODE_SHARED) {
    // Initialize the audio stream between the client and the device in shared
    // mode and using event-driven buffer handling.
    hr = CoreAudioUtil::SharedModeInitialize(
        audio_client.Get(), &format_, &endpoint_buffer_size_frames_,
        {.event_handle = audio_samples_render_event_.Get(),
         .requested_buffer_size =
             base::checked_cast<uint32_t>(requested_iaudioclient3_buffer_size_),
         .session_guid =
             communications_device ? &kCommunicationsSessionId : nullptr,
         .enable_audio_offload = enable_audio_offload_});
    if (FAILED(hr)) {
      RecordAudioFailure(kOpenFailureHistogram, hr);
      SendLogMessage(base::StrCat(
          {__func__, " => (ERROR: IAudioClient::SharedModeInitialize=[",
           ErrorToString(hr), "])"}));
      // With audio offload requested, initialization may fail if resource for
      // audio offload is limited. For low latency output, audio output
      // resampler will fallback to non-offload mode first; If still fails to
      // initialize, will then fallback to linear PCM.
      return false;
    }

    REFERENCE_TIME device_period = 0;
    hr = CoreAudioUtil::GetDevicePeriod(
        audio_client.Get(), AUDCLNT_SHAREMODE_SHARED, &device_period);
    if (FAILED(hr)) {
      RecordAudioFailure(kOpenFailureHistogram, hr);
      SendLogMessage(
          base::StrCat({__func__, " => (ERROR: CAU::GetDevicePeriod=[",
                        ErrorToString(hr), "])"}));
      return false;
    }

    UINT32 preferred_frames_per_buffer = 0;
    if (enable_audio_offload_) {
      hr = audio_client->GetBufferSize(&preferred_frames_per_buffer);

      // TODO(crbug.com/348468130) : Consider reinitializing `audio_bus_` and
      // handling mismatch of `packet_size_frames_` and
      // `preferred_frames_per_buffer`.
      // If `packet_size_frames_` doesn't match the preferred size, fallback to
      // not offloading. This might happen after a device change.
      if (packet_size_frames_ != preferred_frames_per_buffer) {
        SendLogMessage(base::StrCat(
            {__func__,
             " => (INFO: Requested buffer size in frames mismatch. "
             "Disable audio offload for the stream."}));
        // Return here to allow falling back to non-offload mode.
        return false;
      }
    } else {
      preferred_frames_per_buffer = AudioTimestampHelper::TimeToFrames(
          CoreAudioUtil::ReferenceTimeToTimeDelta(device_period),
          format_.Format.nSamplesPerSec);
    }

    SendLogMessage(base::StringPrintf(
        "%s => (preferred_frames_per_buffer=[%d audio frames])", __func__,
        preferred_frames_per_buffer));

    // Packet size should always be an even divisor of the device period for
    // best performance; things will still work otherwise, but may glitch for a
    // couple of reasons.
    //
    // The first reason is if/when repeated RenderAudioFromSource() hit the
    // shared memory boundary between the renderer and the browser.  The next
    // audio buffer is always requested after the current request is consumed.
    // With back-to-back calls the round-trip may not be fast enough and thus
    // audio will glitch as we fail to deliver audio in a timely manner.
    //
    // The second reason is event wakeup efficiency.  We may have too few or too
    // many frames to fill the output buffer requested by WASAPI.  If too few,
    // we'll refuse the render event and wait until more output space is
    // available.  If we have too many frames, we'll only partially fill and
    // wait for the next render event.  In either case certain remainders may
    // leave us unable to fulfill the request in a timely manner, thus glitches.
    //
    // Log a warning in these cases so we can help users in the field.
    // Examples: 48kHz => 960 % 480, 44.1kHz => 896 % 448 or 882 % 441.
    if (preferred_frames_per_buffer % packet_size_frames_) {
      SendLogMessage(base::StrCat({__func__,
                                   " => (WARNING: Using output audio with a "
                                   "non-optimal buffer size)"}));
    }
  } else {
    SendLogMessage(base::StrCat(
        {__func__,
         " => (WARNING: Using exclusive mode can lead to bad performance)"}));
    // TODO(henrika): break out to CoreAudioUtil::ExclusiveModeInitialize()
    // when removing the enable-exclusive-audio flag.
    hr = ExclusiveModeInitialization(audio_client.Get(),
                                     audio_samples_render_event_.Get(),
                                     &endpoint_buffer_size_frames_);
    if (FAILED(hr)) {
      SendLogMessage(
          base::StrCat({__func__, " => (ERROR: ExclusiveModeInitialization=[",
                        ErrorToString(hr), "])"}));
      return false;
    }

    // The buffer scheme for exclusive mode streams is not designed for max
    // flexibility. We only allow a "perfect match" between the packet size set
    // by the user and the actual endpoint buffer size.
    if (endpoint_buffer_size_frames_ != packet_size_frames_) {
      SendLogMessage(base::StringPrintf(
          "%s => (ERROR: non-perfect timing: %u vs %zu)", __func__,
          endpoint_buffer_size_frames_, packet_size_frames_));
      return false;
    }
    SendLogMessage(base::StringPrintf(
        "%s => (exclusive mode: endpoint_buffer_size_frames=%u)", __func__,
        endpoint_buffer_size_frames_));
  }

  // Create an IAudioRenderClient client for an initialized IAudioClient.
  // The IAudioRenderClient interface enables us to write output data to
  // a rendering endpoint buffer.
  Microsoft::WRL::ComPtr<IAudioRenderClient> audio_render_client =
      CoreAudioUtil::CreateRenderClient(audio_client.Get(), hr);
  if (!audio_render_client.Get()) {
    RecordAudioFailure(kOpenFailureHistogram, hr);
    SendLogMessage(
        base::StrCat({__func__, " => (ERROR: CAU::CreateRenderClient=[",
                      ErrorToString(hr), "])"}));
    return false;
  }

  // Store valid COM interfaces.
  audio_client_ = audio_client;
  audio_render_client_ = audio_render_client;

  {
    TRACE_EVENT0("audio", "WASAPIAudioOutputStream::GetService");
    hr = audio_client_->GetService(IID_PPV_ARGS(&audio_clock_));
  }
  if (FAILED(hr)) {
    RecordAudioFailure(kOpenFailureHistogram, hr);
    SendLogMessage(base::StrCat(
        {__func__, " => (ERROR: IAudioClient::GetService(IAudioClock)=[",
         ErrorToString(hr), "])"}));
    return false;
  }

  StartAudioSessionEventListener();

  if (share_mode_ == AUDCLNT_SHAREMODE_SHARED) {
    LogAudioSessionVolumes(communications_device);
  }

  opened_ = true;
  return true;
}

void WASAPIAudioOutputStream::Start(AudioSourceCallback* callback) {
  TRACE_EVENT0("audio", "WASAPIAudioOutputStream::Start");
  DVLOG(1) << "WASAPIAudioOutputStream::Start()";
  DCHECK_EQ(GetCurrentThreadId(), creating_thread_id_.raw());
  CHECK(callback);
  CHECK(opened_);
  SendLogMessage(base::StrCat(
      {__func__, "([opened=", opened_ ? "true" : "false", ", started=",
       render_thread_ ? "true"
                      : "false"
                        "])"}));

  if (render_thread_) {
    CHECK_EQ(callback, source_);
    return;
  }

  // Since a device change may occur between Open() and Start() we need to
  // signal the change once we have a |callback|. It's okay if this ends up
  // being delivered multiple times.
  if (device_changed_) {
    callback->OnError(AudioSourceCallback::ErrorType::kDeviceChange);
    return;
  }

  // Ensure that the endpoint buffer is prepared with silence. Also serves as
  // a sanity check for the IAudioClient and IAudioRenderClient which may have
  // been invalidated by Windows since the last Stop() call.
  //
  // While technically we only need to retry when WASAPI tells us the device has
  // been invalidated (AUDCLNT_E_DEVICE_INVALIDATED), we retry for all errors
  // for simplicity and due to large sites like YouTube reporting high success
  // rates with a simple retry upon detection of an audio output error.
  if (share_mode_ == AUDCLNT_SHAREMODE_SHARED) {
    HRESULT hr = CoreAudioUtil::FillRenderEndpointBufferWithSilence(
        audio_client_.Get(), audio_render_client_.Get());
    if (FAILED(hr)) {
      // Failed to prepare endpoint buffers with silence. Attempting recovery
      // with a new IAudioClient and IAudioRenderClient."
      SendLogMessage(base::StrCat(
          {__func__,
           " => (WARNING: CAU::FillRenderEndpointBufferWithSilence failed)"}));
      opened_ = false;
      audio_client_.Reset();
      audio_render_client_.Reset();
      if (!Open() ||
          FAILED(hr = CoreAudioUtil::FillRenderEndpointBufferWithSilence(
                     audio_client_.Get(), audio_render_client_.Get()))) {
        RecordAudioFailure(kStartFailureHistogram, hr);
        SendLogMessage(
            base::StrCat({__func__, " => (ERROR: Recovery attempt failed=[",
                          ErrorToString(hr), "])"}));
        callback->OnError(AudioSourceCallback::ErrorType::kUnknown);
        return;
      }
    }
  }

  source_ = callback;
  num_written_frames_ = endpoint_buffer_size_frames_;
  glitch_detector_->Reset();

  // Recreate `peak_detector_` every time we create a new `render_thread_`, to
  // avoid ThreadChecker DCHECKs.
  peak_detector_ = std::make_unique<AmplitudePeakDetector>(base::BindRepeating(
      &AudioManager::TraceAmplitudePeak, base::Unretained(manager_),
      /*trace_start=*/false));

  // Create and start the thread that will drive the rendering by waiting for
  // render events.
  render_thread_ = std::make_unique<base::DelegateSimpleThread>(
      this, "wasapi_render_thread",
      base::SimpleThread::Options(base::ThreadType::kRealtimeAudio));
  render_thread_->Start();
  if (!render_thread_->HasBeenStarted()) {
    // Thread creation is a native Win32 operation, not a COM operation, so it
    // does not return an HRESULT. We must explicitly convert the Win32 error
    // retrieved via GetLastError() to an HRESULT to keep the metrics uniform.
    HRESULT hr = HRESULT_FROM_WIN32(GetLastError());
    RecordAudioFailure(kStartFailureHistogram, hr);
    SendLogMessage(base::StrCat(
        {__func__, " => (ERROR: Failed to start \"wasapi_render_thread\"=[",
         ErrorToString(hr), "])"}));
    StopThread();
    callback->OnError(AudioSourceCallback::ErrorType::kUnknown);
    return;
  }

  // Start streaming data between the endpoint buffer and the audio engine.
  HRESULT hr = audio_client_->Start();
  if (FAILED(hr)) {
    RecordAudioFailure(kStartFailureHistogram, hr);
    SendLogMessage(base::StrCat({__func__, " => (ERROR: IAudioClient::Start=[",
                                 ErrorToString(hr), "])"}));
    StopThread();
    callback->OnError(AudioSourceCallback::ErrorType::kUnknown);
  }
}

void WASAPIAudioOutputStream::Stop() {
  TRACE_EVENT0("audio", "WASAPIAudioOutputStream::Stop");
  DVLOG(1) << "WASAPIAudioOutputStream::Stop()";
  DCHECK_EQ(GetCurrentThreadId(), creating_thread_id_.raw());
  SendLogMessage(base::StrCat(
      {__func__, "([started=", render_thread_ ? "true" : "false", "])"}));

  if (!render_thread_)
    return;

  // Stop output audio streaming.
  HRESULT hr = audio_client_->Stop();
  if (FAILED(hr)) {
    RecordAudioFailure(kStopFailureHistogram, hr);
    SendLogMessage(base::StrCat({__func__, " => (ERROR: IAudioClient::Stop=[",
                                 ErrorToString(hr), "])"}));
    source_->OnError(AudioSourceCallback::ErrorType::kUnknown);
  }

  // Make a local copy of |source_| since StopThread() will clear it.
  AudioSourceCallback* callback = source_;
  StopThread();

  // Flush all pending data and reset the audio clock stream position to 0.
  hr = audio_client_->Reset();
  if (FAILED(hr)) {
    RecordAudioFailure(kStopFailureHistogram, hr);
    SendLogMessage(base::StrCat({__func__, " => (ERROR: IAudioClient::Reset=[",
                                 ErrorToString(hr), "])"}));
    callback->OnError(AudioSourceCallback::ErrorType::kUnknown);
  }

  ReportAndResetStats();

  // Extra safety check to ensure that the buffers are cleared.
  // If the buffers are not cleared correctly, the next call to Start()
  // would fail with AUDCLNT_E_BUFFER_ERROR at IAudioRenderClient::GetBuffer().
  // This check is is only needed for shared-mode streams.
  if (share_mode_ == AUDCLNT_SHAREMODE_SHARED) {
    UINT32 num_queued_frames = 0;
    audio_client_->GetCurrentPadding(&num_queued_frames);
    DCHECK_EQ(0u, num_queued_frames);
    if (num_queued_frames > 0) {
      SendLogMessage(base::StrCat(
          {__func__, " => (WARNING: Buffers are not cleared correctly)"}));
    }
  }
}

void WASAPIAudioOutputStream::Close() {
  TRACE_EVENT0("audio", "WASAPIAudioOutputStream::Close");
  DVLOG(1) << "WASAPIAudioOutputStream::Close()";
  DCHECK_EQ(GetCurrentThreadId(), creating_thread_id_.raw());
  SendLogMessage(base::StrCat({__func__, "()"}));

  StopAudioSessionEventListener();

  // It is valid to call Close() before calling open or Start().
  // It is also valid to call Close() after Start() has been called.
  Stop();

  // Inform the audio manager that we have been closed. This will cause our
  // destruction.
  manager_->ReleaseOutputStream(this);
}

// This stream is always used with sub second buffer sizes, where it's
// sufficient to simply always flush upon Start().
void WASAPIAudioOutputStream::Flush() {}

void WASAPIAudioOutputStream::SetVolume(double volume) {
#if BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)
  if (params_.format() == AudioParameters::AUDIO_BITSTREAM_DTS)
    return;
#endif  // BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)
  SendLogMessage(base::StringPrintf("%s({volume=%.2f})", __func__, volume));
  float volume_float = static_cast<float>(volume);
  if (volume_float < 0.0f || volume_float > 1.0f) {
    return;
  }
  volume_ = volume_float;
}

void WASAPIAudioOutputStream::GetVolume(double* volume) {
  *volume = static_cast<double>(volume_);
}

void WASAPIAudioOutputStream::SendLogMessage(std::string message) {
  if (log_callback_) {
    log_callback_.Run(base::StringPrintf(
        "WAOS[id=%s]: %s", id_.ToString().c_str(), message.c_str()));
  }
}

void WASAPIAudioOutputStream::Run() {
  ScopedCOMInitializer com_init(ScopedCOMInitializer::kMTA);

  // Enable MMCSS to ensure that this thread receives prioritized access to
  // CPU resources.
  DWORD task_index = 0;
  HANDLE mm_task =
      avrt::AvSetMmThreadCharacteristics(L"Pro Audio", &task_index);
  bool mmcss_is_ok =
      (mm_task && avrt::AvSetMmThreadPriority(mm_task, AVRT_PRIORITY_CRITICAL));
  if (!mmcss_is_ok) {
    // Failed to enable MMCSS on this thread. It is not fatal but can lead
    // to reduced QoS at high load.
    DWORD err = GetLastError();
    LOG(ERROR) << "WAOS::" << __func__
               << " => (ERROR: Failed to enable MMCSS (error code=" << err
               << "))";
  }

  HRESULT hr = S_FALSE;

  bool playing = true;
  bool error = false;
  HANDLE wait_array[] = {stop_render_event_.Get(),
                         audio_samples_render_event_.Get()};
  UINT64 device_frequency = 0;

  // The device frequency is the frequency generated by the hardware clock in
  // the audio device. Per Microsoft documentation for
  // IAudioClock::GetFrequency: "The GetFrequency method ignores such variations
  // [drift/jitter relative to QPC] and simply reports a constant frequency.
  // However, the position reported by the IAudioClock::GetPosition method takes
  // all such variations into account". Hence, querying this once prior to the
  // render loop is both sufficient and correct.
  hr = audio_clock_->GetFrequency(&device_frequency);
  if (SUCCEEDED(hr) && device_frequency == 0) {
    hr = E_FAIL;
  }
  error = FAILED(hr);
  if (error) {
    LOG(ERROR) << "WAOS::" << __func__
               << " => (ERROR: IAudioClock::GetFrequency=["
               << ErrorToString(hr).c_str()
               << "], device_frequency=" << device_frequency << ")";
  }

  // Keep rendering audio until the stop event or the stream-switch event
  // is signaled. An error event can also break the main thread loop.
  while (playing && !error) {
    // Wait for a close-down event, stream-switch event or a new render event.
    DWORD wait_result = WaitForMultipleObjects(std::size(wait_array),
                                               wait_array, FALSE, INFINITE);

    switch (wait_result) {
      case WAIT_OBJECT_0 + 0:
        // |stop_render_event_| has been set.
        playing = false;
        break;
      case WAIT_OBJECT_0 + 1:
        // |audio_samples_render_event_| has been set.
        hr = RenderAudioFromSource(device_frequency);
        error = FAILED(hr);
        break;
      default:
        hr = HRESULT_FROM_WIN32(GetLastError());
        error = true;
        break;
    }
  }

  if (playing && error) {
    RecordAudioFailure(kRunFailureHistogram, hr);
    LOG(ERROR) << "WAOS::" << __func__
               << " => (ERROR: WASAPI rendering failed=["
               << ErrorToString(hr).c_str() << "])";

    // Stop audio rendering since something has gone wrong in our main thread
    // loop. Note that, we are still in a "started" state, hence a Stop() call
    // is required to join the thread properly.
    audio_client_->Stop();

    // Notify clients that something has gone wrong and that this stream should
    // be destroyed instead of reused in the future.
    source_->OnError(AudioSourceCallback::ErrorType::kUnknown);
  }

  // Disable MMCSS.
  if (mm_task && !avrt::AvRevertMmThreadCharacteristics(mm_task)) {
    LOG(WARNING) << "WAOS::" << __func__
                 << " => (WARNING: Failed to disable MMCSS)";
  }
}

HRESULT WASAPIAudioOutputStream::RenderAudioFromSource(
    UINT64 device_frequency) {
  TRACE_EVENT(
      "audio", "RenderAudioFromSource", [&](perfetto::EventContext ctx) {
        auto* event = ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();
        auto* data = event->set_win_render_audio_from_source();
        data->set_iaudioclock_device_frequency(device_frequency);
        data->set_iaudioclient_buffer_size_frames(endpoint_buffer_size_frames_);
      });

  UINT32 num_queued_frames = 0;
  uint8_t* audio_data = nullptr;

  // Contains how much new data we can write to the buffer without
  // the risk of overwriting previously written data that the audio
  // engine has not yet read from the buffer.
  UINT32 num_available_frames = 0;

  if (share_mode_ == AUDCLNT_SHAREMODE_SHARED) {
    // Get the padding value which represents the amount of rendering
    // data that is queued up to play in the endpoint buffer.
    const HRESULT hr = audio_client_->GetCurrentPadding(&num_queued_frames);
    if (FAILED(hr)) {
      RecordAudioFailure(kRenderFailureHistogram, hr);
      LOG(ERROR) << "WAOS::" << __func__
                 << " => (ERROR: IAudioClient::GetCurrentPadding=["
                 << ErrorToString(hr).c_str() << "])";
      return hr;
    }
    TRACE_COUNTER_ID1(TRACE_DISABLED_BY_DEFAULT("audio"),
                      "IAudioClient_queued_frames", this, num_queued_frames);
    if (!num_queued_frames) {
      TRACE_EVENT_INSTANT(TRACE_DISABLED_BY_DEFAULT("audio"), "buffer empty");
    }
    num_available_frames = endpoint_buffer_size_frames_ - num_queued_frames;
  } else {
    // While the stream is running, the system alternately sends one
    // buffer or the other to the client. This form of double buffering
    // is referred to as "ping-ponging". Each time the client receives
    // a buffer from the system (triggers this event) the client must
    // process the entire buffer. Calls to the GetCurrentPadding method
    // are unnecessary because the packet size must always equal the
    // buffer size. In contrast to the shared mode buffering scheme,
    // the latency for an event-driven, exclusive-mode stream depends
    // directly on the buffer size.
    num_available_frames = endpoint_buffer_size_frames_;
  }

  TRACE_EVENT(
      TRACE_DISABLED_BY_DEFAULT("audio"), "IAudioClient frames",
      [&](perfetto::EventContext ctx) {
        auto* event = ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();
        auto* data = event->set_win_render_audio_from_source();
        data->set_iaudioclient_buffer_unfilled_frames(num_available_frames);
      });

  // Check if there is enough available space to fit the packet size
  // specified by the client.  If not, wait until a future callback.
  if (num_available_frames < packet_size_frames_) {
    return S_OK;
  }

  // Derive the number of packets we need to get from the client to fill up the
  // available area in the endpoint buffer.  Well-behaved (> Vista) clients and
  // exclusive mode streams should generally have a |num_packets| value of 1.
  //
  // Vista clients are not able to maintain reliable callbacks, so the endpoint
  // buffer may exhaust itself such that back-to-back callbacks are occasionally
  // necessary to avoid glitches.  In such cases we have no choice but to issue
  // back-to-back reads and pray that the browser side has enough data cached or
  // that the render can fulfill the read before we glitch anyways.
  //
  // API documentation does not guarantee that even on Win7+ clients we won't
  // need to fill more than a period size worth of buffers; but in practice this
  // appears to be infrequent.
  //
  // See http://crbug.com/524947.
  const size_t num_packets = num_available_frames / packet_size_frames_;

  UINT64 device_position = 0;
  UINT64 qpc_position = 0;
  uint64_t played_out_frames = 0;
  base::TimeTicks delay_timestamp;
  // TODO(crbug.com/40271959): avoid using IAudioClock::GetPosition() on
  // a RT thread.
  const HRESULT position_hr =
      audio_clock_->GetPosition(&device_position, &qpc_position);
  if (SUCCEEDED(position_hr)) {
    // Delegate glitch detection, buffer underrun checks, and recovery
    // event grouping to GlitchDetector once per render callback (before writing
    // packets). Note that `num_queued_frames` is always 0 in exclusive mode
    // (`share_mode_ != AUDCLNT_SHAREMODE_SHARED`), where buffer padding is not
    // used.
    glitch_detector_->ProcessRenderCallback(
        device_position, qpc_position, device_frequency, num_queued_frames,
        packet_size_frames_, share_mode_ == AUDCLNT_SHAREMODE_SHARED);

    // Number of frames already played out through the speaker (estimation).
    played_out_frames =
        format_.Format.nSamplesPerSec * device_position / device_frequency;

    // Note: the obtained |qpc_position| value is in 100ns intervals and from
    // the same time origin as QPC. We can simply convert it into us dividing
    // by 10.0 since 10x100ns = 1us.
    delay_timestamp += base::Microseconds(qpc_position * 0.1);
  } else {
    RecordAudioFailure(kRenderFailureHistogram, position_hr);
    LOG(ERROR) << "WAOS::" << __func__
               << " => (ERROR: IAudioClock::GetPosition=["
               << ErrorToString(position_hr).c_str() << "])";
    // Use a delay of zero.
    delay_timestamp = base::TimeTicks::Now();
  }

  for (size_t n = 0; n < num_packets; ++n) {
    TRACE_EVENT(TRACE_DISABLED_BY_DEFAULT("audio"), "Write packet",
                [&](perfetto::EventContext ctx) {
                  auto* event =
                      ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();
                  auto* data = event->set_win_render_audio_from_source();
                  data->set_packet_size_frames(packet_size_frames_);
                });
    // Grab all available space in the rendering endpoint buffer
    // into which the client can write a data packet.
    HRESULT hr =
        audio_render_client_->GetBuffer(packet_size_frames_, &audio_data);
    if (FAILED(hr)) {
      RecordAudioFailure(kRenderFailureHistogram, hr);
      LOG(ERROR) << "WAOS::" << __func__
                 << " => (ERROR: IAudioRenderClient::GetBuffer=["
                 << ErrorToString(hr).c_str() << "])";
      return hr;
    }

    base::TimeDelta delay;
    if (SUCCEEDED(position_hr)) {
      TRACE_EVENT_BEGIN(
          TRACE_DISABLED_BY_DEFAULT("audio"), "IAudioClock position",
          [&](perfetto::EventContext ctx) {
            auto* event =
                ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();
            auto* data = event->set_win_render_audio_from_source();
            data->set_iaudioclock_stream_position(device_position);
            data->set_iaudioclock_qpc_position(qpc_position);
            data->set_num_written_frames(num_written_frames_);
          });

      // Number of frames that have been written to the buffer but not yet
      // played out. Should theoretically be non-negative, but since
      // |played_out_frames| is an approximation, we don't trust this fact
      // entirely.
      const uint64_t delay_frames =
          num_written_frames_ > played_out_frames
              ? num_written_frames_ - played_out_frames
              : 0;

      // Convert the delay from frames to time.
      delay = media::AudioTimestampHelper::FramesToTime(
          delay_frames, format_.Format.nSamplesPerSec);

      TRACE_EVENT_END(
          TRACE_DISABLED_BY_DEFAULT("audio"),
          //  "IAudioClock position",
          [&](perfetto::EventContext ctx) {
            auto* event =
                ctx.event<perfetto::protos::pbzero::ChromeTrackEvent>();
            auto* data = event->set_win_render_audio_from_source();
            data->set_num_played_out_frames(played_out_frames);
            data->set_playout_delay_ms(delay.InMilliseconds());
          });
    }

    UMA_HISTOGRAM_COUNTS_1000("Media.Audio.Render.SystemDelay",
                              delay.InMilliseconds());

    // Read a data packet from the registered client source and
    // deliver a delay estimate in the same callback to the client.
    const AudioGlitchInfo glitch_info =
        (n == 0) ? glitch_detector_->GetGlitchInfoAndReset()
                 : AudioGlitchInfo();

#if BUILDFLAG(ENABLE_PASSTHROUGH_AUDIO_CODECS) && \
    BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)
    if (params_.format() == AudioParameters::AUDIO_BITSTREAM_DTS) {
      // SAFETY: `audio_data` points to a WASAPI-allocated buffer of
      // `packet_size_bytes_` bytes. The Windows audio API guarantees this
      // buffer is valid and will not overflow.
      std::unique_ptr<AudioBus> audio_bus(AudioBus::WrapMemory(
          params_,
          UNSAFE_BUFFERS(base::span<uint8_t>(audio_data, packet_size_bytes_))));
      int frames_filled = source_->OnMoreData(
          BoundedDelay(delay), delay_timestamp, glitch_info, audio_bus.get());

      // During pause/seek, keep the pipeline filled with zero'ed frames.
      if (!frames_filled) {
        // SAFETY: `audio_data` points to a WASAPI-allocated buffer of
        // `packet_size_bytes_` bytes. The Windows audio API guarantees this
        // buffer is valid and will not overflow.
        UNSAFE_BUFFERS(std::ranges::fill(
            base::span<uint8_t>(audio_data, packet_size_bytes_), 0));
      }

      // Release the buffer space acquired in the GetBuffer() call.
      // Render silence if we were not able to fill up the buffer totally.
      audio_render_client_->ReleaseBuffer(packet_size_frames_, 0);
      num_written_frames_ += packet_size_frames_;
      return S_OK;
    }
#endif  // BUILDFLAG(ENABLE_PASSTHROUGH_AUDIO_CODECS) &&
        // BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)
    int frames_filled = source_->OnMoreData(
        BoundedDelay(delay), delay_timestamp, glitch_info, audio_bus_.get());
    uint32_t num_filled_bytes = frames_filled * format_.Format.nBlockAlign;
    CHECK_LE(num_filled_bytes, packet_size_bytes_);
    audio_bus_->Scale(volume_);

    // SAFETY: `audio_data` points to a WASAPI-allocated buffer of
    // `packet_size_bytes_` bytes. `num_filled_bytes` is guaranteed to be <=
    // `packet_size_bytes_` by the check above.
    auto dest_span = UNSAFE_BUFFERS(
        base::span<uint8_t>(audio_data, static_cast<size_t>(num_filled_bytes)));

    if (enable_audio_offload_) {
      audio_bus_->ToInterleavedBytesPartial<SignedInt16SampleTypeTraits>(
          0, dest_span);
    } else {
      // We skip clipping since that occurs at the shared memory boundary.
      audio_bus_->ToInterleavedBytesPartial<Float32SampleTypeTraitsNoClip>(
          0, dest_span);
    }

    peak_detector_->FindPeak(audio_bus_.get());

    // Release the buffer space acquired in the GetBuffer() call.
    // Render silence if we were not able to fill up the buffer totally.
    DWORD flags = (num_filled_bytes < packet_size_bytes_)
                      ? AUDCLNT_BUFFERFLAGS_SILENT
                      : 0;
    audio_render_client_->ReleaseBuffer(packet_size_frames_, flags);

    num_written_frames_ += packet_size_frames_;
  }

  return S_OK;
}

HRESULT WASAPIAudioOutputStream::ExclusiveModeInitialization(
    IAudioClient* client,
    HANDLE event_handle,
    uint32_t* endpoint_buffer_size) {
  DCHECK_EQ(share_mode_, AUDCLNT_SHAREMODE_EXCLUSIVE);

  float f = (1000.0 * packet_size_frames_) / format_.Format.nSamplesPerSec;
  REFERENCE_TIME requested_buffer_duration =
      static_cast<REFERENCE_TIME>(f * 10000.0 + 0.5);

  DWORD stream_flags = AUDCLNT_STREAMFLAGS_NOPERSIST;
  bool use_event =
      (event_handle != nullptr && event_handle != INVALID_HANDLE_VALUE);
  if (use_event)
    stream_flags |= AUDCLNT_STREAMFLAGS_EVENTCALLBACK;
  DVLOG(2) << "stream_flags: 0x" << std::hex << stream_flags;

  // Initialize the audio stream between the client and the device.
  // For an exclusive-mode stream that uses event-driven buffering, the
  // caller must specify nonzero values for hnsPeriodicity and
  // hnsBufferDuration, and the values of these two parameters must be equal.
  // The Initialize method allocates two buffers for the stream. Each buffer
  // is equal in duration to the value of the hnsBufferDuration parameter.
  // Following the Initialize call for a rendering stream, the caller should
  // fill the first of the two buffers before starting the stream.
  HRESULT hr = S_FALSE;
  hr = client->Initialize(AUDCLNT_SHAREMODE_EXCLUSIVE, stream_flags,
                          requested_buffer_duration, requested_buffer_duration,
                          reinterpret_cast<WAVEFORMATEX*>(&format_), nullptr);
  if (FAILED(hr)) {
    if (hr == AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED) {
      LOG(ERROR) << "AUDCLNT_E_BUFFER_SIZE_NOT_ALIGNED";

      UINT32 aligned_buffer_size = 0;
      client->GetBufferSize(&aligned_buffer_size);
      DVLOG(1) << "Use aligned buffer size instead: " << aligned_buffer_size;

      // Calculate new aligned periodicity. Each unit of reference time
      // is 100 nanoseconds.
      REFERENCE_TIME aligned_buffer_duration = static_cast<REFERENCE_TIME>(
          (10000000.0 * aligned_buffer_size / format_.Format.nSamplesPerSec) +
          0.5);

      // It is possible to re-activate and re-initialize the audio client
      // at this stage but we bail out with an error code instead and
      // combine it with a log message which informs about the suggested
      // aligned buffer size which should be used instead.
      DVLOG(1) << "aligned_buffer_duration: "
               << static_cast<double>(aligned_buffer_duration / 10000.0)
               << " [ms]";
    } else if (hr == AUDCLNT_E_INVALID_DEVICE_PERIOD) {
      // We will get this error if we try to use a smaller buffer size than
      // the minimum supported size (usually ~3ms on Windows 7).
      LOG(ERROR) << "AUDCLNT_E_INVALID_DEVICE_PERIOD";
    }
    return hr;
  }

  if (use_event) {
    hr = client->SetEventHandle(event_handle);
    if (FAILED(hr)) {
      DVLOG(1) << "IAudioClient::SetEventHandle: " << std::hex << hr;
      return hr;
    }
  }

  UINT32 buffer_size_in_frames = 0;
  hr = client->GetBufferSize(&buffer_size_in_frames);
  if (FAILED(hr)) {
    DVLOG(1) << "IAudioClient::GetBufferSize: " << std::hex << hr;
    return hr;
  }

  *endpoint_buffer_size = buffer_size_in_frames;
  DVLOG(2) << "endpoint buffer size: " << buffer_size_in_frames;
  return hr;
}

void WASAPIAudioOutputStream::StopThread() {
  if (render_thread_) {
    if (render_thread_->HasBeenStarted()) {
      // Wait until the thread completes and perform cleanup.
      SetEvent(stop_render_event_.Get());
      render_thread_->Join();
    }

    render_thread_.reset();
    peak_detector_.reset();

    // Ensure that we don't quit the main thread loop immediately next
    // time Start() is called.
    ResetEvent(stop_render_event_.Get());
  }

  source_ = nullptr;
}

void WASAPIAudioOutputStream::ReportAndResetStats() {
  SystemGlitchReporter::Stats stats =
      glitch_detector_->GetLongTermStatsAndReset();
  SendLogMessage(base::StringPrintf(
      "%s => (num_glitches_detected=[%d], cumulative_audio_lost=[%llu ms], "
      "largest_glitch=[%llu ms])",
      __func__, stats.glitches_detected,
      stats.total_glitch_duration.InMilliseconds(),
      stats.largest_glitch_duration.InMilliseconds()));
}

void WASAPIAudioOutputStream::StartAudioSessionEventListener() {
  DCHECK_EQ(GetCurrentThreadId(), creating_thread_id_.raw());

  if (session_listener_) {
    // Already started listening!
    return;
  }

  HRESULT hr = audio_client_->GetService(IID_PPV_ARGS(&audio_session_control_));
  if (FAILED(hr)) {
    SendLogMessage(base::StrCat(
        {__func__,
         " => (ERROR: IAudioClient::GetService(IAudioSessionControl)=[",
         ErrorToString(hr), "])"}));
    return;
  }

  session_listener_ = Microsoft::WRL::Make<AudioSessionEventListener>(
      base::BindPostTaskToCurrentDefault(
          base::BindOnce(&WASAPIAudioOutputStream::OnDeviceChanged,
                         weak_factory_.GetWeakPtr())));

  hr = audio_session_control_->RegisterAudioSessionNotification(
      session_listener_.Get());
  if (FAILED(hr)) {
    SendLogMessage(base::StrCat(
        {__func__,
         " => (ERROR: "
         "IAudioSessionControl::RegisterAudioSessionNotification=[",
         ErrorToString(hr), "])"}));
  }
}

void WASAPIAudioOutputStream::StopAudioSessionEventListener() {
  DCHECK_EQ(GetCurrentThreadId(), creating_thread_id_.raw());

  if (!session_listener_) {
    // Already stopped listening!
    return;
  }

  HRESULT hr = audio_session_control_->UnregisterAudioSessionNotification(
      session_listener_.Get());
  if (FAILED(hr)) {
    SendLogMessage(base::StrCat(
        {__func__,
         " => (ERROR: "
         "IAudioSessionControl::UnregisterAudioSessionNotification=[",
         ErrorToString(hr), "])"}));
  }

  audio_session_control_.Reset();
  session_listener_.Reset();
}

void WASAPIAudioOutputStream::OnDeviceChanged() {
  DCHECK_EQ(GetCurrentThreadId(), creating_thread_id_.raw());
  SendLogMessage(base::StrCat(
      {__func__, "([has_source=", source_ ? "true" : "false", "])"}));

  device_changed_ = true;
  if (source_)
    source_->OnError(AudioSourceCallback::ErrorType::kDeviceChange);
}

void WASAPIAudioOutputStream::LogAudioSessionVolumes(
    bool communications_session) {
  TRACE_EVENT("audio", "WASAPIAudioOutputStream::LogAudioSessionVolumes");
  DCHECK_EQ(GetCurrentThreadId(), creating_thread_id_.raw());
  DCHECK(audio_client_);

  // Chrome does not set AUDCLNT_STREAMFLAGS_NOPERSIST (see
  // CoreAudioUtil::SharedModeInitialize()), so Windows restores the session
  // volume state that was saved for this executable on this endpoint. Other
  // applications can modify that state, and the per-channel volumes are not
  // shown in the Windows volume mixer. See https://crbug.com/584258005.
  //
  // Total session gain for channel i:
  //   session_volume * session_channel_volumes[i] * (session_muted ? 0 : 1).
  // The endpoint (system) volume is applied later, per device, and is not part
  // of the session.
  const char* session_name =
      communications_session ? "communications" : "default";

  // Part 1: the per-app volume and mute (ISimpleAudioVolume). These are the
  // slider and mute button of the app in the Windows volume mixer.
  float session_volume = 1.0f;
  BOOL raw_muted = FALSE;
  Microsoft::WRL::ComPtr<ISimpleAudioVolume> simple_audio_volume;
  HRESULT hr = audio_client_->GetService(IID_PPV_ARGS(&simple_audio_volume));
  if (SUCCEEDED(hr)) {
    hr = simple_audio_volume->GetMasterVolume(&session_volume);
  }
  if (SUCCEEDED(hr)) {
    hr = simple_audio_volume->GetMute(&raw_muted);
  }
  // The volumes come from saved registry data that other applications can
  // write, so reject values that are not finite.
  if (SUCCEEDED(hr) && !std::isfinite(session_volume)) {
    hr = E_UNEXPECTED;
  }
  if (FAILED(hr)) {
    SendLogMessage(
        base::StringPrintf("%s => (session=[%s], ISimpleAudioVolume=[%s])",
                           __func__, session_name, ErrorToString(hr).c_str()));
    RecordSessionVolumeState(AudioOutputSessionVolumeState::kQueryFailed);
    return;
  }
  const bool session_muted = raw_muted != FALSE;

  // Part 2: the per-channel volumes (IChannelAudioVolume), one per session
  // channel. Not shown in the Windows volume mixer.
  Microsoft::WRL::ComPtr<IChannelAudioVolume> channel_audio_volume;
  UINT32 channel_count = 0;
  hr = audio_client_->GetService(IID_PPV_ARGS(&channel_audio_volume));
  if (SUCCEEDED(hr)) {
    hr = channel_audio_volume->GetChannelCount(&channel_count);
  }
  if (SUCCEEDED(hr) &&
      (channel_count == 0 ||
       channel_count > static_cast<UINT32>(limits::kMaxChannels))) {
    hr = E_UNEXPECTED;
  }
  std::vector<float> channel_volumes;
  if (SUCCEEDED(hr)) {
    channel_volumes.resize(channel_count);
    hr = channel_audio_volume->GetAllVolumes(channel_count,
                                             channel_volumes.data());
  }
  if (SUCCEEDED(hr) && !std::ranges::all_of(channel_volumes, [](float volume) {
        return std::isfinite(volume);
      })) {
    hr = E_UNEXPECTED;
  }
  if (FAILED(hr)) {
    // Keep the values from part 1 in the log.
    SendLogMessage(base::StringPrintf(
        "%s => (session=[%s], session_volume=[%.4f], session_muted=[%s], "
        "IChannelAudioVolume=[%s])",
        __func__, session_name, session_volume,
        session_muted ? "true" : "false", ErrorToString(hr).c_str()));
    RecordSessionVolumeState(AudioOutputSessionVolumeState::kQueryFailed);
    return;
  }

  // The lowest session gain over all channels, ignoring mute.
  const float min_volume_gain =
      session_volume * std::ranges::min(channel_volumes);
  std::string min_gain_str = "-inf dB";
  if (min_volume_gain > 0.0f) {
    min_gain_str =
        base::StringPrintf("%.1f dB", 20.0 * std::log10(min_volume_gain));
  }

  std::string channel_volumes_str;
  for (size_t i = 0; i < channel_volumes.size(); ++i) {
    base::StringAppendF(&channel_volumes_str, "%s%.4f", i > 0 ? ", " : "",
                        channel_volumes[i]);
  }
  // The log shows the gain that is heard, so it is -inf dB when muted. UMA
  // uses the volumes, which Windows keeps while the session is muted.
  SendLogMessage(base::StringPrintf(
      "%s => (session=[%s], session_volume=[%.4f], session_muted=[%s], "
      "session_channel_volumes=[%s], min_channel_session_gain=[%s])",
      __func__, session_name, session_volume, session_muted ? "true" : "false",
      channel_volumes_str.c_str(),
      session_muted ? "-inf dB" : min_gain_str.c_str()));

  RecordAudioSessionVolumeHistograms(session_volume, session_muted,
                                     channel_volumes);
}

// static
void WASAPIAudioOutputStream::RecordAudioSessionVolumeHistograms(
    float session_volume,
    bool session_muted,
    base::span<const float> channel_volumes) {
  CHECK(!channel_volumes.empty());
  const auto [min_channel_volume, max_channel_volume] =
      std::ranges::minmax(channel_volumes);
  const bool session_volume_reduced = session_volume < kReducedVolumeThreshold;
  const bool channel_volume_reduced =
      min_channel_volume < kReducedVolumeThreshold;
  RecordSessionVolumeState(GetSessionVolumeState(
      session_muted, session_volume_reduced, channel_volume_reduced));

  // Each part is recorded on its own, whether or not the session is muted, so
  // that a reduced session volume (the volume mixer slider) does not hide the
  // exact value of the per-channel volumes, and vice versa.
  if (session_volume_reduced) {
    RecordSessionAttenuation("SessionVolume", session_volume);
  }
  if (channel_volume_reduced) {
    // A mono session has nothing to compare with and counts as uniform.
    const bool unequal =
        max_channel_volume - min_channel_volume > kEqualChannelVolumeTolerance;
    RecordSessionAttenuation(
        unequal ? "UnequalChannelVolume" : "UniformChannelVolume",
        min_channel_volume);
  }
}

void WASAPIAudioOutputStream::SetupWaveFormat(
    ChannelConfig device_channel_config,
    int device_channels) {
  // We use the WAVE_FORMAT_EXTENSIBLE structure to ensure that multiple
  // channel ordering
  // and high precision data can be supported.
  // Begin with the WAVEFORMATEX structure that specifies the basic format.
  WAVEFORMATEX* format = &format_.Format;
  // Override for audio offload.
  if (enable_audio_offload_) {
    format_.SubFormat = KSDATAFORMAT_SUBTYPE_PCM;
    format->wBitsPerSample = 16;
    packet_size_bytes_ = params_.GetBytesPerBuffer(kSampleFormatS16);
  } else {
    format->wBitsPerSample = sizeof(float) * 8;
    format_.SubFormat = KSDATAFORMAT_SUBTYPE_IEEE_FLOAT;
    packet_size_bytes_ = params_.GetBytesPerBuffer(kSampleFormatF32);
  }
  format->wFormatTag = WAVE_FORMAT_EXTENSIBLE;
  format->nChannels = params_.channels();
  format->nSamplesPerSec = params_.sample_rate();
  format->nBlockAlign = (format->wBitsPerSample / 8) * format->nChannels;
  format->nAvgBytesPerSec = format->nSamplesPerSec * format->nBlockAlign;
  format->cbSize = sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX);

  // Add the parts which are unique to WAVE_FORMAT_EXTENSIBLE.
  format_.Samples.wValidBitsPerSample = format->wBitsPerSample;
  format_.dwChannelMask =
      ResolveChannelMask(params_, device_channel_config, device_channels);

  // Store size (in different units) of audio packets which we expect to
  // get from the audio endpoint device in each render event.
  packet_size_frames_ = params_.frames_per_buffer();

#if BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)
  if (params_.format() == AudioParameters::AUDIO_BITSTREAM_DTS) {
    format_.SubFormat = KSDATAFORMAT_SUBTYPE_IEC61937_DTS;
    format->wBitsPerSample = 16;
    format->nChannels = 2;
    format_.dwChannelMask = KSAUDIO_SPEAKER_STEREO;
    format_.Samples.wValidBitsPerSample = format->wBitsPerSample;
    format->nBlockAlign = (format->wBitsPerSample / 8) * format->nChannels;
    format->nAvgBytesPerSec = format->nSamplesPerSec * format->nBlockAlign;
    packet_size_frames_ = 512;
    packet_size_bytes_ = params_.GetBytesPerBuffer(kSampleFormatS16);
  }
#endif  // BUILDFLAG(ENABLE_PLATFORM_DTS_AUDIO)
  SendLogMessage(
      base::StrCat({__func__, " => (audio engine format=[",
                    CoreAudioUtil::WaveFormatToString(&format_), "])"}));

  SendLogMessage(base::StringPrintf(
      "%s => (packet size=[%zu bytes/%zu audio frames/%.3f ms])", __func__,
      packet_size_bytes_, packet_size_frames_,
      params_.GetBufferDuration().InMillisecondsF()));
}

}  // namespace media
