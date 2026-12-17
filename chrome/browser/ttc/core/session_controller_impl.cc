// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/session_controller_impl.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/dcheck_is_on.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/no_destructor.h"
#include "base/numerics/safe_conversions.h"
#include "base/state_transitions.h"
#include "base/strings/to_string.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/types/pass_key.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/tools/get_pointer/pointer_snapshot.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ttc/app/public/audio_controller.h"
#include "chrome/browser/ttc/core/audio_ducking_controller.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/pointer_input_observer.h"
#include "chrome/browser/ttc/core/pointer_snapshot_cache.h"
#include "chrome/browser/ttc/core/pointer_tracker.h"
#include "chrome/browser/ttc/core/session_end_condition_detector.h"
#include "chrome/browser/ttc/core/session_inactivity_detector.h"
#include "chrome/browser/ttc/core/session_journal_impl.h"
#include "chrome/browser/ttc/core/session_view.h"
#include "chrome/browser/ttc/core/speaker_volume_warning_detector.h"
#include "chrome/browser/ttc/core/speech/deictic_word_detector.h"
#include "chrome/browser/ttc/core/speech/session_speech_monitor.h"
#include "chrome/browser/ttc/core/speech/speech_source.h"
#include "chrome/browser/ttc/core/ttc_keyed_service.h"
#include "chrome/browser/ttc/core/ttc_page_context_monitor.h"
#include "chrome/browser/ttc/core/voice_focused_contents_tracker.h"
#include "chrome/browser/ttc/core/warning_codes.h"
#include "chrome/services/speech/buildflags/buildflags.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/ttc/app/public/conversation.h"
#include "components/ttc/app/public/error_codes.h"
#include "components/ttc/app/public/page_context_types.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/point_f.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ttc/android/android_speech_source.h"
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_features.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_SPEECH_SERVICE)
#include "chrome/browser/ttc/core/speech/soda_speech_installer.h"
#include "chrome/browser/ttc/core/speech/soda_speech_source.h"
#include "components/soda/constants.h"
#include "components/soda/soda_util.h"
#endif  // BUILDFLAG(ENABLE_SPEECH_SERVICE)

#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
#include "chrome/browser/ttc/debug/ttc_debug_session.h"
#include "chrome/browser/ttc/debug/ttc_debug_tools_service.h"
#include "chrome/browser/ttc/debug/ttc_tool_call_tracer.h"
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)

