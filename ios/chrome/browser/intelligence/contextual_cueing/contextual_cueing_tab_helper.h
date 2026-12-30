// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_CONTEXTUAL_CUEING_CONTEXTUAL_CUEING_TAB_HELPER_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_CONTEXTUAL_CUEING_CONTEXTUAL_CUEING_TAB_HELPER_H_

#import <Foundation/Foundation.h>

#import <memory>
#import <optional>
#import <string>
#import <vector>

#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/observer_list.h"
#import "base/observer_list_types.h"
#import "base/scoped_observation.h"
#import "base/task/cancelable_task_tracker.h"
#import "base/time/time.h"
#import "components/contextual_cueing/contextual_cueing_enums.h"
#import "components/optimization_guide/proto/features/contextual_cueing.pb.h"
#import "components/page_content_annotations/core/page_content_annotation_type.h"
#import "components/prefs/pref_change_registrar.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/sync/service/sync_service.h"
#import "components/sync/service/sync_service_observer.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_evaluator.h"
#import "ios/chrome/browser/intelligence/page_classification/page_classification_service.h"
#import "ios/web/public/web_state_observer.h"
#import "ios/web/public/web_state_user_data.h"
#import "services/metrics/public/cpp/ukm_source_id.h"
#import "url/gurl.h"

class ProfileIOS;
@protocol GeminiCommands;
@protocol LocationBarBadgeCommands;

namespace feature_engagement {
class Tracker;
}  // namespace feature_engagement

namespace history {
class QueryResults;
}  // namespace history

namespace optimization_guide {
class ModelQualityLogEntry;
struct OptimizationGuideModelExecutionResult;
}  // namespace optimization_guide

