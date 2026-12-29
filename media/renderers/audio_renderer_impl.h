// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Audio rendering unit utilizing an AudioRendererSink to output data.
//
// This class lives inside three threads during it's lifetime, namely:
// 1. Render thread
//    Where the object is created.
// 2. Media thread (provided via constructor)
//    All AudioDecoder methods are called on this thread.
// 3. Audio thread created by the AudioRendererSink.
//    Render() is called here where audio data is decoded into raw PCM data.
//
// AudioRendererImpl talks to an AudioRendererAlgorithm that takes care of
// queueing audio data and stretching/shrinking audio data when playback rate !=
// 1.0 or 0.0.

#ifndef MEDIA_RENDERERS_AUDIO_RENDERER_IMPL_H_
#define MEDIA_RENDERERS_AUDIO_RENDERER_IMPL_H_

#include <stdint.h>

#include <memory>
#include <optional>

#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/power_monitor/power_observer.h"
#include "base/sequence_checker.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "media/base/audio_decoder.h"
#include "media/base/audio_decoder_config.h"
#include "media/base/audio_renderer.h"
#include "media/base/audio_renderer_sink.h"
#include "media/base/channel_layout.h"
#include "media/base/decryptor.h"
#include "media/base/media_log.h"
#include "media/base/time_source.h"
#include "media/filters/audio_renderer_algorithm.h"
#include "media/filters/decoder_stream.h"
#include "media/renderers/renderer_impl_factory.h"

namespace base {
class TickClock;
}  // namespace base

namespace media {

// Kill switch for resetting implausibly large (>20s) OS/hardware rendering
// delays in AudioRendererImpl::Render() to zero. Remove after M160 stable.
// TODO(crbug.com/579139544): Revisit once AudioTimestampHelper::TimeToFrames()
// and FramesToTime() saturate without overflow.
MEDIA_EXPORT BASE_DECLARE_FEATURE(kResetExcessiveAudioRenderingDelay);

class AudioBufferConverter;
class AudioBus;
class AudioClock;
class NullAudioSink;
class SpeechRecognitionClient;

class MEDIA_EXPORT AudioRendererImpl
    : public AudioRenderer,
      public TimeSource,
      public base::PowerSuspendObserver,
      public AudioRendererSink::RenderCallback {
 public:
  using PlayDelayCBForTesting = base::RepeatingCallback<void(base::TimeDelta)>;

  // Send the audio to the speech recognition service for caption transcription.
  using TranscribeAudioCallback =
      base::RepeatingCallback<void(scoped_refptr<AudioBuffer>)>;

  using EnableSpeechRecognitionCallback =
      base::OnceCallback<void(TranscribeAudioCallback)>;

  // |task_runner| is the thread on which AudioRendererImpl will execute.
  //
  // |sink| is used as the destination for the rendered audio.
  //
  // |decoders| contains the AudioDecoders to use when initializing.
  AudioRendererImpl(
      const scoped_refptr<base::SequencedTaskRunner>& task_runner,
      scoped_refptr<AudioRendererSink> sink,
      const CreateAudioDecodersCB& create_audio_decoders_cb,
      MediaLog* media_log,
      MediaPlayerLoggingID media_player_id,
      SpeechRecognitionClient* speech_recognition_client = nullptr);

  AudioRendererImpl(const AudioRendererImpl&) = delete;
  AudioRendererImpl& operator=(const AudioRendererImpl&) = delete;

  ~AudioRendererImpl() override;

  // TimeSource implementation.
  void StartTicking() override;
  void StopTicking() override;
  void SetPlaybackRate(double rate) override;
  void SetMediaTime(base::TimeDelta time) override;
  base::TimeDelta CurrentMediaTime() override;
  bool GetWallClockTimes(
      const std::vector<base::TimeDelta>& media_timestamps,
      std::vector<base::TimeTicks>* wall_clock_times) override;

  // AudioRenderer implementation.
  void Initialize(DemuxerStream* stream,
                  CdmContext* cdm_context,
                  RendererClient* client,
                  PipelineStatusCallback init_cb) override;
  TimeSource* GetTimeSource() override;
  void Flush(base::OnceClosure callback) override;
  void StartPlaying() override;
  void SetVolume(float volume) override;
  void SetLatencyHint(std::optional<base::TimeDelta> latency_hint) override;
  void SetPreservesPitch(bool preserves_pitch) override;
  void SetRenderMutedAudio(bool render_muted_audio) override;
  void SetWasPlayedWithUserActivationAndHighMediaEngagement(
      bool was_played_with_user_activation_and_high_media_engagement) override;

  // base::PowerSuspendObserver implementation.
  void OnSuspend() override;
  void OnResume() override;

  void SetPlayDelayCBForTesting(PlayDelayCBForTesting cb);
  bool was_unmuted_for_testing() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return was_unmuted_;
  }