namespace ttc {

namespace {

#if BUILDFLAG(ENABLE_SPEECH_SERVICE)
// Resolves the SODA recognition language for deictic speech capture. Uses the
// profile's Live Caption language when it shares the UI language's SODA
// language pack (e.g. en-GB Live Caption on en-US UI), and otherwise falls
// back to the UI language's SODA pack so a mismatched Live Caption setting
// neither disables capture for English-UI users nor runs an English recognizer
// for non-English-UI users. Returns empty if the UI language has no SODA
// language pack.
std::string ResolveSpeechCaptureLocale(Profile& profile) {
  const std::string ui_locale = g_browser_process->GetApplicationLocale();
  const std::optional<speech::SodaLanguagePackComponentConfig> ui_config =
      speech::GetLanguageComponentConfigMatchingLanguageSubtag(ui_locale);
  if (!ui_config) {
    return std::string();
  }
  const std::string recognition_locale = GetTtcRecognitionLanguage(profile);
  const std::optional<speech::SodaLanguagePackComponentConfig>
      recognition_config =
          speech::GetLanguageComponentConfigMatchingLanguageSubtag(
              recognition_locale);
  if (recognition_config &&
      recognition_config->language_code == ui_config->language_code) {
    return recognition_locale;
  }
  return std::string(ui_config->language_name);
}
#endif  // BUILDFLAG(ENABLE_SPEECH_SERVICE)

void DCheckSessionLifecycleTransition(SessionLifecycle from,
                                      SessionLifecycle to) {
#if DCHECK_IS_ON()
  static const base::NoDestructor<base::StateTransitions<SessionLifecycle>>
      kTransitions(base::StateTransitions<SessionLifecycle>({
          {SessionLifecycle::kInitializing,
           {SessionLifecycle::kLive, SessionLifecycle::kFinished}},
          {SessionLifecycle::kLive, {SessionLifecycle::kFinished}},
          {SessionLifecycle::kFinished, {}},
      }));
  DCHECK_STATE_TRANSITION(kTransitions, from, to);
#endif  // DCHECK_IS_ON()
}

PointerTracker::Config PointerTrackerConfigFromFeatureParams() {
  PointerTracker::Config config;
  config.dwell_radius_dip =
      static_cast<float>(actor::kActorGetPointerToolDwellRadiusDip.Get());
  config.min_dwell_duration = actor::kActorGetPointerToolMinDwellDuration.Get();
  config.pre_turn_lookback = actor::kActorGetPointerToolPreTurnLookback.Get();
  config.idle_limit = actor::kActorGetPointerToolIdleLimit.Get();
  // Zero or fewer results would make the tool useless, or wrap on the cast.
  config.max_results = std::max(1, actor::kActorGetPointerToolMaxResults.Get());
  return config;
}

PointerSnapshotCache::Config PointerSnapshotCacheConfigFromFeatureParams() {
  PointerSnapshotCache::Config config;
  // A get_pointer result cannot show more snapshots than the actor's limit.
  config.max_snapshots =
      std::clamp(actor::kActorGetPointerToolMaxSnapshots.Get(), 1,
                 base::checked_cast<int>(actor::kMaxPointerSnapshotsPerResult));
  config.capture_timeout = actor::kActorGetPointerToolCaptureTimeout.Get();
  const float dwell_radius =
      static_cast<float>(actor::kActorGetPointerToolDwellRadiusDip.Get());
  if (std::isfinite(dwell_radius)) {
    config.target_update_threshold_dip = std::max(1.0f, dwell_radius);
  }
  return config;
}

std::string_view SessionEndReasonToString(
    SessionEndConditionDetector::Reason reason) {
  switch (reason) {
    case SessionEndConditionDetector::Reason::kSuspend:
      return "suspend";
    case SessionEndConditionDetector::Reason::kScreenLock:
      return "screen_lock";
#if BUILDFLAG(IS_CHROMEOS)
    case SessionEndConditionDetector::Reason::kUserSwitch:
      return "user_switch";
#endif  // BUILDFLAG(IS_CHROMEOS)
  }
}

}  // namespace

SessionControllerImpl::CachedPageContext::CachedPageContext(
    base::WeakPtr<content::Page> page,
    optimization_guide::proto::AnnotatedPageContent apc)
    : page(std::move(page)), apc(std::move(apc)) {}

SessionControllerImpl::CachedPageContext::~CachedPageContext() = default;

SessionControllerImpl::CachedPageContext::CachedPageContext(
    CachedPageContext&&) noexcept = default;

SessionControllerImpl::CachedPageContext&
SessionControllerImpl::CachedPageContext::operator=(
    CachedPageContext&&) noexcept = default;

SessionControllerImpl::SessionControllerImpl(
    TtcKeyedService& service,
    std::unique_ptr<AudioController> audio_controller)
    : service_(service),
      voice_focused_contents_tracker_(
          VoiceFocusedContentsTracker::Create(CHECK_DEREF(service.profile()))),
      actor_task_holder_(*this),
      journal_(CHECK_DEREF(actor::ActorKeyedService::Get(service.profile()))
                   .GetJournal(),
               actor_task_holder_.task_id()),
      tool_controller_(*this) {
#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
  if (TtcDebugToolsService* debug_tools =
          TtcDebugToolsService::Get(service.profile())) {
    debug_session_ = debug_tools->BeginSession(&journal_);
    // Unretained is safe: `tool_call_tracer_` only asks for the task while it
    // exists.
    tool_call_tracer_ = std::make_unique<TtcToolCallTracer>(
        *debug_session_,
        CHECK_DEREF(actor::ActorKeyedService::Get(service.profile()))
            .GetJournal(),
        base::BindRepeating(&SessionControllerImpl::GetActorTaskId,
                            base::Unretained(this)));
  }
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)

