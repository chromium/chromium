// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef THIRD_PARTY_BLINK_RENDERER_MODULES_WEBAUDIO_AUDIO_CONTEXT_H_
#define THIRD_PARTY_BLINK_RENDERER_MODULES_WEBAUDIO_AUDIO_CONTEXT_H_

#include <atomic>
#include <optional>

#include "base/gtest_prod_util.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "media/mojo/mojom/media_player.mojom-blink.h"
#include "third_party/blink/public/mojom/mediastream/media_devices.mojom-blink.h"
#include "third_party/blink/public/mojom/permissions/permission.mojom-blink.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom-shared.h"
#include "third_party/blink/public/mojom/webaudio/audio_context_manager.mojom-blink.h"
#include "third_party/blink/public/platform/web_audio_sink_descriptor.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise.h"
#include "third_party/blink/renderer/bindings/core/v8/script_promise_resolver.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_audio_context_options.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_audiosinkinfo_string.h"
#include "third_party/blink/renderer/bindings/modules/v8/v8_union_audiosinkoptions_string.h"
#include "third_party/blink/renderer/core/frame/frame_visibility_observer.h"
#include "third_party/blink/renderer/core/html/media/autoplay_policy.h"
#include "third_party/blink/renderer/core/page/page_visibility_observer.h"
#include "third_party/blink/renderer/modules/webaudio/base_audio_context.h"
#include "third_party/blink/renderer/modules/webaudio/realtime_audio_destination_node.h"
#include "third_party/blink/renderer/platform/audio/audio_frame_stats_accumulator.h"
#include "third_party/blink/renderer/platform/heap/collection_support/heap_deque.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/heap/self_keep_alive.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_associated_receiver.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_associated_remote.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_receiver.h"
#include "third_party/blink/renderer/platform/mojo/heap_mojo_remote.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace gfx {
class Size;
}