  void decoded_audio_ready_for_testing() {
    DecodedAudioReady(base::unexpected(DecoderStatus::Codes::kFailed));
  }

 private:
  friend class AudioRendererImplTest;

  // Important detail: being in kPlaying doesn't imply that audio is being
  // rendered. Rather, it means that the renderer is ready to go. The actual
  // rendering of audio is controlled via Start/StopRendering().
  // Audio renderer can be reinitialized completely by calling Initialize again
  // when it is in a kFlushed state.
  //
  //   kUninitialized
  //  +----> | Initialize()
  //  |      |
  //  |      V
  //  | kInitializing
  //  |      | Decoders initialized
  //  |      |
  //  |      V            Decoders reset
  //  +-  kFlushed <------------------ kFlushing
  //      ^  | StartPlaying()             ^
  //      |  |                            |
  //      |  |                            | Flush()
  //      |  `---------> kPlaying --------'
  //      |               ^    |
  //      |               |    |
  //      |               |    V
  //      `-------- kReinitializingSink
  //
  enum State {
    kUninitialized,
    kInitializing,
    kFlushing,
    kFlushed,
    kReinitializingSink,
    kPlaying
  };

  // Called after hardware device information is available.
  void OnDeviceInfoReceived(DemuxerStream* stream,
                            CdmContext* cdm_context,
                            OutputDeviceInfo output_device_info);

  void InitializeSink() VALID_CONTEXT_REQUIRED(sequence_checker_);

  // Called when the channel count of the decoded buffer from the audio decoder
  // has changed.
  void OnSourceChannelCountChanged(OutputDeviceInfo /* output_device_info */);

  // Callback from the audio decoder delivering decoded audio samples.
  void DecodedAudioReady(AudioDecoderStream::ReadResult result);

  // Handles buffers that come out of decoder (MSE: after passing through
  // |buffer_converter_|).
  // Returns true if more buffers are needed.
  bool HandleDecodedBuffer_Locked(scoped_refptr<AudioBuffer> buffer)
      EXCLUSIVE_LOCKS_REQUIRED(lock_) VALID_CONTEXT_REQUIRED(sequence_checker_);

  // Helper functions for DecodeStatus values passed to
  // DecodedAudioReady().
  void HandleAbortedReadOrDecodeError(PipelineStatus status)
      EXCLUSIVE_LOCKS_REQUIRED(lock_) VALID_CONTEXT_REQUIRED(sequence_checker_);

  void StartRendering_Locked() EXCLUSIVE_LOCKS_REQUIRED(lock_)
      VALID_CONTEXT_REQUIRED(sequence_checker_);
  void StopRendering_Locked(AudioRendererSink::PauseReason pause_reason)
      EXCLUSIVE_LOCKS_REQUIRED(lock_) VALID_CONTEXT_REQUIRED(sequence_checker_);

  // AudioRendererSink::RenderCallback implementation.
  //
  // NOTE: These are called on the audio callback thread!
  //
  // Render() fills the given buffer with audio data by delegating to its
  // |algorithm_|. Render() also takes care of updating the clock.
  // Returns the number of frames copied into |audio_bus|, which may be less
  // than or equal to the initial number of frames in |audio_bus|
  //
  // If this method returns fewer frames than the initial number of frames in
  // |audio_bus|, it could be a sign that the pipeline is stalled or unable to
  // stream the data fast enough.  In such scenarios, the callee should zero out
  // unused portions of their buffer to play back silence.
  //
  // Render() updates the pipeline's playback timestamp. If Render() is
  // not called at the same rate as audio samples are played, then the reported
  // timestamp in the pipeline will be ahead of the actual audio playback. In
  // this case |delay| should be used to indicate when in the future
  // should the filled buffer be played.
  int Render(base::TimeDelta delay,
             base::TimeTicks delay_timestamp,
             const AudioGlitchInfo& glitch_info,
             AudioBus* dest) override;
  void OnRenderError() override;