  GetJournal().Log("TtcSessionStart", {});

  if (base::FeatureList::IsEnabled(actor::kActorGetPointerTool)) {
    pointer_tracker_ = std::make_unique<PointerTracker>(
        PointerTrackerConfigFromFeatureParams());
    if (actor::kActorGetPointerToolSpeechCapture.Get()) {
      pointer_snapshot_cache_ = std::make_unique<PointerSnapshotCache>(
          *pointer_tracker_, service.enterprise_policy_checker(),
          PointerSnapshotCacheConfigFromFeatureParams());
      // Unretained is safe: `this` owns the cache.
      pointer_snapshot_cache_->SetCaptureStartedCallback(base::BindRepeating(
          &SessionControllerImpl::OnPointerSnapshotCaptureStarted,
          base::Unretained(this)));
    }
  }
#if BUILDFLAG(ENABLE_SPEECH_SERVICE)
  PrecacheSodaForTtc(CHECK_DEREF(service.profile()));
#endif  // BUILDFLAG(ENABLE_SPEECH_SERVICE)
  voice_focused_contents_tracker_observation_.Observe(
      voice_focused_contents_tracker_.get());

  // Created here rather than in the initializer list because MakeConversation()
  // calls back into GetProfile() on this object.
  conversation_ =
      service.MakeConversation(base::PassKey<SessionControllerImpl>(), *this,
                               std::move(audio_controller));
  hotl_manager_ = std::make_unique<HotlManager>(*this, *conversation_);
  session_view_ =
      service.MakeSessionView(base::PassKey<SessionControllerImpl>(), *this);
  // Not using AddObserver() because its immediate callback would reach Java on
  // Android before the session is stored. The view starts initializing anyway.
  observers_.AddObserver(session_view_.get());
  session_view_->ObserveHotl(*hotl_manager_);
  conversation_->Start();

  inactivity_detector_ = std::make_unique<SessionInactivityDetector>(
      *this, base::BindRepeating(&SessionControllerImpl::OnInactivityTimeout,
                                 weak_ptr_factory_.GetWeakPtr()));
  session_end_condition_detector_ =
      std::make_unique<SessionEndConditionDetector>(base::BindRepeating(
          &SessionControllerImpl::OnSessionEndConditionDetected,
          weak_ptr_factory_.GetWeakPtr()));
}

SessionControllerImpl::~SessionControllerImpl() {
  GetJournal().Log(
      "TtcSessionEnd",
      actor::JournalDetailsBuilder().Add("state", session_lifecycle_).Build());
  if (session_lifecycle_ != SessionLifecycle::kFinished) {
    session_lifecycle_ = SessionLifecycle::kFinished;
    for (SessionController::Observer& observer : observers_) {
      observer.OnSessionLifecycleChanged(SessionLifecycle::kFinished);
    }
  }
  observers_.Clear();

  speech_monitor_.reset();
  conversation_->Stop();
  audio_ducking_controller_.reset();

#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
  // Ended while `journal_`, which the record logs its open turn to, still
  // exists. The record ignores whatever `conversation_` still reports while
  // it's destroyed.
  if (debug_session_) {
    CHECK_DEREF(TtcDebugToolsService::Get(GetProfile()))
        .EndSession(debug_session_);
  }
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
}

SessionJournalImpl& SessionControllerImpl::GetJournal() {
  return journal_;
}

DebugSink* SessionControllerImpl::GetDebugSink() {
#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
  return debug_session_;
#else
  return nullptr;
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
}

void SessionControllerImpl::AddObserver(SessionController::Observer* observer) {
  observers_.AddObserver(observer);
  observer->OnSessionLifecycleChanged(session_lifecycle_);
}

void SessionControllerImpl::RemoveObserver(
    SessionController::Observer* observer) {
  observers_.RemoveObserver(observer);
}

