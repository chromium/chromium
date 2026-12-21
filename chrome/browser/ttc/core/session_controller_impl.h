// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_SESSION_CONTROLLER_IMPL_H_
#define CHROME_BROWSER_TTC_CORE_SESSION_CONTROLLER_IMPL_H_

#include <memory>
#include <optional>
#include <string>

#include "base/check_deref.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/ttc/app/public/audio_controller.h"
#include "chrome/browser/ttc/app/public/audio_envelope.h"
#include "chrome/browser/ttc/core/actor_task_holder.h"
#include "chrome/browser/ttc/core/buildflags.h"
#include "chrome/browser/ttc/core/hotl/hotl_manager.h"
#include "chrome/browser/ttc/core/session_controller.h"
#include "chrome/browser/ttc/core/session_end_condition_detector.h"
#include "chrome/browser/ttc/core/session_journal_impl.h"
#include "chrome/browser/ttc/core/session_view_delegate.h"
#include "chrome/browser/ttc/core/states.h"
#include "chrome/browser/ttc/core/tool_controller.h"
#include "chrome/browser/ttc/core/transcript_tracker.h"
#include "chrome/browser/ttc/core/ttc_page_context_monitor.h"
#include "chrome/browser/ttc/core/voice_focused_contents_tracker.h"
#include "chrome/browser/ttc/core/warning_codes.h"
#include "components/actor/core/task_id.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/ttc/app/public/conversation.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ttc/core/audio_ducking_controller.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace content {
class Page;
class WebContents;
}  // namespace content

namespace gfx {
class Point;
class PointF;
}  // namespace gfx

namespace ttc {

class PointerInputObserver;
class PointerSnapshotCache;
class PointerTracker;
class SessionInactivityDetector;
class SessionSpeechMonitor;
class SessionView;
class SpeakerVolumeWarningDetector;
class SpeechSource;
class TtcDebugSession;
class TtcKeyedService;
class TtcToolCallTracer;

class SessionControllerImpl : public SessionController,
                              public SessionViewDelegate,
                              public VoiceFocusedContentsTracker::Observer {
 public:
  struct CachedPageContext {
    CachedPageContext(base::WeakPtr<content::Page> page,
                      optimization_guide::proto::AnnotatedPageContent apc);
    ~CachedPageContext();
    CachedPageContext(CachedPageContext&&) noexcept;
    CachedPageContext& operator=(CachedPageContext&&) noexcept;

    base::WeakPtr<content::Page> page;
    optimization_guide::proto::AnnotatedPageContent apc;
  };

  explicit SessionControllerImpl(
      TtcKeyedService& service,
      std::unique_ptr<AudioController> audio_controller = nullptr);
  ~SessionControllerImpl() override;
  SessionControllerImpl(const SessionControllerImpl&) = delete;
  SessionControllerImpl& operator=(const SessionControllerImpl&) = delete;

  // SessionController and SessionViewDelegate implementation:
  Profile* GetProfile() override;
  void EndSessionAsync() override;
  SessionLifecycle GetSessionLifecycle() const override;
  SessionJournalImpl& GetJournal() override;

  // SessionController implementation:
  void AddObserver(SessionController::Observer* observer) override;
  void RemoveObserver(SessionController::Observer* observer) override;
  void SendTextInput(const std::string& text) override;
  void OnError(ErrorCode error) override;
  DebugSink* GetDebugSink() override;
  void SetSessionLifecycle(SessionLifecycle lifecycle) override;
  void SetSessionId(const std::string& session_id) override;
  void ProcessToolCallBatch(std::vector<PendingToolCall> tool_calls) override;
  std::vector<ToolDefinition> GetToolDefinitions() override;
  void UserAudioLevelUpdate(float audio_level) override;
  void OnMicCaptureChanged(bool capturing) override;
  void OnSystemMicMuteChanged(bool muted, bool at_stream_start) override;
  void OnModelTurnStarted() override;
  void OnModelTurnComplete() override;
  void OnModelInterrupted() override;
  void OnInputTranscription(const std::string& text) override;
  void OnOutputTranscription(const std::string& text) override;
  void OnModelAudioEnvelopeReady(const AudioEnvelope& envelope) override;
  void OnSpeakerChanged(Speaker speaker) override;

  // SessionViewDelegate implementation:
  BrowserWindowInterface* GetBrowserWindowInterface() override;
  content::WebContents* GetVoiceFocusedWebContents() override;
  bool SetMicMuted(bool muted) override;
  bool IsMicMuted() const override;
  Speaker GetSpeaker() const override;
  bool CanSaveDebugTrace() const override;
  void SaveDebugTrace() override;
  void AnswerHotlConfirmationAsync(bool approved) override;

  // VoiceFocusedContentsTracker::Observer implementation:
  void OnVoiceFocusedContentsChanged(
      content::WebContents* web_contents) override;

  // Returns the last AnnotatedPageContent sent to the model along with the
  // primary page it came from, or null if none is cached.
  const CachedPageContext* cached_page_context() const {
    return cached_page_context_ && cached_page_context_->page
               ? &*cached_page_context_
               : nullptr;
  }
  void SetCachedPageContextForTesting(
      content::Page& page,
      optimization_guide::proto::AnnotatedPageContent apc);

  actor::TaskId GetActorTaskId() const;

  // Replaces the session's actor task if it was stopped outside of the
  // session. Must be called before acting.
  void EnsureActorTaskCreated();

  // Tells observers where the user is taken to be pointing. See
  // Observer::OnPointerLocationsReported().
  void NotifyPointerLocationsReported(base::span<const gfx::Point> points);

#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
  // Traces tool calls for the TTC debug tools. Null unless they're enabled.
  TtcToolCallTracer* tool_call_tracer() { return tool_call_tracer_.get(); }
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)