  // Helper methods that schedule an asynchronous read from the decoder as long
  // as there isn't a pending read.
  //
  // Must be called on |task_runner_|.
  void AttemptRead() LOCKS_EXCLUDED(lock_);
  void AttemptRead_Locked() EXCLUSIVE_LOCKS_REQUIRED(lock_)
      VALID_CONTEXT_REQUIRED(sequence_checker_);
  bool CanRead_Locked() EXCLUSIVE_LOCKS_REQUIRED(lock_);
  void ChangeState_Locked(State new_state) EXCLUSIVE_LOCKS_REQUIRED(lock_)
      VALID_CONTEXT_REQUIRED(sequence_checker_);

  // Returns true if the data in the buffer is all before |start_timestamp_|.
  // This can only return true while in the kPlaying state.
  bool IsBeforeStartTime(const AudioBuffer& buffer)
      EXCLUSIVE_LOCKS_REQUIRED(lock_) VALID_CONTEXT_REQUIRED(sequence_checker_);

  // Called upon AudioDecoderStream initialization, or failure thereof
  // (indicated by the value of |success|).
  void OnAudioDecoderStreamInitialized(bool success);

  void FinishInitialization(PipelineStatus status)
      VALID_CONTEXT_REQUIRED(sequence_checker_);
  void FinishFlush() VALID_CONTEXT_REQUIRED(sequence_checker_);

  // Callback functions to be called on |client_|.
  void OnPlaybackError(PipelineStatus error);
  void OnPlaybackEnded();
  void OnStatisticsUpdate(const PipelineStatistics& stats);
  void OnBufferingStateChange(BufferingState state);
  void OnWaiting(WaitingReason reason);

  // Generally called by the AudioDecoderStream when a config change occurs. May
  // also be called internally with an empty config to reset config-based state.
  // Will notify RenderClient when called with a valid config.
  void OnConfigChange(const AudioDecoderConfig& config);

  // Used to initiate the flush operation once all pending reads have
  // completed.
  void DoFlush_Locked() EXCLUSIVE_LOCKS_REQUIRED(lock_)
      VALID_CONTEXT_REQUIRED(sequence_checker_);

  // Called when the |decoder_|.Reset() has completed.
  void ResetDecoderDone();

  // Updates |buffering_state_| and fires |buffering_state_cb_|.
  void SetBufferingState_Locked(BufferingState buffering_state)
      EXCLUSIVE_LOCKS_REQUIRED(lock_);

  // Configure's the channel mask for `algorithm_`. Must be called if the layout
  // changes. Expect the layout in `last_decoded_channel_layout_config_`.
  void ConfigureChannelMask() EXCLUSIVE_LOCKS_REQUIRED(lock_)
      VALID_CONTEXT_REQUIRED(sequence_checker_);

  void EnableSpeechRecognition();
  void TranscribeAudio(scoped_refptr<media::AudioBuffer> buffer);

  void MaybeStartRealSink() VALID_CONTEXT_REQUIRED(sequence_checker_);
  void SuspendRealSink() VALID_CONTEXT_REQUIRED(sequence_checker_);

  // Returns the delta between AudioClock::back_timestamp() and
  // AudioRendererAlgorithm::FrontTimestamp().
  base::TimeDelta CalculateClockAndAlgorithmDrift() const
      EXCLUSIVE_LOCKS_REQUIRED(lock_);

  // Updates `audio_clock_`, handles EOS draining and underflow, and signals
  // playback end after `Render()` fills the output buffer.
  void HandleRenderedFrames_Locked(int frames_written,
                                   int frames_requested,
                                   int64_t frames_delayed,
                                   double effective_playback_rate,
                                   base::TimeTicks prev_render_time)
      EXCLUSIVE_LOCKS_REQUIRED(lock_);

  const scoped_refptr<base::SequencedTaskRunner> task_runner_;

  // This dangling raw_ptr occurred in:
  // blink_unittests: WebMediaPlayerImplTest.MediaPositionState_Playing
  // https://ci.chromium.org/ui/p/chromium/builders/try/linux-rel/1425332/test-results?q=ExactID%3Aninja%3A%2F%2Fthird_party%2Fblink%2Frenderer%2Fcontroller%3Ablink_unittests%2FWebMediaPlayerImplTest.MediaPositionState_Playing+VHash%3A896f1103f2d1008d
  const raw_ptr<MediaLog, FlakyDanglingUntriaged> media_log_;