SessionLifecycle SessionControllerImpl::GetSessionLifecycle() const {
  return session_lifecycle_;
}

void SessionControllerImpl::SetSessionLifecycle(SessionLifecycle lifecycle) {
  if (session_lifecycle_ == lifecycle) {
    return;
  }

  DCheckSessionLifecycleTransition(session_lifecycle_, lifecycle);

  GetJournal().Log("TtcSessionLifecycle",
                   actor::JournalDetailsBuilder()
                       .Add("current_state", session_lifecycle_)
                       .Add("new_state", lifecycle)
                       .Build());
  session_lifecycle_ = lifecycle;
  // Only a live session can be muted.
  if (lifecycle != SessionLifecycle::kLive) {
    app_mic_muted_ = false;
  }
  for (SessionController::Observer& observer : observers_) {
    observer.OnSessionLifecycleChanged(lifecycle);
  }
  if (session_lifecycle_ == SessionLifecycle::kLive) {
    if (base::FeatureList::IsEnabled(kTtcSpeakerVolumeWarning)) {
      speaker_volume_warning_detector_ =
          SpeakerVolumeWarningDetector::MaybeCreate(
              journal_,
              base::BindRepeating(&SessionControllerImpl::NotifyWarning,
                                  weak_ptr_factory_.GetWeakPtr()),
              GetDebugSink());
    }
    MaybeStartSpeechMonitor();
  } else if (session_lifecycle_ == SessionLifecycle::kFinished) {
    if (speech_monitor_) {
      speech_monitor_->Stop();
    }
    if (pointer_snapshot_cache_) {
      pointer_snapshot_cache_->Clear();
    }
    page_context_monitor_.reset();
  }
  UpdateAudioDucking();
}

void SessionControllerImpl::SetSessionId(const std::string& session_id) {
  actor_task_holder_.SetSessionId(session_id);
}

Profile* SessionControllerImpl::GetProfile() {
  return service_->profile();
}

void SessionControllerImpl::ProcessToolCallBatch(
    std::vector<PendingToolCall> tool_calls) {
  for (PendingToolCall& tool_call : tool_calls) {
    // Unretained is safe: `tool_controller_` is owned by `this` and only runs
    // the callback while it's alive.
    tool_call.callback =
        base::BindOnce(&SessionControllerImpl::NotifyToolExecutionCompleted,
                       base::Unretained(this), tool_call.request.Clone())
            .Then(std::move(tool_call.callback));
  }
  tool_controller_.ProcessToolCallBatch(std::move(tool_calls));
}

std::vector<ToolDefinition> SessionControllerImpl::GetToolDefinitions() {
  return tool_controller_.GetToolDefinitions();
}

void SessionControllerImpl::UserAudioLevelUpdate(float audio_level) {
  for (SessionController::Observer& observer : observers_) {
    observer.OnUserAudioLevelUpdate(audio_level);
  }
}

void SessionControllerImpl::OnMicCaptureChanged(bool capturing) {
  if (session_lifecycle_ == SessionLifecycle::kFinished) {
    return;
  }
  for (SessionController::Observer& observer : observers_) {
    observer.OnMicCaptureChanged(capturing);
  }
}

void SessionControllerImpl::OnSystemMicMuteChanged(bool muted,
                                                   bool at_stream_start) {
  GetJournal().Log("TtcSystemMicMuted",
                   actor::JournalDetailsBuilder()
                       .Add("muted", muted)
                       .Add("at_stream_start", at_stream_start)
                       .Build());
  if (!muted) {
    return;
  }
#if BUILDFLAG(IS_CHROMEOS)
  // Without the video conference tray, ChromeOS notifies the user itself when
  // a stream opens muted. The tray's own nudge never sees TTC's stream.
  if (at_stream_start && !ash::features::IsVideoConferenceEnabled()) {
    return;
  }
#endif  // BUILDFLAG(IS_CHROMEOS)
  NotifyWarning(WarningCode::kSystemMicrophoneMuted);
}