namespace blink {

class AudioContextOptions;
class AudioTimestamp;
class AudioPlaybackStats;
class ExceptionState;
class ExecutionContext;
class HTMLMediaElement;
class LocalDOMWindow;
class MediaElementAudioSourceNode;
class MediaStream;
class MediaStreamAudioDestinationNode;
class MediaStreamAudioSourceNode;
class ScriptState;
class V8UnionAudioSinkOptionsOrString;
class WebAudioLatencyHint;

// This is an BaseAudioContext which actually plays sound, unlike an
// OfflineAudioContext which renders sound into a buffer.
class MODULES_EXPORT AudioContext final
    : public BaseAudioContext,
      public mojom::blink::PermissionObserver,
      public mojom::blink::MediaDevicesListener,
      public FrameVisibilityObserver,
      public PageVisibilityObserver,
      public media::mojom::blink::MediaPlayer {
  DEFINE_WRAPPERTYPEINFO();

 public:
  // Errors that can occur when attempting to resume the AudioContext.
  enum class ResumeError {
    // The context is closed; resume is not possible.
    kClosed,
    // The context is interrupted; resume is rejected.
    kInterrupted,
  };

  // SetSinkIdResolver is a helper class that manages the asynchronous operation
  // of AudioContext.setSinkId(). It encapsulates a ScriptPromise that is
  // resolved or rejected based on the success or failure of changing the audio
  // output device.
  class SetSinkIdResolver final : public GarbageCollected<SetSinkIdResolver> {
   public:
    SetSinkIdResolver(ScriptState*,
                      AudioContext&,
                      const V8UnionAudioSinkOptionsOrString&);
    SetSinkIdResolver(const SetSinkIdResolver&) = delete;
    SetSinkIdResolver& operator=(const SetSinkIdResolver&) = delete;
    ~SetSinkIdResolver() = default;

    void Trace(Visitor*) const;

    void Start();

    // Resolves the promise and sets `resolver_` to nullptr.
    void Resolve();

    // Rejects the promise with a DOMException created with the given code and
    // message, and sets `resolver_` to nullptr.
    void RejectWithDOMException(DOMExceptionCode, const String& message);

    // Detaches the resolver without resolving or rejecting.
    void Detach();

    ScriptPromise<IDLUndefined> GetPromise() const;

   private:
    // Will decide whether to resolve or reject the promise based on `status`.
    // After this method returns, `resolver_` is set to nullptr.
    void HandleOutputDeviceStatus(media::OutputDeviceStatus status);

    // This callback function is passed to 'AudioDestinationNode::SetSinkId()'.
    // When the device status is okay, 'NotifySetSinkIdIsDone()' gets invoked.
    void OnSetSinkIdComplete(media::OutputDeviceStatus status);

    WeakMember<AudioContext> audio_context_;
    Member<ScriptPromiseResolver<IDLUndefined>> resolver_;
    WebAudioSinkDescriptor sink_descriptor_;
    bool is_started_ = false;
  };

  static AudioContext* Create(ExecutionContext*,
                              const AudioContextOptions*,
                              ExceptionState&);

  AudioContext(LocalDOMWindow&,
               const WebAudioLatencyHint&,
               std::optional<float> sample_rate,
               WebAudioSinkDescriptor sink_descriptor,
               bool update_echo_cancellation_on_first_start,
               std::optional<uint32_t> render_quantum_frames);
  AudioContext(const AudioContext&) = delete;
  AudioContext& operator=(const AudioContext&) = delete;
  ~AudioContext() override;

  void Trace(Visitor*) const override;

  // For ContextLifeCycleObserver
  void ContextLifecycleStateChanged(
      mojom::blink::FrameLifecycleState state) override;
  void ContextDestroyed() override;
  bool HasPendingActivity() const override;

  bool IsContextCleared() const override;

  bool HasRealtimeConstraint() override { return true; }

  bool IsPullingAudioGraph() const override;

  // Called by handlers of AudioScheduledSourceNode and AudioBufferSourceNode to
  // notify their associated AudioContext when start() is called. It may resume
  // the AudioContext if it is now allowed to start.
  void NotifySourceNodeStart() override;

  bool HandlePreRenderTasks(uint32_t frames_to_process,
                            const AudioIOPosition* output_position,
                            const AudioCallbackMetric* metric,
                            base::TimeDelta playout_delay,
                            const media::AudioGlitchInfo& glitch_info) override;

  // Called at the end of each render quantum.
  void HandlePostRenderTasks() override;

  // mojom::blink::PermissionObserver
  void OnPermissionStatusChange(
      mojom::blink::PermissionStatusWithDetailsPtr status) override;

  // mojom::blink::MediaDevicesListener
  void OnDevicesChanged(mojom::blink::MediaDeviceType,
                        const Vector<WebMediaDeviceInfo>&,
                        bool has_permission) override;

  // FrameVisibilityObserver
  void OnFrameHidden() override;
  void OnFrameShown() override;

  // PageVisibilityObserver
  void PageVisibilityChanged() override;

  // media::mojom::MediaPlayer  implementation.
  void RequestPlay(bool triggered_by_user) override {}
  void RequestPause(bool triggered_by_user) override {}
  void RequestSeekForward(base::TimeDelta seek_time) override {}
  void RequestSeekBackward(base::TimeDelta seek_time) override {}
  void RequestSeekTo(base::TimeDelta seek_time) override {}
  void RequestEnterPictureInPicture(
      const std::optional<gfx::Size>& min_size) override {}
  void RequestMute(bool mute) override {}
  void SetVolumeMultiplier(double multiplier) override;
  void SetPersistentState(bool persistent) override {}
  void SetPowerExperimentState(bool enabled) override {}
  void SetAudioSinkId(const String&) override {}
  void SuspendForFrameClosed() override {}
  void RequestMediaRemoting() override {}
  void RequestVisibility(
      RequestVisibilityCallback request_visibility_cb) override {}
  void RecordAutoPictureInPictureInfo(
      const media::PictureInPictureEventsInfo::AutoPipInfo&
          auto_picture_in_picture_info) override {}
  void RequestSaveVideoFrame() override {}

  // BaseAudioContext override to enable UseCounter.
  // https://webaudio.github.io/web-audio-api/#BaseAudioContext
  V8AudioContextState state() const override;

  // Returns the current state as a std::string for log messages. Uses the
  // non-virtual BaseAudioContext::state() so logging does not record the
  // UseCounters in AudioContext::state(). When formatting log messages,
  // this must be used instead of state().
  std::string GetStateStringForLogMessage() const {
    return BaseAudioContext::state().AsCStr();
  }

  // https://webaudio.github.io/web-audio-api/#AudioContext
  double baseLatency() const;
  double outputLatency() const;
  V8UnionAudioSinkInfoOrString* sinkId() const { return v8_sink_id_.Get(); }
  DEFINE_ATTRIBUTE_EVENT_LISTENER(sinkchange, kSinkchange)
  DEFINE_ATTRIBUTE_EVENT_LISTENER(error, kError)
  AudioTimestamp* getOutputTimestamp(ScriptState*) const;
  ScriptPromise<IDLUndefined> resumeContext(ScriptState*, ExceptionState&);
  ScriptPromise<IDLUndefined> suspendContext(ScriptState*, ExceptionState&);
  ScriptPromise<IDLUndefined> closeContext(ScriptState*, ExceptionState&);
  ScriptPromise<IDLUndefined> setSinkId(ScriptState*,
                                        const V8UnionAudioSinkOptionsOrString*,
                                        ExceptionState&);
  MediaElementAudioSourceNode* createMediaElementSource(HTMLMediaElement*,
                                                        ExceptionState&);
  MediaStreamAudioSourceNode* createMediaStreamSource(MediaStream*,
                                                      ExceptionState&);
  MediaStreamAudioDestinationNode* createMediaStreamDestination(
      ExceptionState&);

  // https://webaudio.github.io/web-audio-api/#AudioPlaybackStats
  AudioPlaybackStats* playbackStats();


  // Cannot be called from the audio thread. This method returns a
  // GarbageCollected object, which must not be accessed on the real-time audio
  // thread. For audio thread access, use the corresponding
  // AudioDestinationHandler instead.
  RealtimeAudioDestinationNode* destinationNode() const override;

  void HandleAudibility(AudioBus* destination_bus);

  // Adjusts the output volume of the rendered audio in case we are being
  // ducked.
  void HandleVolumeMultiplier(AudioBus* destination_bus);

  AudioCallbackMetric GetCallbackMetric() const;

  // Returns the audio buffer duration of the output driving playout of
  // AudioDestination.
  base::TimeDelta PlatformBufferDuration() const;

  WebAudioSinkDescriptor GetSinkDescriptor() const { return sink_descriptor_; }

  void NotifySetSinkIdBegins();
  void NotifySetSinkIdIsDone(WebAudioSinkDescriptor,
                             ScriptState*,
                             SetSinkIdResolver*);

  HeapDeque<Member<SetSinkIdResolver>>& GetSetSinkIdResolver() {
    return set_sink_id_resolvers_;
  }

  // A helper function to validate the given sink descriptor. See:
  // webaudio.github.io/web-audio-api/#validating-sink-identifier
  bool IsValidSinkDescriptor(const WebAudioSinkDescriptor&) const;

  void OnRenderError();

  // A helper function for AudioPlaybackStats. Passes `audio_frame_stats_` to be
  // absorbed by `receiver`. See:
  // https://webaudio.github.io/web-audio-api/#AudioPlaybackStats
  void TransferAudioFrameStatsTo(AudioFrameStatsAccumulator& receiver);

  // Get the number of pending device list updates, to allow waiting until the
  // device list is refrehsed before using it.  A value of 0 means no updates
  // are pending.
  int PendingDeviceListUpdates() const;

  void StartContextInterruption();
  void EndContextInterruption();

  // Methods for unit tests
  void set_was_audible_for_testing(bool value) { was_audible_ = value; }
  void invoke_onrendererror_from_platform_for_testing();
  void set_clock_for_testing(const base::TickClock* clock);

  void RejectPendingPromiseResolversWithException(
      const String& message) override;

 private:
  // Dispatches the `sinkchange` event in a separate task. This is necessary to
  // ensure that the microtasks queued by the setSinkId() promise resolution
  // execute *before* the synchronous event dispatch, as required by the spec.
  void DispatchSinkChangeEvent(ScriptState* script_state);
  void ScheduleNextSetSinkIdResolver();

  friend class AudioContextAutoplayTest;
  friend class AudioContextTest;
  friend class AudioContextStatsTest;
  FRIEND_TEST_ALL_PREFIXES(AudioContextTest, MediaDevicesService);
  FRIEND_TEST_ALL_PREFIXES(AudioContextTest,
                           OnRenderErrorFromPlatformDestination);
  FRIEND_TEST_ALL_PREFIXES(AudioContextTest, AsyncStateUseCountersLogMessage);
  FRIEND_TEST_ALL_PREFIXES(
      AudioContextTest,
      AsyncStateUseCountersCloseOrErrorDuringPendingSuspend);

  class StatsUpdateRestrictor;

  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  enum class AutoplayStatus {
    // The AudioContext failed to activate because of user gesture requirements.
    kFailed = 0,
    // Same as AutoplayStatusFailed but start() on a node was called with a user
    // gesture.
    // This value is no longer used but the enum entry should not be re-used
    // because it is used for metrics.
    // kAutoplayStatusFailedWithStart = 1,
    // The AudioContext had user gesture requirements and was able to activate
    // with a user gesture.
    kSucceeded = 2,

    kMaxValue = kSucceeded,
  };

  // Do not change the order of this enum, it is used for metrics.
  enum class AutoplayUnlockType {
    kContextConstructor = 0,
    kContextResume = 1,
    kSourceNodeStart = 2,
    kMaxValue = kSourceNodeStart,
  };

  void Uninitialize() override;
  void DetachPendingResolvers() override;

  // Uninitializes a context that Create() rejects after construction. Script
  // never observes such a context, so it must not report autoplay metrics.
  void UninitializeRejectedContext();

  // Returns the AutoplayPolicy currently applying to this instance.
  AutoplayPolicy::Type GetAutoplayPolicy() const;

  // Returns whether the normal autoplay policy is satisfied, independently of
  // the temporary autoplay restriction.
  bool AreAutoplayRequirementsFulfilled() const;

  // Re-evaluates autoplay policy and updates autoplay_status_ and
  // user_gesture_required_ accordingly.
  void UpdateAutoplayRequirement();

  // If possible, allows autoplay for the AudioContext and mark it as allowed by
  // the given type.
  void MaybeAllowAutoplayWithUnlockType(AutoplayUnlockType);

  // Returns whether the AudioContext is allowed to start rendering. It takes in
  // a boolean parameter to indicate whether it should suppress warnings or send
  // warning messages to the console about the requirement of user gesture.
  bool IsAllowedToStart(bool should_suppress_warning = false) const;

  // Record the current autoplay metrics.
  void RecordAutoplayMetrics();

  // Schedule an async task to transition the context state to "running".
  void ScheduleInitialTransitionToRunning();
  void PerformInitialTransitionToRunning();

  // Performs the async transition of the context state to "suspended".
  void PerformTransitionToSuspended(ScriptPromiseResolver<IDLUndefined>*);

  // With AudioContextAsyncStateTransitions enabled, runs the remaining steps
  // of resume() for resolvers in order. Keeps them pending if the context is
  // not allowed to start, otherwise starts rendering and queues a transition
  // to "running" for each of them.
  void ScheduleTransitionsToRunning(
      const HeapVector<Member<ScriptPromiseResolver<IDLUndefined>>>& resolvers);
  // Performs the async transition of the context state to "running".
  void PerformTransitionToRunning(ScriptPromiseResolver<IDLUndefined>*);

  // Starts rendering via AudioDestinationNode. This sets the self-referencing
  // pointer to this object.
  void StartRendering() override;

  // Called when the context is being closed to stop rendering audio and clean
  // up handlers. This clears the self-referencing pointer, making this object
  // available for the potential GC.
  void StopRendering() VALID_CONTEXT_REQUIRED(main_thread_sequence_checker_);

  // Called when suspending the context to stop rendering audio, but don't clean
  // up handlers because we expect to be resuming where we left off.
  void SuspendRendering() VALID_CONTEXT_REQUIRED(main_thread_sequence_checker_);

  void DidClose() VALID_CONTEXT_REQUIRED(main_thread_sequence_checker_);

  // Send notification to browser that an AudioContext has started or stopped
  // playing audible audio.
  void NotifyAudibleAudioStarted(unsigned sequence_id)
      VALID_CONTEXT_REQUIRED(main_thread_sequence_checker_);
  void NotifyAudibleAudioStopped(unsigned sequence_id, double silence_time)
      VALID_CONTEXT_REQUIRED(main_thread_sequence_checker_);
  void ClearAudibilityState()
      VALID_CONTEXT_REQUIRED(main_thread_sequence_checker_);

  void EnsureAudioContextManagerService();
  void OnAudioContextManagerServiceConnectionError();

  void DidInitialPermissionCheck(mojom::blink::PermissionDescriptorPtr,
                                 mojom::blink::PermissionStatusWithDetailsPtr);
  double GetOutputLatencyQuantizingFactor() const;

  void InitializeMediaDeviceService();
  void UninitializeMediaDeviceService();

  // Callback from blink::mojom::MediaDevicesDispatcherHost::EnumerateDevices().
  void DevicesEnumerated(const Vector<Vector<WebMediaDeviceInfo>>& enumeration,
                         Vector<mojom::blink::VideoInputDeviceCapabilitiesPtr>
                             video_input_capabilities,
                         Vector<mojom::blink::AudioInputDeviceCapabilitiesPtr>
                             audio_input_capabilities)
      VALID_CONTEXT_REQUIRED(main_thread_sequence_checker_);

  // Updates `output_device_ids_` for audio output devices and handles active
  // sink disconnection via render error or fallback to the default sink.
  void UpdateOutputDeviceList(mojom::blink::MediaDeviceType device_type,
                              const Vector<WebMediaDeviceInfo>& devices)
      VALID_CONTEXT_REQUIRED(main_thread_sequence_checker_);

  // A helper function used to update `v8_sink_id_` whenever `sink_id_` is
  // updated.
  void UpdateV8SinkId();

  // Called on prerendering activation time if this AudioContext is blocked by
  // prerendering.
  void ResumeOnPrerenderActivation();

  // Starts an interruption if the frame is hidden and the context has to be
  // interrupted while the frame is hidden.
  void StartContextInterruptionWhenFrameHiddenIfNeeded();
  // If an interruption started while the context was suspended, moves the
  // context to the "interrupted" state and marks it to become "running" when
  // the interruption ends.
  void TransitionToInterruptedIfTriggeredWhileSuspended();
  // Starts the rendering if the context is allowed to start, returning true
  // when it started.
  bool StartRenderingIfAllowed();

  // Processes the resume() calls that were made while the frame visibility
  // was unknown, running the remaining steps of resume() for them.
  void ProcessDeferredResume();

  void HandleRenderError()
      VALID_CONTEXT_REQUIRED(main_thread_sequence_checker_);

  // https://chromium.googlesource.com/chromium/src/+/refs/heads/main/docs/media/capture/README.md#logs
  void SendLogMessage(const char* const function_name,
                      const String& message) const;

  LocalFrame* GetLocalFrame() const;

  Page* GetPageFromFrame() const;

  // Connects to the MediaPlayerHost to register as a media player.
  void EnsureMediaPlayerConnection();

  // Handles a disconnection from the MediaPlayerHost.
  void OnMediaPlayerDisconnect();

  // Returns whether the media-playback-while-not-visible permission policy
  // allows this audio context to play while not visible.
  bool CanPlayWhileHidden() const;

  // The audio thread relies on the main thread to perform resume operations
  // over the objects that it owns and controls; this method posts the task to
  // initiate those.
  void ScheduleCleanupPendingResumePromisesOnMainThread();

  // Handles resume promise resolving, stopping and finishing up of audio
  // source nodes etc. Actions that should happen, but can happen
  // asynchronously to the audio thread making rendering progress.
  void PerformCleanupPendingResumePromises();

  void AddPendingResumeResolver(ScriptPromiseResolver<IDLUndefined>*);
  void ResolvePendingResumeResolvers();
  void RejectPendingResumeResolversWithException(const String& message);
  void RejectDeferredResumeResolversWithException(const String& message);

  // https://webaudio.github.io/web-audio-api/#dom-audiocontext-suspended-by-user-slot
  bool suspended_by_user_ = false;

  const uint32_t context_id_;
  Member<ScriptPromiseResolver<IDLUndefined>> close_resolver_;

  // Protected by the graph lock.
  AudioIOPosition output_position_{0.0, 0.0, 0.0};

  AudioCallbackMetric callback_metric_;

  // Accessed only on the thread pulling audio from the graph.
  AudioFrameStatsAccumulator pending_audio_frame_stats_;

  // Protected by the graph lock.
  AudioFrameStatsAccumulator audio_frame_stats_;

  Member<AudioPlaybackStats> audio_playback_stats_;

  // Whether a user gesture is required to start this AudioContext.
  bool user_gesture_required_ = false;

  // Whether this AudioContext is blocked to start because the page is still in
  // prerendering state.
  bool blocked_by_prerendering_ = false;

  // Autoplay status associated with this AudioContext, if any.
  // Will only be set if there is an autoplay policy in place.
  // Will never be set for OfflineAudioContext.
  std::optional<AutoplayStatus> autoplay_status_;

  // Autoplay unlock type for this AudioContext.
  // Will only be set if there is an autoplay policy in place.
  // Will never be set for OfflineAudioContext.
  std::optional<AutoplayUnlockType> autoplay_unlock_type_;

  // Records if start() was ever called for any source node in this context.
  bool source_node_started_ = false;

  // baseLatency for this context
  double base_latency_ = 0;

  // AudioContextManager for reporting audibility.
  HeapMojoRemote<mojom::blink::AudioContextManager> audio_context_manager_;

  // Keeps track if the output of this destination was audible, before the
  // current rendering quantum.  Used for recording "playback" time.
  std::atomic<bool> was_audible_{false};

  // Keeps track of the accumulated silent rendering time (in seconds) to
  // implement hysteresis for audibility notifications.
  std::atomic<double> accumulated_silence_time_{0.0};

  // Monotonically increasing ID to invalidate stale asynchronous audibility
  // tasks. When the context's audibility state is cleared synchronously on the
  // main thread (e.g. during suspend or close), this sequence ID is
  // incremented. Pending asynchronous NotifyAudibleAudioStarted/Stopped tasks
  // posted from the audio thread before the reset will carry an older sequence
  // ID and be safely ignored, avoiding out-of-sync audibility state changes.
  std::atomic<unsigned> audibility_sequence_id_{0};

  // Counts the number of render quanta where audible sound was played.  We
  // determine audibility on render quantum boundaries, so counting quanta is
  // all that's needed.
  size_t total_audible_renders_ = 0;

  SelfKeepAlive<AudioContext> keep_alive_{{}, this};

  // Initially, we assume that the microphone permission is denied. But this
  // will be corrected after the actual construction.
  mojom::blink::PermissionStatus microphone_permission_status_ =
      mojom::blink::PermissionStatus::DENIED;

  HeapMojoRemote<mojom::blink::PermissionService> permission_service_;
  HeapMojoReceiver<mojom::blink::PermissionObserver, AudioContext>
      permission_receiver_;

  // Describes the current audio output device.
  WebAudioSinkDescriptor sink_descriptor_;

  // A V8 return value from `AudioContext.sinkId` getter. It gets updated when
  // `sink_descriptor_` above is updated.
  Member<V8UnionAudioSinkInfoOrString> v8_sink_id_;

  // A queue for setSinkId() Promise resolvers. Requests are handled in the
  // order it was received and only one request is handled at a time.
  HeapDeque<Member<SetSinkIdResolver>> set_sink_id_resolvers_;

  // MediaDeviceService for querying device information, and the associated
  // receiver for getting notification.
  HeapMojoRemote<mojom::blink::MediaDevicesDispatcherHost>
      media_device_service_;
  HeapMojoReceiver<mojom::blink::MediaDevicesListener, AudioContext>
      media_device_service_receiver_;

  bool is_media_device_service_initialized_ = false;

  // Stores a list of identifiers for output device.
  HashSet<String> output_device_ids_;

  // `wasRunning` flag for `setSinkId()` state transition. See the
  // implementation of `NotifySetSinkIdBegins()` for details.
  bool sink_transition_flag_was_running_ = false;

  // True while a `DispatchSinkChangeEvent()` task is queued or running.
  bool is_sink_change_event_pending_ = false;

  // To keep the record of any render errors reported from the infra during
  // the life cycle of the context.
  bool render_error_occurred_ = false;

  // If a sink ID is given via the constructor or `setSinkId()` method,
  // this is set to `true`.
  bool is_sink_id_given_ = false;

  // The suspended->interrupted transition should not happen immediately when
  // an interruption occurs.  If an interruption happens in
  // the suspended state, we store this state in the
  // `is_interrupted_while_suspended_` flag.  Then, if resume() is called while
  // the context is suspended and the flag is set, we transition to the
  // interrupted state.  This variable should only be modified by
  // StartContextInterruption() and EndContextInterruption().
  bool is_interrupted_while_suspended_ = false;

  // True if the context should transition to running after an interruption
  // ends.
  bool should_transition_to_running_after_interruption_ = false;

  // True if the context should be interrupted when the frame is hidden.
  const bool should_interrupt_when_frame_is_hidden_;

  // Whether the host frame is hidden for media playback purposes. True if the
  // frame's 'display' is 'none', 'visibility' is 'hidden', or it has zero
  // size. Nullopt before the first visibility notification from the frame,
  // which can happen for cross-origin iframes where the IPC is asynchronous.
  std::optional<bool> is_frame_hidden_;

  // Resolvers for resume() calls made while is_frame_hidden_ was unknown
  // (nullopt) and should_interrupt_when_frame_is_hidden_ is active. The resume
  // decision is deferred until OnFrameHidden() or OnFrameShown() resolves it.
  HeapVector<Member<ScriptPromiseResolver<IDLUndefined>>>
      deferred_resume_resolvers_;

  // The number of pending device list updates, to allow waiting until the
  // device list is refrehsed before using it.  A value of 0 means no updates
  // are pending.
  int pending_device_list_updates_
      GUARDED_BY_CONTEXT(main_thread_sequence_checker_) = 0;

  // ID used for mojo communication with the MediaPlayerHost.
  const int player_id_;

  // Volume multiplier applied to audio output. Used to duck audio when the
  // MediaPlayerHost requests ducking. Only written on the main thread and only
  // read on the audio thread.
  std::atomic<double> volume_multiplier_ = 1.0;

  HeapMojoAssociatedRemote<media::mojom::blink::MediaPlayerHost>
      media_player_host_;
  HeapMojoAssociatedReceiver<media::mojom::blink::MediaPlayer, AudioContext>
      media_player_receiver_;
  HeapMojoAssociatedRemote<media::mojom::blink::MediaPlayerObserver>
      media_player_observer_;

  // The timestamp when the audio context most recently became audible.
  base::TimeTicks audible_start_timestamp_;
  // Total accumulated time this audio context has been audible.
  base::TimeDelta total_audible_duration_;

  const bool use_audibility_hysteresis_;

  // Set to true when the DidClose() method is called. Used to detect if the
  // context is destroyed without being properly closed.
  bool is_closed_ = false;

  // Whether the initial task to transition to the "running" state is pending.
  // Set at construction when the task is scheduled, cleared when it executes.
  // Also cleared by close(), which makes the already-scheduled task a no-op.
  bool pending_initial_transition_to_running_
      GUARDED_BY_CONTEXT(main_thread_sequence_checker_) = false;
  // Number of pending transitions to the "suspended" state. Increased when
  // suspend() posts the transition task and decreased when the task runs.
  // Reset to 0 by DidClose() (via close() or Uninitialize()), which makes
  // the already-scheduled tasks a no-ops.
  size_t pending_transition_to_suspend_count_
      GUARDED_BY_CONTEXT(main_thread_sequence_checker_) = 0;

  // https://webaudio.github.io/web-audio-api/#dom-audiocontext-pending-resume-promises-slot
  HeapVector<Member<ScriptPromiseResolver<IDLUndefined>>>
      pending_resume_resolvers_;

  // Set to `true` by the audio thread when it posts a main-thread task to
  // perform delayed resume state sync'ing updates that needs to be done on
  // the main thread. Cleared by the main thread task once it has run.
  bool has_posted_cleanup_pending_resume_task_ = false;

  const std::unique_ptr<StatsUpdateRestrictor> stats_update_restrictor_;

  SEQUENCE_CHECKER(main_thread_sequence_checker_);
};

}  // namespace blink

#endif  // THIRD_PARTY_BLINK_RENDERER_MODULES_WEBAUDIO_AUDIO_CONTEXT_H_