  const MediaPlayerLoggingID player_id_;

  // Overridable tick clock for testing.
  raw_ptr<const base::TickClock> tick_clock_;

  // Cached copy of audio params that the renderer is initialized with.
  // Read on the audio thread in `Render()`, and only mutated on `task_runner_`
  // while both `sink_` and `null_sink_` are stopped.
  AudioParameters audio_parameters_;

  // Ensures we don't issue log spam when absurd delay values are encountered.
  int num_absurd_delay_warnings_ = 0;

  // Constructed on the render thread and used/destroyed on `task_runner_`.
  SEQUENCE_CHECKER(sequence_checker_);

  std::unique_ptr<AudioBufferConverter> buffer_converter_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // Whether or not we expect to handle config changes.
  bool expecting_config_changes_ GUARDED_BY_CONTEXT(sequence_checker_) = false;

  // Stores the last decoder config that was passed to
  // RendererClient::OnAudioConfigChange. Used to prevent signaling config
  // to the upper layers when when the new config is the same.
  AudioDecoderConfig current_decoder_config_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // The sink (destination) for rendered audio. |sink_| must only be accessed
  // on |task_runner_|. |sink_| must never be called under |lock_| or else we
  // may deadlock between |task_runner_| and the audio callback thread.
  //
  // When a muted playback starts up, |sink_| will be unused until the playback
  // is unmuted. During this time |null_sink_| will be used.
  scoped_refptr<AudioRendererSink> sink_ GUARDED_BY_CONTEXT(sequence_checker_);

  // For muted playbacks we don't use a real sink. Unused if the playback is
  // unmuted.
  scoped_refptr<NullAudioSink> null_sink_ GUARDED_BY_CONTEXT(sequence_checker_);

  // True if |sink_| has not yet been started.
  bool real_sink_needs_start_ GUARDED_BY_CONTEXT(sequence_checker_) = false;

  std::unique_ptr<AudioDecoderStream> audio_decoder_stream_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // TODO(servolk): Consider using DecoderFactory here instead of the
  // CreateAudioDecodersCB.
  CreateAudioDecodersCB create_audio_decoders_cb_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // Passed in during Initialize().
  raw_ptr<DemuxerStream> demuxer_stream_ GUARDED_BY_CONTEXT(sequence_checker_) =
      nullptr;

  raw_ptr<RendererClient> client_ GUARDED_BY_CONTEXT(sequence_checker_) =
      nullptr;

  // Callback provided during Initialize().
  PipelineStatusCallback init_cb_ GUARDED_BY_CONTEXT(sequence_checker_);

  // Callback provided to Flush().
  base::OnceClosure flush_cb_ GUARDED_BY_CONTEXT(sequence_checker_);

  // Memory usage of |algorithm_| recorded during the last
  // HandleDecodedBuffer_Locked() call.
  int64_t last_audio_memory_usage_ GUARDED_BY_CONTEXT(sequence_checker_) = 0;

  // Sample rate of the last decoded audio buffer. Allows for detection of
  // sample rate changes due to implicit AAC configuration change.
  int last_decoded_sample_rate_ GUARDED_BY_CONTEXT(sequence_checker_) = 0;

  // Channel layout and count of the last decoded audio buffer. Used to detect
  // layout changes and to configure the channel mask given to `algorithm_` for
  // efficient playback rate changes.
  ChannelLayoutConfig last_decoded_channel_layout_config_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // Whether the stream is possibly encrypted.
  bool is_encrypted_ GUARDED_BY_CONTEXT(sequence_checker_) = false;

  // Cached volume provided by SetVolume().
  float volume_ GUARDED_BY_CONTEXT(sequence_checker_) =
      1.0f;  // Default unmuted.

  // A flag indicating whether the audio stream was ever unmuted.
  bool was_unmuted_ GUARDED_BY_CONTEXT(sequence_checker_) = false;

  bool render_muted_audio_ GUARDED_BY_CONTEXT(sequence_checker_) = false;

  // Keeps track of whether we should be rendering.
  bool rendering_ GUARDED_BY_CONTEXT(sequence_checker_) = false;