BrowserWindowInterface* SessionControllerImpl::GetBrowserWindowInterface() {
  return voice_focused_contents_tracker_->GetActiveBrowserWindow();
}

void SessionControllerImpl::OnError(ErrorCode error) {
  GetJournal().Log("TtcError",
                   actor::JournalDetailsBuilder().AddError(error).Build());
#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
  if (debug_session_) {
    debug_session_->OnError(base::ToString(error));
  }
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)

  if (session_lifecycle_ == SessionLifecycle::kFinished) {
    return;
  }

  for (SessionController::Observer& observer : observers_) {
    observer.OnError(error);
  }

  EndSessionAsync();
}

void SessionControllerImpl::OnModelTurnStarted() {
  tool_controller_.OnModelTurnStarted();
  for (SessionController::Observer& observer : observers_) {
    observer.OnModelTurnStarted();
  }
}

void SessionControllerImpl::OnModelTurnComplete() {
  for (SessionController::Observer& observer : observers_) {
    observer.OnModelTurnComplete();
  }
  transcript_tracker_.OnModelTurnComplete();
}

void SessionControllerImpl::OnModelInterrupted() {
  for (SessionController::Observer& observer : observers_) {
    observer.OnModelInterrupted();
  }
}

void SessionControllerImpl::OnInputTranscription(const std::string& text) {
  for (SessionController::Observer& observer : observers_) {
    observer.OnInputTranscription(text);
  }
  transcript_tracker_.AddUserTranscription(text);
  NotifyTranscriptsUpdated();
}

void SessionControllerImpl::OnOutputTranscription(const std::string& text) {
  for (SessionController::Observer& observer : observers_) {
    observer.OnOutputTranscription(text);
  }
  transcript_tracker_.AddModelTranscription(text);
  NotifyTranscriptsUpdated();
}

void SessionControllerImpl::OnModelAudioEnvelopeReady(
    const AudioEnvelope& envelope) {
  for (SessionController::Observer& observer : observers_) {
    observer.OnModelAudioEnvelopeReady(envelope);
  }
}

ToolResponse SessionControllerImpl::NotifyToolExecutionCompleted(
    const ToolRequest& tool_request,
    ToolResponse response) {
  for (SessionController::Observer& observer : observers_) {
    observer.OnToolExecutionCompleted(tool_request.name, tool_request.arguments,
                                      response);
  }
  return response;
}

void SessionControllerImpl::NotifyPointerLocationsReported(
    base::span<const gfx::Point> points) {
  for (SessionController::Observer& observer : observers_) {
    observer.OnPointerLocationsReported(points);
  }
}

void SessionControllerImpl::NotifyTranscriptsUpdated() {
  // A finished session no longer reports transcripts.
  if (session_lifecycle_ == SessionLifecycle::kFinished) {
    return;
  }
  for (SessionController::Observer& observer : observers_) {
    observer.OnTranscriptionsUpdated(transcript_tracker_.user_transcript(),
                                     transcript_tracker_.model_transcript());
  }
}

void SessionControllerImpl::OnSpeakerChanged(Speaker speaker) {
  // A finished session no longer reports who's speaking.
  if (speaker_ == speaker ||
      session_lifecycle_ == SessionLifecycle::kFinished) {
    return;
  }
  const Speaker previous_speaker = speaker_;
  speaker_ = speaker;
  UpdateAudioDucking();
  if (previous_speaker == Speaker::kModel && speaker_ == Speaker::kIdle) {
    // The model finished its turn. When the user interrupts the model instead,
    // the speaker goes from the model straight to the user. If the model never
    // takes a turn, e.g. because the server took a noise for speech, the
    // request stays open and the user's next speech continues it.
    awaiting_model_turn_ = false;
    // The snapshots of the words the user spoke belong to their request, so
    // this is also where the ones that get_pointer did not take are dropped.
    // They are not dropped when the model reports that it was interrupted or
    // that its turn is complete: after an interruption those reports arrive
    // once the user is already speaking, and would drop the snapshots of the
    // words that interrupted the model.
    if (pointer_snapshot_cache_) {
      pointer_snapshot_cache_->OnTurnEnded();
    }
    // The words that the user spoke are counted for the same turn.
    if (speech_monitor_) {
      speech_monitor_->OnTurnEnded();
    }
  } else if (speaker_ == Speaker::kUser && !awaiting_model_turn_) {
    user_turn_start_ = base::TimeTicks::Now();
    awaiting_model_turn_ = true;
  }
  if (speech_monitor_) {
    speech_monitor_->OnSpeakerChanged(speaker_);
  }
  for (SessionController::Observer& observer : observers_) {
    observer.OnSpeakerChanged(speaker_);
  }
}

