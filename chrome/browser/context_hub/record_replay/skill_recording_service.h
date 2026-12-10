// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_SKILL_RECORDING_SERVICE_H_
#define CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_SKILL_RECORDING_SERVICE_H_

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "chrome/browser/context_hub/record_replay/recording_artifacts.h"
#include "chrome/browser/ui/browser_tab_strip_tracker_delegate.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-shared.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/page_content_annotations/content/page_context_fetcher.h"

class BrowserTabStripTracker;
class BrowserWindowInterface;
class Profile;
class ProfileBrowserCollection;

namespace content {
class ScopedAccessibilityMode;
class WebContents;
}  // namespace content

namespace optimization_guide {
class RemoteModelExecutor;
}  // namespace optimization_guide

namespace context_hub {

class RecordReplayMesClient;
class SkillAudioCapturer;
class SkillRecordingHud;
class TabActiveObserver;

// Per-profile service that manages in-memory recording sessions for capturing
// user actions to generate skills.
class SkillRecordingService final : public KeyedService,
                                    public TabStripModelObserver,
                                    public BrowserTabStripTrackerDelegate,
                                    public BrowserCollectionObserver {
 public:
  // Observer for recording session lifecycle, action, and transcript updates.
  // Observers must not re-entrantly call mutating `SkillRecordingService`
  // methods that notify observers (such as `StartRecording()`,
  // `StopRecording()`, or `CaptureAction()`) from any `Observer` callback;
  // detaching via `RemoveObserver()` is permitted.
  class Observer : public base::CheckedObserver {
   public:
    // Called when a voice transcript segment is received during an active
    // recording session. `timestamp` is relative to the start of the recording
    // session, and `is_final` indicates whether the segment is finalized or an
    // interim hypothesis.
    virtual void OnTranscriptUpdate(const std::string& text,
                                    base::TimeDelta timestamp,
                                    bool is_final);

    // Called when the normalized microphone audio RMS level changes during an
    // active recording session.
    virtual void OnAudioLevelChanged(float level);

    // Called when the microphone mute state changes.
    virtual void OnMuteChanged(bool is_muted);

    // Called when microphone audio capture availability changes.
    virtual void OnAudioAvailabilityChanged(bool is_available);

    // Called when a new recording session starts.
    virtual void OnRecordingStarted();

    // Called when the recorded action at `action_index` in
    // `artifacts().actions` is captured or updated (for example, when
    // screenshot capture finishes or fails).
    virtual void OnActionUpdated(size_t action_index,
                                 const RecordedAction& action);

    // Called when the active recording session stops with the completed session
    // `artifacts`.
    virtual void OnRecordingStopped(const RecordingArtifacts& artifacts);

    // Called during `Shutdown()` before the service is destroyed. Observers
    // must unregister themselves via `RemoveObserver()` before destruction.
    virtual void OnSkillRecordingServiceShuttingDown();
  };

  // `profile` must be non-null and must outlive this `SkillRecordingService`.
  // `model_executor` may be null; if non-null, it must outlive `this`.
  SkillRecordingService(
      Profile* profile,
      optimization_guide::RemoteModelExecutor* model_executor);
  SkillRecordingService(const SkillRecordingService&) = delete;
  SkillRecordingService& operator=(const SkillRecordingService&) = delete;
  ~SkillRecordingService() override;

  // `obs` must be non-null and must unregister itself via `RemoveObserver()`
  // before this `SkillRecordingService` is destroyed (for example, in
  // `OnSkillRecordingServiceShuttingDown()`).
  void AddObserver(Observer* obs);
  void RemoveObserver(Observer* obs);

  // Starts a new recording session if one is not already active, clearing any
  // artifacts and cancelling any in-flight skill generation from a previous
  // session.
  void StartRecording();

  // Stops the current recording session if one is active. Captured artifacts
  // remain accessible via `artifacts()` until the next recording session
  // starts or the service shuts down.
  void StopRecording();

  const RecordingArtifacts& artifacts() const { return artifacts_; }

  bool is_recording() const { return start_time_.has_value(); }

  void SetMuted(bool muted);
  void ToggleMute();
  bool is_muted() const { return is_muted_; }
  bool is_audio_available() const { return is_audio_available_; }

  std::optional<base::TimeTicks> start_time() const { return start_time_; }

  // Captures a user action of the given `type` and, for action types that
  // include visual context, requests a viewport screenshot of the active
  // HTTP/HTTPS page.
  void CaptureAction(browser::context_hub::mojom::SkillRecordingActionType type,
                     std::string description);

  using GenerateSkillCallback =
      base::OnceCallback<void(std::optional<GeneratedSkill> generated_skill)>;

  // Generates skill instructions from the most recently recorded session's
  // actions, transcripts, and screenshots via MES. Asynchronously resolves
  // `callback` with `std::nullopt` if called while a recording session is
  // active, after `Shutdown()`, when the recorded session is empty, when
  // `model_executor` is null, when another skill generation request is
  // already in flight, or when model execution fails. Note that `callback`
  // may be invoked synchronously (including re-entrantly during
  // `StartRecording()` or `Shutdown()`) with `std::nullopt` if an in-flight
  // request is cancelled.
  void GenerateSkillFromRecording(GenerateSkillCallback callback);

  // KeyedService:
  void Shutdown() override;

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;

  // BrowserTabStripTrackerDelegate:
  bool ShouldTrackBrowser(BrowserWindowInterface* browser) override;

  // BrowserCollectionObserver:
  void OnBrowserCreated(BrowserWindowInterface* browser) override;
  void OnBrowserActivated(BrowserWindowInterface* browser) override;
  void OnBrowserClosed(BrowserWindowInterface* browser) override;

  // Forwards a transcript update to `OnTranscriptUpdate()` for testing
  // observer notifications and transcript handling.
  void OnTranscriptUpdateForTesting(const std::string& text,
                                    base::TimeDelta timestamp,
                                    bool is_final);

  void OnAudioLevelChangedForTesting(float level);
  void OnAudioCaptureStoppedForTesting();

  SkillRecordingHud* hud_for_testing() { return hud_.get(); }

  // Populates `options` with the `FetchPageContextOptions` used when capturing
  // viewport screenshots for recorded actions.
  static void PopulateScreenshotFetchOptionsForTesting(
      page_content_annotations::FetchPageContextOptions& options);

  // Returns a screenshot completion callback bound to `weak_ptr_factory_` for
  // testing screenshot handling and callback invalidation across sessions.
  page_content_annotations::FetchPageContextResultCallback
  BindScreenshotCapturedCallbackForTesting(size_t action_index);

 private:
  void ShowHudForBrowser(BrowserWindowInterface* browser);
  void OnHudWidgetClosed(SkillRecordingHud* closed_hud);
  void CloseHudWidget();
  void DestroyClosingHudWidgets();
  void SetAudioAvailable(bool is_available);
  void OnAudioCaptureStopped();

  void OnTranscriptUpdate(const std::string& text,
                          base::TimeDelta timestamp,
                          bool is_final);
  void OnAudioLevelChanged(float level);

  page_content_annotations::FetchPageContextResultCallback
  BindScreenshotCapturedCallback(size_t action_index);

  // Handles the screenshot capture result for the action at `action_index`.
  void OnScreenshotCaptured(
      size_t action_index,
      page_content_annotations::FetchPageContextResultCallbackArg result);
  void MaybeCaptureTabSwitch();
  void SwitchActiveBrowser(BrowserWindowInterface* browser);
  void ObserveActiveTabInBrowser(BrowserWindowInterface* browser);
  void ObserveWebContents(content::WebContents* web_contents);

  const raw_ref<Profile> profile_;
  bool is_shut_down_ = false;
  std::optional<base::TimeTicks> start_time_;
  bool is_muted_ = false;
  bool is_audio_available_ = true;
  RecordingArtifacts artifacts_;
  base::ObserverList<Observer, /*check_empty=*/true> observers_;

  std::unique_ptr<RecordReplayMesClient> mes_client_;
  std::unique_ptr<SkillAudioCapturer> audio_capturer_;
  std::unique_ptr<content::ScopedAccessibilityMode> scoped_accessibility_mode_;
  std::unique_ptr<TabActiveObserver> tab_observer_;
  std::unique_ptr<BrowserTabStripTracker> browser_tab_strip_tracker_;
  base::ScopedObservation<ProfileBrowserCollection, BrowserCollectionObserver>
      browser_collection_observation_{this};
  std::unique_ptr<SkillRecordingHud> hud_;
  std::vector<std::unique_ptr<SkillRecordingHud>> closing_huds_;

  base::WeakPtrFactory<SkillRecordingService> weak_ptr_factory_{this};
  base::WeakPtrFactory<SkillRecordingService> hud_weak_ptr_factory_{this};
};

}  // namespace context_hub

#endif  // CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_SKILL_RECORDING_SERVICE_H_