  // Passed to |algorithm_|. Indicates whether |algorithm_| should or should not
  // make pitch adjustments at playbacks other than 1.0.
  bool preserves_pitch_ GUARDED_BY_CONTEXT(sequence_checker_) = true;

  bool was_played_with_user_activation_and_high_media_engagement_
      GUARDED_BY_CONTEXT(sequence_checker_) = false;

  // The media timestamp to begin playback at after seeking. Set via
  // SetMediaTime().
  base::TimeDelta start_timestamp_ GUARDED_BY_CONTEXT(sequence_checker_);

#if !BUILDFLAG(IS_ANDROID)
  raw_ptr<SpeechRecognitionClient, DanglingUntriaged> speech_recognition_client_
      GUARDED_BY_CONTEXT(sequence_checker_);
  TranscribeAudioCallback transcribe_audio_callback_
      GUARDED_BY_CONTEXT(sequence_checker_);

  // Whether there was a discontinuity in the audio's presentation timestamps,
  // and we should send a new PTS to `speech_recognition_client_`.
  bool send_pts_for_transcription_ GUARDED_BY_CONTEXT(sequence_checker_) = true;
#endif

  // After Initialize() has completed, all variables below must be accessed
  // under |lock_|. ------------------------------------------------------------
  base::Lock lock_;

  // Algorithm for scaling audio.
  double playback_rate_ GUARDED_BY(lock_) = 0.0;
  std::unique_ptr<AudioRendererAlgorithm> algorithm_ GUARDED_BY(lock_);

  // Stored value from last call to SetLatencyHint(). Passed to |algorithm_|
  // during Initialize().
  std::optional<base::TimeDelta> latency_hint_ GUARDED_BY(lock_);

  // Simple state tracking variable.
  State state_ = kUninitialized;

  BufferingState buffering_state_ GUARDED_BY(lock_) = BUFFERING_HAVE_NOTHING;

  // Keeps track of whether the sink is currently playing.
  bool sink_playing_ = false;

  // Keep track of our outstanding read to |decoder_|.
  bool pending_read_ GUARDED_BY(lock_) = false;

  // Keeps track of whether we received and rendered the end of stream buffer.
  bool received_end_of_stream_ GUARDED_BY(lock_) = false;
  bool rendered_end_of_stream_ GUARDED_BY(lock_) = false;

  std::unique_ptr<AudioClock> audio_clock_ GUARDED_BY(lock_);

  // The media timestamp to signal end of audio playback. Determined during
  // Render() when writing the final frames of decoded audio data.
  base::TimeDelta ended_timestamp_ GUARDED_BY(lock_);

  // Set every Render() and used to provide an interpolated time value to
  // CurrentMediaTimeForSyncingVideo().
  base::TimeTicks last_render_time_ GUARDED_BY(lock_);

  // Set to the value of |last_render_time_| when StopRendering_Locked() is
  // called for any reason.  Cleared by the next successful Render() call after
  // being used to adjust for lost time between the last call.
  base::TimeTicks stop_rendering_time_ GUARDED_BY(lock_);

  // Set upon receipt of the first decoded buffer after a StartPlayingFrom().
  // Used to determine how long to delay playback.
  base::TimeDelta first_packet_timestamp_ GUARDED_BY(lock_);

  // Set by OnSuspend() and OnResume() to indicate when the system is about to
  // suspend/is suspended and when it resumes.
  bool is_suspending_ GUARDED_BY(lock_) = false;

  // Whether to pass compressed audio bitstream to audio sink directly.
  bool is_passthrough_ = false;

  // Set and used only in tests to report positive play_delay values in
  // Render().
  PlayDelayCBForTesting play_delay_cb_for_testing_;

  // End variables which must be accessed under |lock_|. ----------------------

  // Initialized once in the constructor so audio-thread callbacks can copy it
  // without calling `weak_factory_.GetWeakPtr()`. Must be declared before
  // `weak_factory_`.
  base::WeakPtr<AudioRendererImpl> weak_this_;

  // NOTE: Weak pointers must be invalidated before all other member variables.
  base::WeakPtrFactory<AudioRendererImpl> weak_factory_{this};
};

}  // namespace media

#endif  // MEDIA_RENDERERS_AUDIO_RENDERER_IMPL_H_