Speaker SessionControllerImpl::GetSpeaker() const {
  return speaker_;
}

bool SessionControllerImpl::CanSaveDebugTrace() const {
  return journal_.HasInMemorySerializer();
}

void SessionControllerImpl::SaveDebugTrace() {
  service_->SaveDebugTrace(base::PassKey<SessionControllerImpl>(),
                           GetVoiceFocusedWebContents(),
                           GetBrowserWindowInterface(), journal_);
}

bool SessionControllerImpl::SetMicMuted(bool muted) {
  // Only a live session can be muted.
  if (session_lifecycle_ != SessionLifecycle::kLive ||
      app_mic_muted_ == muted) {
    return false;
  }
  GetJournal().Log("TtcMicMuted",
                   actor::JournalDetailsBuilder().Add("muted", muted).Build());
  app_mic_muted_ = muted;
  conversation_->SetMicMuted(muted);
  for (SessionController::Observer& observer : observers_) {
    observer.OnMicMutedChanged(muted);
  }
  return true;
}

bool SessionControllerImpl::IsMicMuted() const {
  return app_mic_muted_;
}

void SessionControllerImpl::AnswerHotlConfirmationAsync(bool approved) {
  hotl_manager_->AnswerConfirmationAsync(approved);
}

void SessionControllerImpl::EndSessionAsync() {
  SetSessionLifecycle(SessionLifecycle::kFinished);

  // Ending the session destroys this object so it must be done asynchronously.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&TtcKeyedService::EndSession, service_->GetWeakPtr()));
}

void SessionControllerImpl::SendTextInput(const std::string& text) {
  user_turn_start_ = base::TimeTicks::Now();
  awaiting_model_turn_ = true;
  conversation_->SendTextInput(text);
}

void SessionControllerImpl::OnVoiceFocusedContentsChanged(
    content::WebContents* web_contents) {
  if (session_lifecycle_ == SessionLifecycle::kFinished) {
    return;
  }
  if (page_context_monitor_ || web_contents) {
    UpdateVoiceFocusedContents(web_contents);
  }
  // Even if there are no contents before and after: the first report still
  // tells observers the window.
  for (SessionController::Observer& observer : observers_) {
    observer.OnVoiceFocusChanged();
  }
}

void SessionControllerImpl::UpdateVoiceFocusedContents(
    content::WebContents* web_contents) {
  const bool had_pending_refresh =
      page_context_monitor_ && page_context_monitor_->HasPendingRefresh();
  page_context_monitor_.reset();
  if (pointer_tracker_) {
    // Positions were relative to the old contents.
    pointer_tracker_->Clear();
    pointer_input_observer_ = web_contents
                                  ? std::make_unique<PointerInputObserver>(
                                        pointer_tracker_.get(), web_contents)
                                  : nullptr;
  }
  if (pointer_snapshot_cache_) {
    pointer_snapshot_cache_->SetWebContents(web_contents);
  }
  OnPageContextInvalidated();
  if (web_contents) {
    page_context_monitor_ = std::make_unique<TtcPageContextMonitor>(
        *web_contents, *this, service_->enterprise_policy_checker(),
        base::BindRepeating(&SessionControllerImpl::OnPageContextInvalidated,
                            base::Unretained(this)),
        base::BindRepeating(&SessionControllerImpl::OnPageContextFetched,
                            base::Unretained(this)),
        /*refresh_immediately=*/had_pending_refresh);
  }
}