  SessionView& session_view() { return CHECK_DEREF(session_view_.get()); }
  Conversation& conversation() { return CHECK_DEREF(conversation_.get()); }
  HotlManager& hotl_manager() { return CHECK_DEREF(hotl_manager_.get()); }
  TtcPageContextMonitor* page_context_monitor_for_testing() {
    return page_context_monitor_.get();
  }

  // Where the pointer has been over the voice-focused contents, for the
  // get_pointer tool. Null unless actor::kActorGetPointerTool is enabled.
  PointerTracker* pointer_tracker() { return pointer_tracker_.get(); }

  // Snapshots of where the user pointed as they spoke, for their current
  // request: like `user_turn_start()`, they carry over when the user interrupts
  // the model, and are dropped once the model has finished a turn. Null unless
  // actor::kActorGetPointerTool is enabled.
  PointerSnapshotCache* pointer_snapshot_cache() {
    return pointer_snapshot_cache_.get();
  }
  using SpeechSourceFactory =
      base::RepeatingCallback<std::unique_ptr<SpeechSource>()>;
  void SetSpeechSourceFactoryForTesting(SpeechSourceFactory factory);

  // When the user's current request began: when they started speaking or sent
  // text, or when the session started if they have not yet. The server ends
  // the user's turn at each pause in their speech, so a request can span
  // several of the user's turns: speech that resumes after a pause, or that
  // interrupts the model, continues the request. The next request begins once
  // the model has finished a turn.
  base::TimeTicks user_turn_start() const { return user_turn_start_; }

 private:
  // Clears the cached page context and notifies the conversation.
  void OnPageContextInvalidated();

  // Sends the context `result` fetched for `page`, the primary page of the
  // voice-focused contents, to the conversation.
  void OnPageContextFetched(content::Page& page, PageContextResult result);
  // Moves page context and pointer tracking to `web_contents`, which may be
  // null.
  void UpdateVoiceFocusedContents(content::WebContents* web_contents);
  void OnInactivityTimeout();
  void OnSessionEndConditionDetected(
      SessionEndConditionDetector::Reason reason);
  void NotifyWarning(WarningCode warning);

  // Notifies observers of the tool call completion and returns the response to
  // forward it to the chained callback.
  ToolResponse NotifyToolExecutionCompleted(const ToolRequest& tool_request,
                                            ToolResponse response);

  // Passes the transcripts of the current exchange on to observers.
  void NotifyTranscriptsUpdated();
  void MaybeStartSpeechMonitor();

  // Called when `pointer_snapshot_cache_` starts the capture for a word that
  // was spoken with the pointer at `point`.
  void OnPointerSnapshotCaptureStarted(const gfx::PointF& point);

  // Safe because TtcKeyedService owns this object and outlives it. Gets
  // assigned on construction.
  const raw_ref<TtcKeyedService> service_;