namespace contextual_cueing {

class ContextualCueingCapTrackerService;
struct ContextualCueSnapshot;

// Tab helper that orchestrates contextual cueing classification for a WebState.
// It requests page classification from OnDevicePageClassificationService and
// evaluates page eligibility and category confidence against frequency limits
// to request and present contextual cues via Model Execution Service.
class ContextualCueingTabHelper
    : public web::WebStateObserver,
      public web::WebStateUserData<ContextualCueingTabHelper>,
      public GeminiService::Observer,
      public signin::IdentityManager::Observer,
      public syncer::SyncServiceObserver {
 public:
  struct BackgroundTabContext {
    GURL url;
    std::string title;
  };

  // Delegate interface to provide surrounding context (such as background tabs)
  // without coupling ContextualCueingTabHelper directly to Browser or
  // WebStateList UI container objects.
  class Delegate {
   public:
    virtual ~Delegate() = default;

    // Returns a list of background tab contexts eligible to be included in
    // contextual cue requests.
    virtual std::vector<BackgroundTabContext> GetEligibleBackgroundTabs(
        web::WebState* active_web_state,
        size_t max_tabs) = 0;
  };

  class Observer : public base::CheckedObserver {
   public:
    virtual void OnPageClassificationCompleted(
        ContextualCueingTabHelper* tab_helper,
        const std::optional<std::vector<page_content_annotations::Category>>&
            categories) {}
    virtual void OnContextualCueReceived(
        ContextualCueingTabHelper* tab_helper,
        const std::optional<optimization_guide::proto::ContextualCue>& cue) {}
    virtual void OnContextualCueInvalidated(
        ContextualCueingTabHelper* tab_helper) {}
  };

  ~ContextualCueingTabHelper() override;

  ContextualCueingTabHelper(const ContextualCueingTabHelper&) = delete;
  ContextualCueingTabHelper& operator=(const ContextualCueingTabHelper&) =
      delete;

  // Sets the delegate for providing surrounding context.
  void SetDelegate(Delegate* delegate) { delegate_ = delegate; }

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // Returns the latest categories for the current committed page, or
  // std::nullopt if classification has not completed.
  const std::optional<std::vector<page_content_annotations::Category>>&
  GetCategories() const;

  // Returns the latest result from PageClassificationService for the current
  // committed page, or std::nullopt if classification has not completed.
  const std::optional<PageClassificationResult>& GetPageClassificationResult()
      const;

  // Returns the contextual cue for the current committed page, or std::nullopt
  // if no cue is available.
  const std::optional<optimization_guide::proto::ContextualCue>&
  GetContextualCue() const;

  // Returns the UI surface type (`kMessage` or `kOmniboxChip`) for the current
  // contextual cue, or std::nullopt if no cue is available.
  std::optional<ContextualCueUiType> GetContextualCueUiType() const;

  // Returns the top eligible category type for the current committed page, or
  // std::nullopt if classification has not identified an eligible category.
  std::optional<page_content_annotations::CategoryType> GetActiveCategoryType()
      const;

  // Sets the location bar badge commands handler.
  void SetLocationBarBadgeCommandsHandler(id<LocationBarBadgeCommands> handler);

  // Sets the Gemini commands handler.
  void SetGeminiHandler(id<GeminiCommands> handler);

  // Returns the prepopulated prompt for the active contextual cue, or nil if
  // no cue or prompt is available.
  NSString* GetContextualCuePrompt() const;

  // Shows the contextual cue infobar banner for the current cue. Returns true
  // if presentation succeeded or was queued.
  bool ShowContextualCueInfobar(id<GeminiCommands> gemini_handler = nil);

  // Shows the contextual cue omnibox chip for the current cue. Returns true
  // if presentation succeeded or was queued.
  bool ShowContextualCueChip(id<LocationBarBadgeCommands> badge_handler = nil);

  // Begins the presentation of the contextual cue. Must only be called once
  // per cue presentation, before showing its UI. Returns true if the cue is
  // allowed to be shown, in which case the presentation is recorded (metrics,
  // frequency capping, and Private Insights). Returns false if the Feature
  // Engagement Tracker rejected the promo, in which case the cue is invalidated
  // and callers MUST NOT show it.
  bool BeginCuePresentation();

  // Records that a contextual cue was explicitly dismissed by the user.
  void RecordCueDismissed();

  // Records that a contextual cue went away without the user interacting with
  // it (e.g. its infobar banner timed out, or its omnibox chip collapsed or
  // was hidden). Ends the presentation without notifying the cap tracker of an
  // explicit dismissal or recording a dismissal interaction.
  void RecordCueTimedOut();

  // Called when the omnibox chip of the contextual cue collapses into its
  // badge. The badge stays in the location bar and can still be tapped, so the
  // presentation continues; only the Feature Engagement Tracker promo ends.
  void OnCueChipCollapsed();

  // Records that a contextual cue was clicked by the user.
  void RecordCueClicked();

  // Records that the user opened the contextual cue settings sheet from the
  // cue. The cue goes away before the sheet opens, so this ends the cue
  // presentation the same way as `RecordCueTimedOut()`. Presentation metadata
  // is kept so that what the user does in the sheet can be attributed to that
  // presentation (metrics, and cap-tracker dismissal if the sheet is
  // dismissed).
  void RecordCueSettingsSheetOpened();

  // Records how the user left the contextual cue settings sheet ("Edit prompt",
  // "Manage suggestions", or dismissing the sheet) as the interaction of the
  // cue presentation the sheet was opened from, at most once per sheet. No-op
  // if `RecordCueSettingsSheetOpened()` did not end a cue presentation.
  // `RecordCueEditPrompt()` and `RecordCueSuggestionsSettings()` only record
  // metrics; `RecordCueSettingsSheetDismissed()` also notifies the cap tracker
  // of a dismissal for anchored messages.
  void RecordCueEditPrompt();
  void RecordCueSuggestionsSettings();
  void RecordCueSettingsSheetDismissed();

  // Drops the metrics state kept by `RecordCueSettingsSheetOpened()`. Called
  // when the settings sheet goes away without the user acting on it, so that
  // nothing is recorded later for that cue presentation.
  void ResetCueSettingsSheetState();

  // Returns true if a contextual cue presentation recorded by
  // `BeginCuePresentation()` is still active and has not yet ended.
  bool HasActiveCuePresentationForTesting() const;

  // Sets the contextual cue directly for testing purposes.
  void SetContextualCueForTesting(optimization_guide::proto::ContextualCue cue);

  // Sets whether Gemini (Helios) is currently invoked in the window hosting
  // this tab. Driven by `ContextualCueingBrowserAgent`. While invoked, no new
  // cues are requested or presented, and a cue already on screen is dismissed.
  void SetGeminiInvoked(bool is_invoked);

  // Returns whether Gemini (Helios) is currently invoked in the window hosting
  // this tab, as last set by `SetGeminiInvoked()`.
  bool is_gemini_invoked() const { return is_gemini_invoked_; }

  // web::WebStateObserver:
  void DidFinishNavigation(web::WebState* web_state,
                           web::NavigationContext* navigation_context) override;
  void PageLoaded(
      web::WebState* web_state,
      web::PageLoadCompletionStatus load_completion_status) override;
  void WasShown(web::WebState* web_state) override;
  void WasHidden(web::WebState* web_state) override;
  void WebStateDestroyed(web::WebState* web_state) override;

  // GeminiService::Observer:
  void OnGeminiEligibilityChanged() override;

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;

  // syncer::SyncServiceObserver:
  void OnStateChanged(syncer::SyncService* sync) override;
  void OnSyncShutdown(syncer::SyncService* sync) override;

 private:
  friend class web::WebStateUserData<ContextualCueingTabHelper>;
  friend class ContextualCueingTabHelperTest;
  friend class ContextualCueInfobarDelegateTest;

  explicit ContextualCueingTabHelper(web::WebState* web_state);

  // Initiates classification for the current page.
  void StartClassification();

  // Cancels any in-flight classification request.
  void CancelClassification();

  // Callback invoked when OnDevicePageClassificationService finishes.
  void OnPageClassified(
      const GURL& expected_url,
      const std::optional<std::vector<page_content_annotations::Category>>&
          categories);

  // Callback invoked when PageClassificationService finishes.
  void OnPageClassificationServiceResultReceived(
      const GURL& expected_url,
      const PageClassificationResult& result);

  // Asynchronously requests classification from PageClassificationService.
  void RequestPageClassificationService(const GURL& url);

  // Common evaluation and cue request handler once categories are determined.
  void ProcessClassificationResult(
      const GURL& expected_url,
      const std::optional<std::vector<page_content_annotations::Category>>&
          categories);

  // Initiates a request to the Model Execution Service for contextual cues.
  void InitiateModelExecutionRequest(const GURL& expected_url);

  // Callback invoked when the `HistoryService` query completes. Populates
  // `background_tabs` and `historical_tabs` on `request` and initiates model
  // execution.
  void OnHistoryQueryComplete(
      const GURL& expected_url,
      ukm::SourceId request_source_id,
      optimization_guide::proto::ContextualCueingRequest request,
      history::QueryResults results);

  // Callback invoked when the Model Execution Service returns a response.
  void OnModelExecutionResponseReceived(
      const GURL& expected_url,
      ukm::SourceId request_source_id,
      optimization_guide::OptimizationGuideModelExecutionResult result,
      std::unique_ptr<optimization_guide::ModelQualityLogEntry> log_entry);

  // Updates `cue_` and notifies observers.
  void NotifyContextualCueReceived(
      std::optional<optimization_guide::proto::ContextualCue> cue);

  // Automatically presents the current contextual cue on the appropriate UI
  // surface (infobar or omnibox chip). Returns true if presentation succeeded.
  bool PresentContextualCue();

  // Clears `cue_` and notifies observers that the cue is no longer valid. No-op
  // if there is no cue.
  void InvalidateCue();

  // Checks if history sync is enabled.
  bool IsHistorySyncEnabled(ProfileIOS* profile) const;

  // Checks if `profile` has a signed-in primary account.
  bool IsUserSignedIn(ProfileIOS* profile) const;

  // Checks if the user is eligible for Gemini.
  bool IsUserEligibleForGemini(ProfileIOS* profile);

  // Checks if the user belongs to an enabled audience tier for contextual cues
  // (`kShowCuesToConsentedUsers`, `kShowCuesToSignedInUsers`,
  // `kShowCuesToAllUsers`). Signed-in users must additionally be eligible for
  // Gemini; signed-out users are only allowed by the "all users" tier and must
  // not be blocked by enterprise policy.
  bool IsUserEligibleForContextualCues(ProfileIOS* profile);

  // Checks if the user has enabled Gemini suggestions in settings.
  bool IsGeminiSuggestionsSettingEnabled() const;

  // Callback invoked when the Gemini suggestions setting, the Gemini consent,
  // sign-in state, History Sync state, or policies change.
  void OnSuggestionsPreferenceChanged();

  // Pre-initializes `InProcessCategoryClassificationService` so the on-device
  // model targets are registered and downloaded in the background as soon as
  // the profile is eligible for contextual cues.
  void MaybeWarmUpOnDeviceClassifier();

  // Returns the CapTrackerService for the associated profile, or nullptr.
  ContextualCueingCapTrackerService* GetCapTrackerService() const;

  // Returns the Feature Engagement Tracker for the associated profile, or
  // nullptr.
  feature_engagement::Tracker* GetFeatureEngagementTracker() const;

  // Notifies FET that the contextual cue promo is no longer showing and clears
  // `fet_dismiss_runner_`. No-op if the promo is not active.
  void DismissFeatureEngagementPromo();

  // Metadata captured when `BeginCuePresentation()` succeeds so terminal
  // interaction metrics carry the exact form factor, category, UKM source ID,
  // and presentation timestamp of the shown cue even if `InvalidateCue()`
  // clears `cue_ui_type_` or `active_category_type_` first.
  struct ShownCueMetricsState {
    CueFormFactor form_factor;
    std::optional<page_content_annotations::CategoryType> category;
    ukm::SourceId source_id = ukm::kInvalidSourceId;
    base::TimeTicks shown_time;
  };

  // Returns true if UKM may be recorded for `source_id` (valid source ID,
  // non-OTR profile, signed-in user with History Sync enabled).
  bool CanRecordUkm(ukm::SourceId source_id) const;

  // Updates `ukm_success_source_id_` and records `ContextualCueing.CueShown`
  // UKM with `kSuccess`, hashed `suggested_cuj` (falling back to `"Glic"`), and
  // commit-to-shown latency (from `GetLastCommittedItem()->GetTimestamp()`,
  // matching desktop) when eligible and `source_id` has not already recorded
  // `kSuccess`.
  void OnCueShownForUkm(ukm::SourceId source_id);

  // Records a non-`kSuccess` decision to UMA and, when eligible and `source_id`
  // has not already recorded `kSuccess`, to `ContextualCueing.CueShown` UKM.
  void RecordDecision(ContextualCueingDecision decision,
                      ukm::SourceId source_id);

  // Convenience overload using `web_state_`'s current document UKM source ID.
  void RecordDecision(ContextualCueingDecision decision);

  // Records UMA and UKM `ContextualCueing.CueInteraction` metrics for
  // `interaction` using the captured presentation `state`.
  void RecordCueInteractionMetrics(ContextualCueingInteraction interaction,
                                   const ShownCueMetricsState& state);

  // Snapshots `cue_` into `shown_cue_snapshot_` and logs it to Private Insights
  // as SHOWN. No-op without a cue.
  void LogCueShownToPrivateInsights();

  // Logs the presentation in `shown_cue_snapshot_` to Private Insights as
  // CLICKED and ends it, so that it logs at most one terminal interaction
  // event. No-op without a presentation.
  void LogCueClickedToPrivateInsights();

  // Logs the presentation in `shown_cue_snapshot_` to Private Insights as
  // DISMISSED and ends it, so that it logs at most one terminal interaction
  // event. No-op without a presentation.
  void LogCueDismissedToPrivateInsights();

  // Notifies the cap tracker of an explicit dismissal when `state` describes an
  // anchored message.
  void RecordCapTrackerDismissal(const ShownCueMetricsState& state);

  // Consumes `shown_cue_metrics_state_` and records `interaction` metrics at
  // most once per presentation. No-op if no cue presentation is active.
  void RecordTerminalCueInteraction(ContextualCueingInteraction interaction);

  // Ends the active cue presentation by clearing presentation metrics state
  // (when `cue_` is still active), clearing the Private Insights snapshot, and
  // dismissing the FET promo.
  void EndCuePresentation();

  // Consumes `settings_sheet_metrics_state_` and `settings_sheet_snapshot_`
  // and records `interaction` (UMA, UKM, and Private Insights) for the cue
  // presentation the settings sheet was opened from.
  void RecordSettingsSheetInteraction(ContextualCueingInteraction interaction);

  raw_ptr<web::WebState> web_state_ = nullptr;
  raw_ptr<Delegate> delegate_ = nullptr;
  GURL current_url_;

  PrefChangeRegistrar pref_change_registrar_;
  base::ScopedObservation<GeminiService, GeminiService::Observer>
      gemini_service_observation_{this};
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  base::ScopedObservation<syncer::SyncService, syncer::SyncServiceObserver>
      sync_service_observation_{this};

  // Runs `feature_engagement::Tracker::Dismissed` when the contextual cue chip
  // stops showing (or on tab helper destruction). Empty when not active.
  base::ScopedClosureRunner fet_dismiss_runner_;

  // Raw category annotations and confidence scores for the current page.
  std::optional<std::vector<page_content_annotations::Category>> categories_;
  // Structured multi-vertical classification result from
  // PageClassificationService (e.g. shopping, education) for the current page.
  std::optional<PageClassificationResult> page_classification_result_;
  // The top eligible category type determined for the current page.
  std::optional<page_content_annotations::CategoryType> active_category_type_;
  // TODO(crbug.com/559227915): Replace
  // `optimization_guide::proto::ContextualCue` with a dedicated model struct
  // holding only the validated fields required for UI presentation and cap
  // tracking. The contextual cue proto payload returned from server model
  // execution, containing UI labels and the prompt.
  std::optional<optimization_guide::proto::ContextualCue> cue_;
  // The UI surface (`kMessage` or `kOmniboxChip`) selected for `cue_`.
  std::optional<ContextualCueUiType> cue_ui_type_;
  // Background tabs sent with the latest `ContextualCueingRequest`, which
  // `BeginCuePresentation()` logs to Private Insights as the `recent_pages` of
  // the cue that request produced. Cleared once the request yields no cue or
  // its cue is invalidated.
  std::vector<optimization_guide::proto::Tab> cue_request_background_tabs_;
  // Snapshot of the current cue presentation, taken by
  // `BeginCuePresentation()`. CLICKED and DISMISSED are built from it rather
  // than from `cue_`, so they carry the `cue_id`, page context, and
  // `shown_time` of SHOWN. It deliberately survives `InvalidateCue()` and
  // `WasHidden()`: a chip tap starts Gemini before recording the click, and
  // starting Gemini invalidates the cue (in a posted task) and could hide the
  // tab. Cleared when the presentation ends: on click, on dismissal, on passive
  // timeout, on the next `BeginCuePresentation()`, on navigation to a new page,
  // or when the user is no longer eligible for suggestions.
  std::unique_ptr<ContextualCueSnapshot> shown_cue_snapshot_;
  // Metrics state for the currently active cue presentation, set by
  // `BeginCuePresentation()` and consumed on the first terminal interaction.
  std::optional<ShownCueMetricsState> shown_cue_metrics_state_;
  // Metrics state of the cue presentation that ended when the user opened the
  // settings sheet from it, consumed by the first action taken in the sheet.
  // Dropped if the sheet goes away without an action, on navigation to a new
  // page, or when the user is no longer eligible for suggestions.
  std::optional<ShownCueMetricsState> settings_sheet_metrics_state_;
  // Private Insights snapshot transferred from `shown_cue_snapshot_` when the
  // user opens the settings sheet, consumed by the first action taken in the
  // sheet (DISMISSED, CLICKED_SETTINGS, or EDIT_PROMPT). Shares the exact
  // lifecycle of `settings_sheet_metrics_state_`.
  std::unique_ptr<ContextualCueSnapshot> settings_sheet_snapshot_;
  // Timestamp when page classification started on a visible tab, used to
  // compute end-to-end latency to `BeginCuePresentation()`.
  base::TimeTicks classification_start_time_;
  // Last UKM source ID for which `ContextualCueing.CueShown` recorded
  // `kSuccess`. Prevents subsequent decisions on the same document (e.g. after
  // same-document navigations) from overwriting `kSuccess` on the singular UKM
  // event.
  ukm::SourceId ukm_success_source_id_ = ukm::kInvalidSourceId;
  // Document UKM source ID of the currently in-flight model execution request
  // (engaged whenever a request is in flight, even if the source ID is
  // `ukm::kInvalidSourceId`), used both to guard against duplicate requests and
  // to attribute `kNoLongerActiveTabAfterModelExecution` to the originating
  // document if navigation or tab hiding cancels the request.
  std::optional<ukm::SourceId> in_flight_model_execution_source_id_;
  // Whether `cue_` has already been presented on a UI surface.
  bool has_presented_cue_ = false;
  // Whether Gemini (Helios) is invoked in the hosting window, as last reported
  // by `ContextualCueingBrowserAgent` through `SetGeminiInvoked()`.
  bool is_gemini_invoked_ = false;
  // Last observed History Sync enabled state, used to ignore unrelated sync
  // cycle updates in `OnStateChanged()`.
  bool is_history_sync_enabled_ = false;

  std::unique_ptr<optimization_guide::ModelQualityLogEntry> log_entry_;

  base::ObserverList<Observer> observers_;

  base::ScopedObservation<web::WebState, web::WebStateObserver>
      web_state_observation_{this};

  // Handler for dispatching location bar badge commands.
  id<LocationBarBadgeCommands> location_bar_badge_handler_ = nil;
  // Handler for dispatching Gemini commands.
  id<GeminiCommands> gemini_handler_ = nil;

  // Tracks asynchronous `HistoryService` query tasks and cancels them upon
  // navigation or web state destruction.
  base::CancelableTaskTracker cancelable_task_tracker_;

  base::WeakPtrFactory<ContextualCueingTabHelper> weak_ptr_factory_{this};
};

}  // namespace contextual_cueing

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_CONTEXTUAL_CUEING_CONTEXTUAL_CUEING_TAB_HELPER_H_