void SessionControllerImpl::OnPointerSnapshotCaptureStarted(
    const gfx::PointF& point) {
  // The user is shown the spot when they say the word, not when the model
  // calls get_pointer, which can be seconds later.
  const gfx::Point rounded_point = gfx::ToRoundedPoint(point);
  NotifyPointerLocationsReported(base::span_from_ref(rounded_point));
}

void SessionControllerImpl::SetSpeechSourceFactoryForTesting(
    SpeechSourceFactory factory) {
  speech_source_factory_for_testing_ = std::move(factory);
}

void SessionControllerImpl::MaybeStartSpeechMonitor() {
  // A session goes live once, so it makes one monitor.
  CHECK(!speech_monitor_);
  if (!pointer_snapshot_cache_ || !g_browser_process) {
    return;
  }
#if BUILDFLAG(ENABLE_SPEECH_SERVICE)
  const std::string locale =
      ResolveSpeechCaptureLocale(CHECK_DEREF(GetProfile()));
#else
  const std::string& locale = g_browser_process->GetApplicationLocale();
#endif
  // `SessionSpeechMonitor` requires a language that the detector supports.
  if (!DeicticWordDetector::IsLanguageSupported(locale)) {
    return;
  }
  // A test's factory replaces the platform's source, also when it returns
  // null.
  std::unique_ptr<SpeechSource> source;
  if (speech_source_factory_for_testing_) {
    source = speech_source_factory_for_testing_.Run();
  } else {
#if BUILDFLAG(IS_ANDROID)
    source = std::make_unique<AndroidSpeechSource>();
#elif BUILDFLAG(ENABLE_SPEECH_SERVICE)
    if (speech::IsOnDeviceSpeechRecognitionSupported()) {
      source = std::make_unique<SodaSpeechSource>(CHECK_DEREF(GetProfile()));
    }
#endif
  }
  if (!source) {
    return;
  }
  speech_monitor_ = std::make_unique<SessionSpeechMonitor>(
      *conversation_, std::move(source), locale,
      actor::kActorGetPointerToolSpeechLag.Get(),
      base::BindRepeating(&PointerSnapshotCache::OnWordDetected,
                          base::Unretained(pointer_snapshot_cache_.get())),
      base::BindRepeating(&PointerSnapshotCache::OnWordRetracted,
                          base::Unretained(pointer_snapshot_cache_.get())),
      base::BindRepeating(&PointerSnapshotCache::OnWordTimeUpdated,
                          base::Unretained(pointer_snapshot_cache_.get())));
}

void SessionControllerImpl::UpdateAudioDucking() {
  const bool should_duck = base::FeatureList::IsEnabled(kTtcAudioDucking) &&
                           session_lifecycle_ != SessionLifecycle::kFinished &&
                           speaker_ == Speaker::kModel;
  if (should_duck && !audio_ducking_controller_) {
    audio_ducking_controller_ = std::make_unique<AudioDuckingController>();
  } else if (!should_duck) {
    audio_ducking_controller_.reset();
  }
}

content::WebContents* SessionControllerImpl::GetVoiceFocusedWebContents() {
  return voice_focused_contents_tracker_->GetActiveWebContents();
}

void SessionControllerImpl::SetCachedPageContextForTesting(
    content::Page& page,
    optimization_guide::proto::AnnotatedPageContent apc) {
  cached_page_context_.emplace(page.GetWeakPtr(), std::move(apc));
}

actor::TaskId SessionControllerImpl::GetActorTaskId() const {
  return actor_task_holder_.task_id();
}

void SessionControllerImpl::EnsureActorTaskCreated() {
  // TODO(b/552544497): Ideally the task would stop only if the Ttc session
  // ends but there are currently a few ways for tasks to be stopped
  // externally.
  actor_task_holder_.EnsureTaskCreated();
}