  // Never null.
  std::unique_ptr<Conversation> conversation_;

  // Never null.
  std::unique_ptr<VoiceFocusedContentsTracker> voice_focused_contents_tracker_;
  base::ScopedObservation<VoiceFocusedContentsTracker,
                          VoiceFocusedContentsTracker::Observer>
      voice_focused_contents_tracker_observation_{this};

  ActorTaskHolder actor_task_holder_;
  SessionJournalImpl journal_;
#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
  // The TTC debug tools' record of this session, which TtcDebugToolsService
  // owns and keeps for review after the session ends. Null unless the tools
  // are enabled. The service outlives this object (TtcKeyedServiceFactory
  // depends on its factory) and keeps the record at least until it's ended
  // here.
  raw_ptr<TtcDebugSession> debug_session_;
  // Traces tool calls into `debug_session_`; null when it is. Declared after
  // `actor_task_holder_`, which it asks for the session's actor task.
  std::unique_ptr<TtcToolCallTracer> tool_call_tracer_;
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
  // Last APC sent to the model and the primary page it came from. Cleared
  // whenever page context is invalidated, restricted, or fails to fetch.
  std::optional<CachedPageContext> cached_page_context_;

  ToolController tool_controller_;

  // Both null unless actor::kActorGetPointerTool is enabled; the observer also
  // while there are no voice-focused contents. The observer and cache refer to
  // the tracker, so they are declared after it.
  std::unique_ptr<PointerTracker> pointer_tracker_;
  std::unique_ptr<PointerInputObserver> pointer_input_observer_;
  std::unique_ptr<PointerSnapshotCache> pointer_snapshot_cache_;
  SpeechSourceFactory speech_source_factory_for_testing_;
  base::TimeTicks user_turn_start_ = base::TimeTicks::Now();
  // Whether the model has yet to finish a turn since `user_turn_start_`. Until
  // it has, the user starting to speak does not move `user_turn_start_`.
  bool awaiting_model_turn_ = false;

  SessionLifecycle session_lifecycle_ = SessionLifecycle::kInitializing;
  Speaker speaker_ = Speaker::kIdle;

  // Whether the user muted the microphone in TTC, as opposed to the OS or
  // hardware muting it (see `OnSystemMicMuteChanged()`). Sessions go live
  // unmuted.
  bool app_mic_muted_ = false;

  base::ObserverList<SessionController::Observer> observers_;

  // The transcripts of the current exchange.
  TranscriptTracker transcript_tracker_;

  // Declared after `conversation_`, `journal_`, and `observers_` so any active
  // `HotlValidator` clears its audio sink and ends its journal entry before
  // they are destroyed, and its `ScopedObservation` removes itself before
  // `observers_` is destroyed.
  std::unique_ptr<HotlManager> hotl_manager_;

  // Declared after `observers_` because they hold `ScopedObservation`s on
  // `this` whose destructors call `RemoveObserver()`, accessing `observers_`.
  std::unique_ptr<TtcPageContextMonitor> page_context_monitor_;
  std::unique_ptr<SessionInactivityDetector> inactivity_detector_;
  std::unique_ptr<SessionEndConditionDetector> session_end_condition_detector_;
  // Created when the session goes live if kTtcSpeakerVolumeWarning is enabled
  // on a platform that can read the output volume.
  std::unique_ptr<SpeakerVolumeWarningDetector>
      speaker_volume_warning_detector_;
  // Created when the session goes live if speech-triggered capture is enabled
  // on a platform with a SpeechSource. Declared after `pointer_snapshot_cache_`
  // because its callbacks bind `Unretained(pointer_snapshot_cache_.get())`.
  std::unique_ptr<SessionSpeechMonitor> speech_monitor_;

  // Never null. Declared after `hotl_manager_` and `observers_` so it
  // destructs first and detaches its `HotlObserver` observation automatically.
  std::unique_ptr<SessionView> session_view_;

#if !BUILDFLAG(IS_ANDROID)
  // Not used on Android, where platform audio focus handles ducking.
  AudioDuckingController audio_ducking_controller_;
#endif  // !BUILDFLAG(IS_ANDROID)

  base::WeakPtrFactory<SessionControllerImpl> weak_ptr_factory_{this};
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_SESSION_CONTROLLER_IMPL_H_