void SessionControllerImpl::OnPageContextInvalidated() {
  cached_page_context_.reset();
  conversation_->OnPageContextInvalidated();
}

void SessionControllerImpl::OnPageContextFetched(content::Page& page,
                                                 PageContextResult result) {
  // `page` is guaranteed to be the primary page of
  // `GetVoiceFocusedWebContents()` because:
  //
  //  a) `page_context_monitor_` is guaranteed to be monitoring
  //     `GetVoiceFocusedWebContents()`
  //  b) `page_context_monitor_` will only run this callback with the primary
  //     page of its observed WebContents
  content::WebContents* contents = GetVoiceFocusedWebContents();
  CHECK(contents);
  CHECK_EQ(&contents->GetPrimaryPage(), &page);

  if (!result.has_value()) {
    cached_page_context_.reset();
#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
    if (debug_session_) {
      debug_session_->OnPageContextFetchFailed(
          contents->GetLastCommittedURL(),
          result.error().ToFetchPageContextError());
    }
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
    // Share nothing about a page whose context may not be shared, only that it
    // is restricted.
    if (result.error().restriction.has_value()) {
      const PageRestrictionReason reason = *result.error().restriction;
      conversation_->SendContextUpdate(RestrictedPageContext{reason});
      const GURL& url = contents->GetLastCommittedURL();
      if (reason != PageRestrictionReason::kRendererUnavailable &&
          url.is_valid() && !url.IsAboutBlank()) {
        NotifyWarning(WarningCode::kPageRestricted);
      }
    } else {
      // Replace the model's context with just the tab, so that it doesn't keep
      // using context of a page that's no longer shown, or whose content isn't
      // available (e.g. a PDF).
      content::RenderFrameHost& main_frame = page.GetMainDocument();
      conversation_->SendContextUpdate(SharedPageContext(
          TabContextInfo(main_frame.GetLastCommittedURL(),
                         base::UTF16ToUTF8(contents->GetTitle()),
                         page.GetContentsMimeType())));
    }
  } else {
    cached_page_context_.emplace(page.GetWeakPtr(), *result);
    TabContextInfo tab_info(GURL(result->main_frame_data().url()),
                            result->main_frame_data().title(),
                            page.GetContentsMimeType());
    conversation_->SendContextUpdate(
        SharedPageContext(std::move(tab_info), std::move(*result)));
  }

  for (SessionController::Observer& observer : observers_) {
    observer.OnPageContextSent();
  }
}

void SessionControllerImpl::OnInactivityTimeout() {
  if (session_lifecycle_ == SessionLifecycle::kFinished) {
    return;
  }
  GetJournal().Log(
      "TtcSessionTimeout",
      actor::JournalDetailsBuilder()
          .Add("reason", "inactivity")
          .Add("timeout_seconds", kSessionInactivityTimeout.Get().InSeconds())
          .Build());

  OnError(ErrorCode::kInactivityTimeout);
}

void SessionControllerImpl::OnSessionEndConditionDetected(
    SessionEndConditionDetector::Reason reason) {
  if (session_lifecycle_ == SessionLifecycle::kFinished) {
    return;
  }
  // The user locked the screen, suspended the device, or switched users, so
  // there is no error to report.
  GetJournal().Log("TtcSessionEndConditionDetected",
                   actor::JournalDetailsBuilder()
                       .Add("reason", SessionEndReasonToString(reason))
                       .Build());
  EndSessionAsync();
}

void SessionControllerImpl::NotifyWarning(WarningCode warning) {
  if (session_lifecycle_ == SessionLifecycle::kFinished) {
    return;
  }
  GetJournal().Log(
      "TtcWarning",
      actor::JournalDetailsBuilder().Add("warning", warning).Build());
#if BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
  if (debug_session_) {
    debug_session_->OnWarning(base::ToString(warning));
  }
#endif  // BUILDFLAG(ENABLE_TTC_DEBUG_TOOLS)
  for (SessionController::Observer& observer : observers_) {
    observer.OnWarning(warning);
  }
}

}  // namespace ttc
