// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_tab_helper.h"

#import <algorithm>
#import <string_view>
#import <utility>

#import "base/check.h"
#import "base/containers/flat_set.h"
#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/metrics_hashes.h"
#import "base/strings/sys_string_conversions.h"
#import "base/strings/utf_string_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/time/time.h"
#import "components/contextual_cueing/contextual_cueing_enums.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/feature_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "components/history/core/browser/history_service.h"
#import "components/history/core/browser/history_types.h"
#import "components/optimization_guide/core/feature_registry/feature_registration.h"
#import "components/optimization_guide/core/model_execution/remote_model_executor.h"
#import "components/optimization_guide/core/model_quality/model_quality_log_entry.h"
#import "components/optimization_guide/core/optimization_guide_util.h"
#import "components/optimization_guide/proto/features/common_quality_data.pb.h"
#import "components/prefs/pref_service.h"
#import "components/private_insights/private_insights_service.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/account_capabilities.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/tribool.h"
#import "components/sync/service/sync_service.h"
#import "components/sync/service/sync_user_settings.h"
#import "components/ukm/ios/ukm_url_recorder.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/history/model/history_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/metrics/gemini_metrics.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service.h"
#import "ios/chrome/browser/intelligence/bwg/model/gemini_service_factory.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_prefs.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cue_infobar_delegate.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cue_log_event_builder.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_cap_tracker_service.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_cap_tracker_service_factory.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/contextual_cueing_prefs.h"
#import "ios/chrome/browser/intelligence/contextual_cueing/features.h"
#import "ios/chrome/browser/intelligence/on_device_category_classifier/in_process_category_classification_service_factory.h"
#import "ios/chrome/browser/intelligence/on_device_category_classifier/on_device_page_classification_service.h"
#import "ios/chrome/browser/intelligence/on_device_category_classifier/on_device_page_classification_service_factory.h"
#import "ios/chrome/browser/intelligence/page_classification/features.h"
#import "ios/chrome/browser/intelligence/page_classification/page_classification_service.h"
#import "ios/chrome/browser/intelligence/page_classification/page_classification_service_factory.h"
#import "ios/chrome/browser/location_bar/badge/model/badge_type.h"
#import "ios/chrome/browser/location_bar/badge/model/location_bar_badge_configuration.h"
#import "ios/chrome/browser/location_bar/badge/ui/location_bar_badge_constants.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service.h"
#import "ios/chrome/browser/optimization_guide/model/optimization_guide_service_factory.h"
#import "ios/chrome/browser/private_insights/model/features.h"
#import "ios/chrome/browser/private_insights/model/private_insights_service_factory.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/public/commands/location_bar_badge_commands.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/web/public/browser_state.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/navigation/navigation_manager.h"
#import "ios/web/public/web_state.h"
#import "services/metrics/public/cpp/metrics_utils.h"
#import "services/metrics/public/cpp/ukm_builders.h"
#import "services/metrics/public/cpp/ukm_recorder.h"

namespace contextual_cueing {

namespace {

using private_insights::events::ContextualCueLogEvent;

// Fallback CUJ name when the server cue omits `suggested_cuj`, matching
// desktop `ContextualCueingController::ShowCue()` (`GetName(kGlic)`).
constexpr std::string_view kDefaultSuggestedCuj = "Glic";

// Maps an optional `ContextualCueUiType` to the UMA `CueFormFactor`,
// defaulting to `kAnchoredMessage` when no UI type was assigned (e.g. in tests
// that set a cue directly).
CueFormFactor CueFormFactorForUiType(
    std::optional<ContextualCueUiType> ui_type) {
  if (!ui_type.has_value()) {
    return CueFormFactor::kAnchoredMessage;
  }
  switch (*ui_type) {
    case ContextualCueUiType::kMessage:
      return CueFormFactor::kAnchoredMessage;
    case ContextualCueUiType::kOmniboxChip:
      return CueFormFactor::kChip;
  }
}

// Returns the Private Insights service of the profile of `web_state`, or null
// if it has none: `kIOSPrivateInsightsService` is disabled or the profile is
// off-the-record.
private_insights::PrivateInsightsService* GetPrivateInsightsService(
    web::WebState* web_state) {
  if (!web_state || !base::FeatureList::IsEnabled(kIOSPrivateInsightsService)) {
    return nullptr;
  }
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state->GetBrowserState());
  if (!profile) {
    return nullptr;
  }
  return PrivateInsightsServiceFactory::GetForProfile(*profile);
}

// Logs the cue presentation in `snapshot` as `event_type`, if Private Insights
// logging is enabled and the profile of `web_state` has a service.
void LogToPrivateInsights(web::WebState* web_state,
                          ContextualCueLogEvent::EventType event_type,
                          const ContextualCueSnapshot& snapshot) {
  if (!IsPrivateInsightsLoggingEnabled()) {
    return;
  }
  private_insights::PrivateInsightsService* service =
      GetPrivateInsightsService(web_state);
  if (!service) {
    return;
  }
  service->LogContextualCueEvent(
      CreateContextualCueLogEvent(event_type, snapshot));
}

// Maps a `ContextualCueingInteraction` to its Private Insights `EventType`,
// matching desktop `RecordCueingInteractionToPrivateInsights()`.
ContextualCueLogEvent::EventType PrivateInsightsEventTypeForInteraction(
    ContextualCueingInteraction interaction) {
  switch (interaction) {
    case ContextualCueingInteraction::kCueClicked:
      return ContextualCueLogEvent::CLICKED;
    case ContextualCueingInteraction::kCueDismissed:
      return ContextualCueLogEvent::DISMISSED;
    case ContextualCueingInteraction::kCueSuggestionsSettings:
      return ContextualCueLogEvent::CLICKED_SETTINGS;
    case ContextualCueingInteraction::kCueEditPrompt:
      return ContextualCueLogEvent::EDIT_PROMPT;
  }
}

// Consumes `snapshot` and logs a terminal Private Insights interaction event
// so at most one terminal event is emitted per presentation.
void ConsumeSnapshotAndLogToPrivateInsights(
    web::WebState* web_state,
    std::unique_ptr<ContextualCueSnapshot>& snapshot,
    ContextualCueLogEvent::EventType event_type) {
  std::unique_ptr<ContextualCueSnapshot> consumed =
      std::exchange(snapshot, nullptr);
  if (!consumed) {
    return;
  }
  LogToPrivateInsights(web_state, event_type, *consumed);
}

}  // namespace

ContextualCueingTabHelper::ContextualCueingTabHelper(web::WebState* web_state)
    : web_state_(web_state),
      current_url_(web_state ? web_state->GetLastCommittedURL() : GURL()) {
  CHECK(web_state_);
  web_state_observation_.Observe(web_state_);

  if (IsGeminiContextualSuggestionsCuesEnabled()) {
    ProfileIOS* profile =
        ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
    if (profile && !profile->IsOffTheRecord()) {
      PrefService* prefs = profile->GetPrefs();
      if (prefs) {
        pref_change_registrar_.Init(prefs);
        pref_change_registrar_.Add(
            prefs::kIOSGeminiSuggestionsSetting,
            base::BindRepeating(
                &ContextualCueingTabHelper::OnSuggestionsPreferenceChanged,
                base::Unretained(this)));
        // The consented-users tier depends on this pref, which is cleared on
        // sign-out and set when the user accepts the Gemini FRE.
        pref_change_registrar_.Add(
            prefs::kIOSBwgConsent,
            base::BindRepeating(
                &ContextualCueingTabHelper::OnSuggestionsPreferenceChanged,
                base::Unretained(this)));
        // The `ChromeSuggestionsSettings` policy can be refreshed while the
        // browser is running.
        pref_change_registrar_.Add(
            optimization_guide::prefs::kChromeSuggestionsSettings,
            base::BindRepeating(
                &ContextualCueingTabHelper::OnSuggestionsPreferenceChanged,
                base::Unretained(this)));
      }

      GeminiService* gemini_service =
          GeminiServiceFactory::GetForProfile(profile);
      if (gemini_service) {
        gemini_service_observation_.Observe(gemini_service);
      }

      signin::IdentityManager* identity_manager =
          IdentityManagerFactory::GetForProfile(profile);
      if (identity_manager) {
        identity_manager_observation_.Observe(identity_manager);
      }

      syncer::SyncService* sync_service =
          SyncServiceFactory::GetForProfile(profile);
      if (sync_service) {
        is_history_sync_enabled_ =
            sync_service->GetUserSettings()->GetSelectedTypes().Has(
                syncer::UserSelectableType::kHistory);
        sync_service_observation_.Observe(sync_service);
      }

      MaybeWarmUpOnDeviceClassifier();
    }
  }
}

ContextualCueingTabHelper::~ContextualCueingTabHelper() {
  DismissFeatureEngagementPromo();
}

void ContextualCueingTabHelper::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void ContextualCueingTabHelper::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

const std::optional<std::vector<page_content_annotations::Category>>&
ContextualCueingTabHelper::GetCategories() const {
  return categories_;
}

const std::optional<PageClassificationResult>&
ContextualCueingTabHelper::GetPageClassificationResult() const {
  return page_classification_result_;
}

const std::optional<optimization_guide::proto::ContextualCue>&
ContextualCueingTabHelper::GetContextualCue() const {
  return cue_;
}

std::optional<ContextualCueUiType>
ContextualCueingTabHelper::GetContextualCueUiType() const {
  return cue_ui_type_;
}

std::optional<page_content_annotations::CategoryType>
ContextualCueingTabHelper::GetActiveCategoryType() const {
  return active_category_type_;
}

bool ContextualCueingTabHelper::BeginCuePresentation() {
  CHECK(!fet_dismiss_runner_);
  // Each call starts a new presentation, even if FET rejects it below, so a
  // later click is never attributed to an earlier one.
  shown_cue_snapshot_.reset();
  shown_cue_metrics_state_.reset();
  settings_sheet_metrics_state_.reset();
  settings_sheet_snapshot_.reset();
  feature_engagement::Tracker* tracker = GetFeatureEngagementTracker();
  if (tracker && !IsIgnoreContextualCueingThresholdsEnabled()) {
    if (!tracker->ShouldTriggerHelpUI(
            feature_engagement::kIPHiOSGeminiContextualCueChip)) {
      RecordDecision(ContextualCueingDecision::kTargetFeatureNotEligible);
      // FET owns promo arbitration; drop the cue so no surface keeps showing a
      // chip that FET has not authorized.
      InvalidateCue();
      return false;
    }
    fet_dismiss_runner_.ReplaceClosure(base::BindOnce(
        [](feature_engagement::Tracker* tracker) {
          tracker->Dismissed(
              feature_engagement::kIPHiOSGeminiContextualCueChip);
        },
        base::Unretained(tracker)));
  }

  RecordContextualCueingDecision(ContextualCueingDecision::kSuccess);
  const base::TimeTicks now = base::TimeTicks::Now();
  const ukm::SourceId source_id =
      web_state_ ? ukm::GetSourceIdForWebStateDocument(web_state_)
                 : ukm::kInvalidSourceId;
  CueFormFactor form_factor = CueFormFactorForUiType(cue_ui_type_);
  std::optional<base::TimeDelta> latency;
  if (!classification_start_time_.is_null()) {
    latency = now - classification_start_time_;
    classification_start_time_ = base::TimeTicks();
  }
  shown_cue_metrics_state_ = ShownCueMetricsState{
      .form_factor = form_factor,
      .category = active_category_type_,
      .source_id = source_id,
      .shown_time = now,
  };
  RecordContextualCueShown(form_factor, active_category_type_, latency);
  OnCueShownForUkm(source_id);

  ContextualCueingCapTrackerService* cap_service = GetCapTrackerService();
  if (cap_service && web_state_) {
    cap_service->RecordCueShown(web_state_->GetLastCommittedURL(),
                                active_category_type_);
  }
  LogCueShownToPrivateInsights();
  return true;
}

void ContextualCueingTabHelper::RecordCueDismissed() {
  // Tearing down the UI of a cue that was invalidated programmatically (e.g.
  // Gemini opened from another entry point, or the tab was hidden) can still
  // notify this method. `InvalidateCue()` resets `cue_` before removing the UI
  // so that those notifications are not recorded as a dismissal.
  if (cue_.has_value() && shown_cue_metrics_state_.has_value()) {
    RecordCapTrackerDismissal(*shown_cue_metrics_state_);
    RecordTerminalCueInteraction(ContextualCueingInteraction::kCueDismissed);
    LogCueDismissedToPrivateInsights();
  }
  EndCuePresentation();
}

void ContextualCueingTabHelper::RecordCueTimedOut() {
  EndCuePresentation();
}

void ContextualCueingTabHelper::OnCueChipCollapsed() {
  DismissFeatureEngagementPromo();
}

void ContextualCueingTabHelper::RecordCueSettingsSheetOpened() {
  // Overwritten even without an active presentation, so that the sheet never
  // records an interaction for a presentation it was not opened from.
  const bool has_active_presentation =
      cue_.has_value() && shown_cue_metrics_state_.has_value();
  settings_sheet_metrics_state_ =
      has_active_presentation ? shown_cue_metrics_state_ : std::nullopt;
  settings_sheet_snapshot_ =
      has_active_presentation ? std::move(shown_cue_snapshot_) : nullptr;
  EndCuePresentation();
}

void ContextualCueingTabHelper::RecordCueClicked() {
  std::optional<page_content_annotations::CategoryType> category =
      shown_cue_metrics_state_.has_value() ? shown_cue_metrics_state_->category
                                           : active_category_type_;
  RecordTerminalCueInteraction(ContextualCueingInteraction::kCueClicked);

  ContextualCueingCapTrackerService* cap_service = GetCapTrackerService();
  if (cap_service && web_state_) {
    cap_service->RecordCueClicked(web_state_->GetLastCommittedURL(), category);
  }

  feature_engagement::Tracker* tracker = GetFeatureEngagementTracker();
  if (tracker) {
    tracker->NotifyEvent(
        feature_engagement::events::kIOSGeminiContextualCueChipUsed);
  }

  LogCueClickedToPrivateInsights();
  DismissFeatureEngagementPromo();
}

void ContextualCueingTabHelper::RecordCueEditPrompt() {
  RecordSettingsSheetInteraction(ContextualCueingInteraction::kCueEditPrompt);
}

void ContextualCueingTabHelper::RecordCueSuggestionsSettings() {
  RecordSettingsSheetInteraction(
      ContextualCueingInteraction::kCueSuggestionsSettings);
}

void ContextualCueingTabHelper::RecordCueSettingsSheetDismissed() {
  if (settings_sheet_metrics_state_.has_value()) {
    RecordCapTrackerDismissal(*settings_sheet_metrics_state_);
  }
  RecordSettingsSheetInteraction(ContextualCueingInteraction::kCueDismissed);
}

void ContextualCueingTabHelper::ResetCueSettingsSheetState() {
  settings_sheet_metrics_state_.reset();
  settings_sheet_snapshot_.reset();
}

bool ContextualCueingTabHelper::HasActiveCuePresentationForTesting() const {
  return shown_cue_metrics_state_.has_value();
}

void ContextualCueingTabHelper::SetContextualCueForTesting(
    optimization_guide::proto::ContextualCue cue) {
  cue_ = std::move(cue);
}

void ContextualCueingTabHelper::SetGeminiInvoked(bool is_invoked) {
  if (is_gemini_invoked_ == is_invoked) {
    return;
  }
  is_gemini_invoked_ = is_invoked;
  if (!is_invoked || !cue_.has_value()) {
    return;
  }
  // Tapping the cue itself invokes Gemini, potentially synchronously from
  // within the infobar's `Accept()` or the badge tap handler. Invalidating
  // synchronously would destroy the infobar delegate mid-call and drop
  // `active_category_type_` before `RecordCueClicked()` runs, so defer it.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&ContextualCueingTabHelper::InvalidateCue,
                                weak_ptr_factory_.GetWeakPtr()));
}

void ContextualCueingTabHelper::SetLocationBarBadgeCommandsHandler(
    id<LocationBarBadgeCommands> handler) {
  location_bar_badge_handler_ = handler;
}

void ContextualCueingTabHelper::SetGeminiHandler(id<GeminiCommands> handler) {
  gemini_handler_ = handler;
}

NSString* ContextualCueingTabHelper::GetContextualCuePrompt() const {
  if (!cue_.has_value()) {
    return nil;
  }
  return base::SysUTF8ToNSString(cue_->gemini_in_chrome_surface().prompt());
}

bool ContextualCueingTabHelper::ShowContextualCueInfobar(
    id<GeminiCommands> gemini_handler) {
  if (!web_state_) {
    return false;
  }
  id<GeminiCommands> handler =
      gemini_handler ? gemini_handler : gemini_handler_;
  return ContextualCueInfobarDelegate::Create(web_state_, handler);
}

bool ContextualCueingTabHelper::ShowContextualCueChip(
    id<LocationBarBadgeCommands> badge_handler) {
  if (!web_state_ || !cue_.has_value()) {
    return false;
  }

  id<LocationBarBadgeCommands> handler =
      badge_handler ? badge_handler : location_bar_badge_handler_;
  if (!handler) {
    return false;
  }
  // The chip is only shown once the Feature Engagement Tracker has accepted
  // the presentation.
  if (!BeginCuePresentation()) {
    return false;
  }

  // The server proto separates the cue into different fields depending on the
  // presentation format (e.g. `anchored_message_cue.action_text` for short
  // button/chip actions, `suggested_cuj` for CUJ descriptions, and
  // `anchored_message_text` for banner messages). For the omnibox chip, prefer
  // the concise action verb if available, falling back to the suggested CUJ
  // text.
  std::string action_text_str;
  if (cue_->has_anchored_message_cue() &&
      !cue_->anchored_message_cue().action_text().empty()) {
    action_text_str = cue_->anchored_message_cue().action_text();
  } else if (!cue_->suggested_cuj().empty()) {
    action_text_str = cue_->suggested_cuj();
  }
  NSString* action_text = base::SysUTF8ToNSString(action_text_str);
  UIImage* icon = SymbolWithPointSize(SymbolSparkles, kBadgeSymbolPointSize);

  LocationBarBadgeConfiguration* config = [[LocationBarBadgeConfiguration alloc]
       initWithBadgeType:LocationBarBadgeType::kGeminiServerContextualCueChip
      accessibilityLabel:action_text
              badgeImage:icon];
  config.badgeText = action_text;
  // The badge stays in the location bar after the chip collapses, so the cue
  // can still be opened for as long as its page is shown.
  config.shouldHideBadgeAfterChipCollapse = NO;

  [handler updateBadgeConfig:config];
  return true;
}

bool ContextualCueingTabHelper::PresentContextualCue() {
  if (!cue_.has_value() || !cue_ui_type_.has_value() || has_presented_cue_) {
    return false;
  }
  // `SetGeminiInvoked()` defers `InvalidateCue()` to a posted task, so a
  // stored cue may still exist if the tab becomes visible before it runs. The
  // user is already engaged with Gemini, so drop the cue instead of showing it.
  if (is_gemini_invoked_) {
    RecordDecision(ContextualCueingDecision::kSidePanelShowing);
    InvalidateCue();
    return false;
  }
  bool presented = false;
  switch (*cue_ui_type_) {
    case ContextualCueUiType::kMessage:
      presented = ShowContextualCueInfobar();
      break;
    case ContextualCueUiType::kOmniboxChip:
      presented = ShowContextualCueChip();
      break;
  }
  if (presented) {
    has_presented_cue_ = true;
  }
  return presented;
}

#pragma mark - web::WebStateObserver

void ContextualCueingTabHelper::DidFinishNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  if (!navigation_context->HasCommitted()) {
    return;
  }

  const GURL& url = navigation_context->GetUrl();
  const GURL& new_url_without_ref = url.GetWithoutRef();
  if (new_url_without_ref == current_url_.GetWithoutRef()) {
    return;
  }
  current_url_ = url;

  // A navigation to a new page invalidates the cue: `CancelClassification()`
  // below tears down its infobar or chip, so no click can follow for it. Drop
  // its snapshot so that a later `RecordCueClicked()` is not attributed to it.
  shown_cue_snapshot_.reset();
  shown_cue_metrics_state_.reset();
  settings_sheet_metrics_state_.reset();
  settings_sheet_snapshot_.reset();
  // Record cancellation before clearing `ukm_success_source_id_` so a
  // same-document in-flight request cancelled by a cross-document navigation
  // does not overwrite `kSuccess` on the originating document's singular UKM
  // event.
  if (in_flight_model_execution_source_id_.has_value()) {
    RecordDecision(
        ContextualCueingDecision::kNoLongerActiveTabAfterModelExecution,
        *in_flight_model_execution_source_id_);
  }
  if (!navigation_context->IsSameDocument()) {
    ukm_success_source_id_ = ukm::kInvalidSourceId;
  }

  if (!IsGeminiSuggestionsSettingEnabled()) {
    CancelClassification();
    categories_.reset();
    page_classification_result_.reset();
    return;
  }

  if (url.is_valid() && url.SchemeIsHTTPOrHTTPS() &&
      !navigation_context->GetError()) {
    ContextualCueingCapTrackerService* cap_service = GetCapTrackerService();
    if (cap_service) {
      cap_service->RecordPageNavigation();
    }
  }

  CancelClassification();
  categories_.reset();
  page_classification_result_.reset();

  if (navigation_context->IsSameDocument()) {
    StartClassification();
  }
}

void ContextualCueingTabHelper::PageLoaded(
    web::WebState* web_state,
    web::PageLoadCompletionStatus load_completion_status) {
  if (!IsGeminiSuggestionsSettingEnabled()) {
    return;
  }
  if (load_completion_status == web::PageLoadCompletionStatus::SUCCESS) {
    StartClassification();
  }
}

void ContextualCueingTabHelper::WasShown(web::WebState* web_state) {
  if (!IsGeminiSuggestionsSettingEnabled()) {
    return;
  }
  if (cue_.has_value() && !has_presented_cue_) {
    PresentContextualCue();
    return;
  }
  if (!categories_.has_value() && web_state_ && web_state_->IsVisible() &&
      !web_state_->IsLoading() &&
      web_state_->GetLastCommittedURL().is_valid()) {
    StartClassification();
  }
}

void ContextualCueingTabHelper::WasHidden(web::WebState* web_state) {
  if (in_flight_model_execution_source_id_.has_value()) {
    RecordDecision(
        ContextualCueingDecision::kNoLongerActiveTabAfterModelExecution,
        *in_flight_model_execution_source_id_);
  }
  CancelClassification();
}

void ContextualCueingTabHelper::WebStateDestroyed(web::WebState* web_state) {
  CancelClassification();
  pref_change_registrar_.Reset();
  gemini_service_observation_.Reset();
  identity_manager_observation_.Reset();
  sync_service_observation_.Reset();
  web_state_observation_.Reset();
  web_state_ = nullptr;
}

void ContextualCueingTabHelper::CancelClassification() {
  if (!web_state_) {
    return;
  }
  weak_ptr_factory_.InvalidateWeakPtrs();
  cancelable_task_tracker_.TryCancelAll();
  log_entry_.reset();
  in_flight_model_execution_source_id_.reset();
  classification_start_time_ = base::TimeTicks();

  DismissFeatureEngagementPromo();

  InvalidateCue();

  // By using `GetForProfileIfExists`, it avoids initializing services when
  // cancelling: if they don't exist yet, there is no work to cancel, and
  // creating them here would unnecessarily load heavy models/services.
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  CHECK(profile);
  OnDevicePageClassificationService* on_device_page_classification_service =
      OnDevicePageClassificationServiceFactory::GetForProfileIfExists(profile);
  if (on_device_page_classification_service) {
    on_device_page_classification_service->CancelClassification(web_state_);
  }

  PageClassificationService* page_classification_service =
      PageClassificationServiceFactory::GetForProfileIfExists(profile);
  if (page_classification_service) {
    page_classification_service->CancelClassification(web_state_);
  }
}

void ContextualCueingTabHelper::StartClassification() {
  if (!web_state_ || !web_state_->IsVisible()) {
    return;
  }

  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  CHECK(profile);
  if (profile->IsOffTheRecord()) {
    return;
  }

  CHECK(IsGeminiSuggestionsSettingEnabled());

  // Unlike the user eligibility checks below, the enterprise policy is
  // enforced even when thresholds are ignored for testing.
  if (!ChromeSuggestionsAllowedByPolicy(profile->GetPrefs())) {
    RecordDecision(ContextualCueingDecision::kDisabledByEnterprisePolicy);
    return;
  }

  if (!IsIgnoreContextualCueingThresholdsEnabled()) {
    if (!IsUserEligibleForContextualCues(profile)) {
      RecordDecision(ContextualCueingDecision::kUserIneligible);
      return;
    }

    // Signed-out users cannot enable history sync; they only reach this point
    // through the "all users" tier, which exempts them from the requirement.
    if (IsUserSignedIn(profile) && !IsHistorySyncEnabled(profile)) {
      RecordDecision(ContextualCueingDecision::kHistorySyncOff);
      return;
    }
  }

  const GURL& url = web_state_->GetLastCommittedURL();
  std::string mime_type = web_state_->GetContentsMimeType();
  if (mime_type.empty()) {
    mime_type = "text/html";
  }
  ContextualCueingEvaluator evaluator(GetCapTrackerService(),
                                      GetFeatureEngagementTracker());
  ContextualCueingDecision page_decision =
      evaluator.EvaluatePageEligibility(url, mime_type);
  // Check if we are eligible to show a cue before classifying the page.
  if (page_decision != ContextualCueingDecision::kSuccess) {
    RecordDecision(page_decision);
    return;
  }

  classification_start_time_ = base::TimeTicks::Now();

  PageClassificationMode mode = IsIgnoreContextualCueingThresholdsEnabled()
                                    ? PageClassificationMode::kOnDeviceOnly
                                    : GetPageClassificationMode();

  if (mode == PageClassificationMode::kVerticalsOnly) {
    RequestPageClassificationService(url);
  } else {
    // Mode is kOnDeviceOnly or kOnDeviceWithVerticalsFallback.
    OnDevicePageClassificationService* on_device_page_classification_service =
        OnDevicePageClassificationServiceFactory::GetForProfile(profile);
    if (on_device_page_classification_service) {
      on_device_page_classification_service->ClassifyWebState(
          web_state_,
          base::BindOnce(&ContextualCueingTabHelper::OnPageClassified,
                         weak_ptr_factory_.GetWeakPtr(), url));
    } else if (mode == PageClassificationMode::kOnDeviceWithVerticalsFallback) {
      RequestPageClassificationService(url);
    }
  }
}

void ContextualCueingTabHelper::RequestPageClassificationService(
    const GURL& url) {
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  CHECK(profile);
  PageClassificationService* page_classification_service =
      PageClassificationServiceFactory::GetForProfile(profile);
  if (page_classification_service) {
    page_classification_service->ClassifyWebState(
        web_state_,
        base::BindOnce(&ContextualCueingTabHelper::
                           OnPageClassificationServiceResultReceived,
                       weak_ptr_factory_.GetWeakPtr(), url));
  }
}

// TODO(crbug.com/517561797): Unify OnDevicePageClassificationService under the
// PageClassificationService interface so both paths share the same result
// callback and types.
void ContextualCueingTabHelper::OnPageClassified(
    const GURL& expected_url,
    const std::optional<std::vector<page_content_annotations::Category>>&
        categories) {
  if (!web_state_ || web_state_->GetLastCommittedURL() != expected_url) {
    return;
  }

  // If OnDevice model was unavailable / returned std::nullopt and fallback is
  // enabled, trigger PageClassificationService.
  if (!categories.has_value() && !IsIgnoreContextualCueingThresholdsEnabled() &&
      GetPageClassificationMode() ==
          PageClassificationMode::kOnDeviceWithVerticalsFallback) {
    RequestPageClassificationService(expected_url);
    return;
  }

  ProcessClassificationResult(expected_url, categories);
}

void ContextualCueingTabHelper::OnPageClassificationServiceResultReceived(
    const GURL& expected_url,
    const PageClassificationResult& result) {
  if (!web_state_ || web_state_->GetLastCommittedURL() != expected_url) {
    return;
  }

  page_classification_result_ = result;

  // TODO(crbug.com/517561797): Remove this translation once
  // ContextualCueingEvaluator accepts PageClassificationResult directly.
  std::vector<page_content_annotations::Category> eligible_categories;
  for (const auto& category_result : result.category_results) {
    if (category_result.is_eligible) {
      eligible_categories.push_back(page_content_annotations::Category{
          .category_type = category_result.category_type,
          .score = category_result.score,
      });
    }
  }

  std::optional<std::vector<page_content_annotations::Category>> opt_categories;
  if (!eligible_categories.empty()) {
    opt_categories = std::move(eligible_categories);
  }

  ProcessClassificationResult(expected_url, opt_categories);
}

void ContextualCueingTabHelper::ProcessClassificationResult(
    const GURL& expected_url,
    const std::optional<std::vector<page_content_annotations::Category>>&
        categories) {
  categories_ = categories;

  for (Observer& observer : observers_) {
    observer.OnPageClassificationCompleted(this, categories_);
  }

  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  CHECK(profile);
  if (!IsGeminiSuggestionsSettingEnabled()) {
    RecordDecision(ContextualCueingDecision::kUserOptedOut);
    return;
  }
  if (!ChromeSuggestionsAllowedByPolicy(profile->GetPrefs())) {
    RecordDecision(ContextualCueingDecision::kDisabledByEnterprisePolicy);
    return;
  }
  if (!IsIgnoreContextualCueingThresholdsEnabled() &&
      !IsUserEligibleForContextualCues(profile)) {
    RecordDecision(ContextualCueingDecision::kUserIneligible);
    return;
  }

  if (!categories_.has_value() || categories_->empty()) {
    RecordDecision(ContextualCueingDecision::kFailedCategoryClassification);
    return;
  }

  // Do not issue duplicate requests if a cue is already available or model
  // execution is already in flight.
  if (cue_.has_value() || in_flight_model_execution_source_id_.has_value()) {
    return;
  }

  std::string mime_type = web_state_->GetContentsMimeType();
  if (mime_type.empty()) {
    mime_type = "text/html";
  }
  ContextualCueingEvaluator evaluator(GetCapTrackerService(),
                                      GetFeatureEngagementTracker());
  ContextualCueingEvaluator::EvaluationResult evaluation_result =
      evaluator.Evaluate(expected_url, *categories_, mime_type);
  if (!evaluation_result.is_eligible()) {
    RecordDecision(evaluation_result.decision);
    return;
  }

  if (evaluation_result.top_category.has_value()) {
    active_category_type_ = evaluation_result.top_category->category_type;
  }

  // Skips cue generation while Gemini is invoked.
  if (is_gemini_invoked_) {
    RecordDecision(ContextualCueingDecision::kSidePanelShowing);
    return;
  }

  if (IsGeminiContextualSuggestionsCuesServerModelExecutionEnabled()) {
    InitiateModelExecutionRequest(expected_url);
  }
}

void ContextualCueingTabHelper::InitiateModelExecutionRequest(
    const GURL& expected_url) {
  if (!web_state_ || web_state_->GetLastCommittedURL() != expected_url) {
    return;
  }
  if (cue_.has_value() || in_flight_model_execution_source_id_.has_value()) {
    return;
  }

  const ukm::SourceId request_source_id =
      ukm::GetSourceIdForWebStateDocument(web_state_);

  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  CHECK(profile);
  OptimizationGuideService* service =
      OptimizationGuideServiceFactory::GetForProfile(profile);
  if (!service) {
    RecordDecision(ContextualCueingDecision::kModelExecutionUnavailable,
                   request_source_id);
    return;
  }
  in_flight_model_execution_source_id_ = request_source_id;

  optimization_guide::proto::ContextualCueingRequest request;
  request.mutable_active_tab_page_context()->set_url(expected_url.spec());
  request.mutable_active_tab_page_context()->set_title(
      base::UTF16ToUTF8(web_state_->GetTitle()));
  request.add_supported_surfaces(
      optimization_guide::proto::CONTEXTUAL_CUEING_SURFACE_GEMINI_IN_CHROME);
  request.set_chrome_platform(optimization_guide::proto::CHROME_PLATFORM_IOS);
  request.mutable_client_capabilities()->set_supports_multitab(false);

  const size_t max_historical_tabs = kMaxHistoricalTabs.Get();
  if (max_historical_tabs > 0) {
    history::HistoryService* history_service =
        ios::HistoryServiceFactory::GetForProfile(profile);
    if (history_service) {
      history::QueryOptions options;
      options.begin_time = base::Time::Now() - kHistoricalTabsTimeWindow.Get();
      options.duplicate_policy = history::QueryOptions::REMOVE_ALL_DUPLICATES;
      options.policy_for_404_visits =
          history::VisitQuery404sPolicy::kExclude404s;
      // Only include visits originating from the local device (stored with an
      // empty `originator_cache_guid`) that are known to sync.
      options.restrict_to_synced_urls = true;
      options.client_ids = {""};
      // Buffer the query limit to account for deduplication against the active
      // tab, background tabs, and duplicate URL visits.
      options.max_count =
          max_historical_tabs * 2 + kMaxBackgroundTabs.Get() + 1;
      history_service->QueryHistory(
          std::u16string(), options,
          base::BindOnce(&ContextualCueingTabHelper::OnHistoryQueryComplete,
                         weak_ptr_factory_.GetWeakPtr(), expected_url,
                         request_source_id, std::move(request)),
          &cancelable_task_tracker_);
      return;
    }
  }

  OnHistoryQueryComplete(expected_url, request_source_id, std::move(request),
                         history::QueryResults());
}

void ContextualCueingTabHelper::OnHistoryQueryComplete(
    const GURL& expected_url,
    ukm::SourceId request_source_id,
    optimization_guide::proto::ContextualCueingRequest request,
    history::QueryResults results) {
  if (!web_state_ || web_state_->GetLastCommittedURL() != expected_url) {
    in_flight_model_execution_source_id_.reset();
    RecordDecision(
        ContextualCueingDecision::kNoLongerActiveTabAfterModelExecution,
        request_source_id);
    return;
  }

  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  CHECK(profile);
  OptimizationGuideService* service =
      OptimizationGuideServiceFactory::GetForProfile(profile);
  if (!service) {
    in_flight_model_execution_source_id_.reset();
    RecordDecision(ContextualCueingDecision::kModelExecutionUnavailable,
                   request_source_id);
    return;
  }

  base::flat_set<GURL> seen_urls = {expected_url.GetWithoutRef()};
  if (delegate_) {
    std::vector<BackgroundTabContext> bg_contexts =
        delegate_->GetEligibleBackgroundTabs(web_state_,
                                             kMaxBackgroundTabs.Get());
    for (const auto& bg_context : bg_contexts) {
      if (!bg_context.url.is_valid() ||
          !seen_urls.insert(bg_context.url.GetWithoutRef()).second) {
        continue;
      }
      auto* tab_context = request.add_background_tabs();
      tab_context->set_url(bg_context.url.spec());
      tab_context->set_title(bg_context.title);
    }
  }

  // Kept for `BeginCuePresentation()`, which logs them as the `recent_pages` of
  // the cue this request produces.
  cue_request_background_tabs_.assign(request.background_tabs().begin(),
                                      request.background_tabs().end());

  const size_t max_historical_tabs = kMaxHistoricalTabs.Get();
  if (!results.empty() && max_historical_tabs > 0) {
    for (const auto& visit : results) {
      if (static_cast<size_t>(request.historical_tabs_size()) >=
          max_historical_tabs) {
        break;
      }
      if (!visit.url().is_valid() || !visit.url().SchemeIsHTTPOrHTTPS()) {
        continue;
      }
      if (!seen_urls.insert(visit.url().GetWithoutRef()).second) {
        continue;
      }
      auto* historical_tab = request.add_historical_tabs();
      historical_tab->set_url(visit.url().spec());
      historical_tab->set_title(base::UTF16ToUTF8(visit.title()));
    }
  }

  service->ExecuteModel(
      optimization_guide::ModelBasedCapabilityKey::kContextualCueing, request,
      {.service_type =
           kUsePrivateAi.Get()
               ? optimization_guide::ModelExecutionServiceType::kPrivateAi
               : optimization_guide::ModelExecutionServiceType::kDefault},
      base::BindOnce(
          &ContextualCueingTabHelper::OnModelExecutionResponseReceived,
          weak_ptr_factory_.GetWeakPtr(), expected_url, request_source_id));
}

void ContextualCueingTabHelper::OnModelExecutionResponseReceived(
    const GURL& expected_url,
    ukm::SourceId request_source_id,
    optimization_guide::OptimizationGuideModelExecutionResult result,
    std::unique_ptr<optimization_guide::ModelQualityLogEntry> log_entry) {
  in_flight_model_execution_source_id_.reset();
  if (!web_state_ || web_state_->GetLastCommittedURL() != expected_url) {
    RecordDecision(
        ContextualCueingDecision::kNoLongerActiveTabAfterModelExecution,
        request_source_id);
    return;
  }

  log_entry_ = std::move(log_entry);

  // Gemini may have been invoked while model execution was in flight. The user
  // is already engaged with Gemini, so drop the response instead of storing a
  // cue in `cue_` that can never be shown.
  if (is_gemini_invoked_) {
    RecordDecision(ContextualCueingDecision::kSidePanelShowing,
                   request_source_id);
    NotifyContextualCueReceived(std::nullopt);
    return;
  }

  if (!result.response.has_value()) {
    RecordDecision(ContextualCueingDecision::kModelExecutionFailed,
                   request_source_id);
    NotifyContextualCueReceived(std::nullopt);
    return;
  }

  auto response = optimization_guide::ParsedAnyMetadata<
      optimization_guide::proto::ContextualCueingResponse>(
      result.response.value());
  if (!response) {
    RecordDecision(
        ContextualCueingDecision::kModelExecutionResponseFailedToParse,
        request_source_id);
    NotifyContextualCueReceived(std::nullopt);
    return;
  }
  if (response->contextual_cues_size() == 0) {
    RecordDecision(ContextualCueingDecision::kNoCues, request_source_id);
    NotifyContextualCueReceived(std::nullopt);
    return;
  }

  const optimization_guide::proto::ContextualCue& cue =
      response->contextual_cues(0);
  // The proto defines `fulfillment_surface` as a `oneof` to support different
  // surfaces (and future additions). Validate that the surface is populated
  // and set to Gemini in Chrome (GiC), as it is currently the only fulfillment
  // surface supported on iOS, and that it contains a valid prepopulated prompt.
  if (cue.fulfillment_surface_case() !=
          optimization_guide::proto::ContextualCue::kGeminiInChromeSurface ||
      !cue.has_gemini_in_chrome_surface()) {
    RecordDecision(ContextualCueingDecision::kUnknownFulfillmentSurface,
                   request_source_id);
    NotifyContextualCueReceived(std::nullopt);
    return;
  }
  if (cue.gemini_in_chrome_surface().prompt().empty()) {
    // Reuse `kMissingAnchoredMessageText` since `ContextualCueingDecision` has
    // no dedicated missing-prompt bucket.
    RecordDecision(ContextualCueingDecision::kMissingAnchoredMessageText,
                   request_source_id);
    NotifyContextualCueReceived(std::nullopt);
    return;
  }

  ContextualCueingCapTrackerService* cap_service = GetCapTrackerService();
  if (cap_service) {
    ContextualCueingDecision cap_decision =
        cap_service->CanShowNudge(expected_url);
    if (cap_decision != ContextualCueingDecision::kSuccess) {
      RecordDecision(cap_decision, request_source_id);
      NotifyContextualCueReceived(std::nullopt);
      return;
    }
  }

  feature_engagement::Tracker* tracker = GetFeatureEngagementTracker();
  if (tracker && !IsIgnoreContextualCueingThresholdsEnabled() &&
      !tracker->WouldTriggerHelpUI(
          feature_engagement::kIPHiOSGeminiContextualCueChip)) {
    RecordDecision(ContextualCueingDecision::kTargetFeatureNotEligible,
                   request_source_id);
    NotifyContextualCueReceived(std::nullopt);
    return;
  }

  NotifyContextualCueReceived(cue);
}

void ContextualCueingTabHelper::NotifyContextualCueReceived(
    std::optional<optimization_guide::proto::ContextualCue> cue) {
  cue_ = std::move(cue);
  has_presented_cue_ = false;
  if (cue_.has_value()) {
    ContextualCueingCapTrackerService* cap_service = GetCapTrackerService();
    if (cap_service && active_category_type_.has_value()) {
      cue_ui_type_ =
          cap_service->GetCueUiTypeForCategory(*active_category_type_);
    } else {
      cue_ui_type_ = ContextualCueUiType::kMessage;
    }
  } else {
    cue_ui_type_.reset();
    // Only kept for a cue.
    cue_request_background_tabs_.clear();
  }
  for (Observer& observer : observers_) {
    observer.OnContextualCueReceived(this, cue_);
  }
  if (cue_.has_value() && web_state_ && web_state_->IsVisible()) {
    PresentContextualCue();
  }
  // Clear the classification timestamp whether or not presentation succeeded so
  // background tab dwell time or deferred retries are never attributed to
  // end-to-end cue latency.
  classification_start_time_ = base::TimeTicks();
}

void ContextualCueingTabHelper::InvalidateCue() {
  active_category_type_.reset();
  has_presented_cue_ = false;
  classification_start_time_ = base::TimeTicks();
  cue_request_background_tabs_.clear();
  DismissFeatureEngagementPromo();
  if (!cue_.has_value()) {
    return;
  }
  // Reset the cue before removing its UI: the removal can synchronously call
  // back into `RecordCueDismissed()`, which must not record a dismissal for a
  // cue that the user did not dismiss.
  cue_.reset();
  cue_ui_type_.reset();
  if (web_state_) {
    ContextualCueInfobarDelegate::Remove(web_state_);
  }
  if (location_bar_badge_handler_) {
    [location_bar_badge_handler_
        hideBadgeForType:LocationBarBadgeType::kGeminiServerContextualCueChip];
  }
  for (Observer& observer : observers_) {
    observer.OnContextualCueInvalidated(this);
  }
}

bool ContextualCueingTabHelper::IsHistorySyncEnabled(
    ProfileIOS* profile) const {
  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile);
  if (!sync_service) {
    return false;
  }
  return sync_service->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kHistory);
}

bool ContextualCueingTabHelper::IsUserSignedIn(ProfileIOS* profile) const {
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  return identity_manager &&
         identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin);
}

bool ContextualCueingTabHelper::IsUserEligibleForGemini(ProfileIOS* profile) {
  GeminiService* gemini_service = GeminiServiceFactory::GetForProfile(profile);
  return gemini_service && gemini_service->IsProfileEligibleForGemini();
}

bool ContextualCueingTabHelper::IsUserEligibleForContextualCues(
    ProfileIOS* profile) {
  PrefService* prefs = profile->GetPrefs();
  if (!IsUserSignedIn(profile)) {
    // Signed-out users can never be eligible for Gemini itself, so only the
    // enterprise policies and the "all users" tier apply to them.
    return gemini::GeminiAllowedByPolicy(prefs) && kShowCuesToAllUsers.Get();
  }
  if (!IsUserEligibleForGemini(profile)) {
    return false;
  }
  if (kShowCuesToSignedInUsers.Get() || kShowCuesToAllUsers.Get()) {
    return true;
  }
  return gemini::DidUserConsentToGemini(prefs) &&
         kShowCuesToConsentedUsers.Get();
}

ContextualCueingCapTrackerService*
ContextualCueingTabHelper::GetCapTrackerService() const {
  if (!web_state_) {
    return nullptr;
  }
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  if (!profile) {
    return nullptr;
  }
  return ContextualCueingCapTrackerServiceFactory::GetForProfile(profile);
}

feature_engagement::Tracker*
ContextualCueingTabHelper::GetFeatureEngagementTracker() const {
  if (!web_state_) {
    return nullptr;
  }
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  if (!profile) {
    return nullptr;
  }
  return feature_engagement::TrackerFactory::GetForProfile(profile);
}

#pragma mark - GeminiService::Observer

void ContextualCueingTabHelper::OnGeminiEligibilityChanged() {
  OnSuggestionsPreferenceChanged();
}

#pragma mark - signin::IdentityManager::Observer

void ContextualCueingTabHelper::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  OnSuggestionsPreferenceChanged();
}

void ContextualCueingTabHelper::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  identity_manager_observation_.Reset();
}

#pragma mark - syncer::SyncServiceObserver

void ContextualCueingTabHelper::OnStateChanged(syncer::SyncService* sync) {
  bool history_sync_enabled =
      sync && sync->GetUserSettings()->GetSelectedTypes().Has(
                  syncer::UserSelectableType::kHistory);
  if (history_sync_enabled == is_history_sync_enabled_) {
    return;
  }
  is_history_sync_enabled_ = history_sync_enabled;
  OnSuggestionsPreferenceChanged();
}

void ContextualCueingTabHelper::OnSyncShutdown(syncer::SyncService* sync) {
  sync_service_observation_.Reset();
}

#pragma mark - Private

bool ContextualCueingTabHelper::IsGeminiSuggestionsSettingEnabled() const {
  if (!web_state_) {
    return false;
  }
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  if (!profile || !profile->GetPrefs()) {
    return false;
  }
  return profile->GetPrefs()->GetBoolean(prefs::kIOSGeminiSuggestionsSetting);
}

void ContextualCueingTabHelper::OnSuggestionsPreferenceChanged() {
  if (!web_state_) {
    return;
  }
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  if (!profile) {
    return;
  }

  bool is_eligible =
      IsGeminiSuggestionsSettingEnabled() &&
      ChromeSuggestionsAllowedByPolicy(profile->GetPrefs()) &&
      (IsIgnoreContextualCueingThresholdsEnabled() ||
       (IsUserEligibleForContextualCues(profile) &&
        (!IsUserSignedIn(profile) || IsHistorySyncEnabled(profile))));
  if (!is_eligible) {
    // As on navigation, `CancelClassification()` tears down the cue's infobar
    // or chip, so no click can follow for it. Ending its presentation also
    // keeps a later click from being logged after the user opted out.
    shown_cue_snapshot_.reset();
    shown_cue_metrics_state_.reset();
    settings_sheet_metrics_state_.reset();
    settings_sheet_snapshot_.reset();
    CancelClassification();
    categories_.reset();
    page_classification_result_.reset();
    return;
  }

  MaybeWarmUpOnDeviceClassifier();
}

void ContextualCueingTabHelper::MaybeWarmUpOnDeviceClassifier() {
  if (!web_state_ ||
      !IsGeminiContextualSuggestionsCuesOnDeviceClassifierEnabled()) {
    return;
  }

  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  if (!profile || profile->IsOffTheRecord() ||
      InProcessCategoryClassificationServiceFactory::GetForProfileIfExists(
          profile) ||
      !IsGeminiSuggestionsSettingEnabled() ||
      !ChromeSuggestionsAllowedByPolicy(profile->GetPrefs())) {
    return;
  }

  if (!IsIgnoreContextualCueingThresholdsEnabled()) {
    if (GetPageClassificationMode() == PageClassificationMode::kVerticalsOnly ||
        !IsUserEligibleForContextualCues(profile) ||
        (IsUserSignedIn(profile) && !IsHistorySyncEnabled(profile))) {
      return;
    }
  }

  InProcessCategoryClassificationServiceFactory::GetForProfile(profile);
}

void ContextualCueingTabHelper::DismissFeatureEngagementPromo() {
  fet_dismiss_runner_.RunAndReset();
}

// TODO(crbug.com/563212558): Until the omnibox chip renders the cue itself,
// SHOWN is logged when the infobar or chip is requested rather than rendered.
void ContextualCueingTabHelper::LogCueShownToPrivateInsights() {
  if (!web_state_ || !cue_.has_value()) {
    return;
  }
  shown_cue_snapshot_ =
      std::make_unique<ContextualCueSnapshot>(CreateContextualCueSnapshot(
          web_state_, *cue_, cue_request_background_tabs_));
  LogToPrivateInsights(web_state_, ContextualCueLogEvent::SHOWN,
                       *shown_cue_snapshot_);
}

void ContextualCueingTabHelper::LogCueClickedToPrivateInsights() {
  ConsumeSnapshotAndLogToPrivateInsights(web_state_, shown_cue_snapshot_,
                                         ContextualCueLogEvent::CLICKED);
}

void ContextualCueingTabHelper::LogCueDismissedToPrivateInsights() {
  ConsumeSnapshotAndLogToPrivateInsights(web_state_, shown_cue_snapshot_,
                                         ContextualCueLogEvent::DISMISSED);
}

void ContextualCueingTabHelper::RecordCapTrackerDismissal(
    const ShownCueMetricsState& state) {
  if (state.form_factor != CueFormFactor::kAnchoredMessage) {
    return;
  }
  ContextualCueingCapTrackerService* cap_service = GetCapTrackerService();
  if (cap_service && web_state_) {
    cap_service->RecordCueDismissed(web_state_->GetLastCommittedURL(),
                                    state.category);
  }
}

void ContextualCueingTabHelper::EndCuePresentation() {
  // Preserve `shown_cue_metrics_state_` and `shown_cue_snapshot_` after
  // `InvalidateCue()` has already reset `cue_` so programmatic UI teardown
  // cannot drop metrics state for an in-flight click. Otherwise clear both so
  // a later click or dismissal (e.g. after a passive timeout or opening the
  // settings sheet) is not attributed to this presentation.
  if (cue_.has_value()) {
    shown_cue_metrics_state_.reset();
    shown_cue_snapshot_.reset();
  }
  DismissFeatureEngagementPromo();
}

bool ContextualCueingTabHelper::CanRecordUkm(ukm::SourceId source_id) const {
  if (source_id == ukm::kInvalidSourceId || !web_state_) {
    return false;
  }
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState());
  if (!profile || profile->IsOffTheRecord()) {
    return false;
  }
  return IsUserSignedIn(profile) && IsHistorySyncEnabled(profile);
}

void ContextualCueingTabHelper::OnCueShownForUkm(ukm::SourceId source_id) {
  // `ContextualCueing.CueShown` is singular; emit at most one `kSuccess` per
  // committed UKM source ID (even across same-document navigations).
  if (source_id == ukm_success_source_id_ || !CanRecordUkm(source_id)) {
    return;
  }
  ukm_success_source_id_ = source_id;
  std::string_view cuj =
      cue_.has_value() ? cue_->suggested_cuj() : std::string_view();
  if (cuj.empty()) {
    cuj = kDefaultSuggestedCuj;
  }
  ukm::builders::ContextualCueing_CueShown builder(source_id);
  builder
      .SetProactiveCueDecision(
          static_cast<int64_t>(ContextualCueingDecision::kSuccess))
      .SetSuggestedCujCategory(base::HashMetricName(cuj));
  // Measure from navigation commit timestamp to match desktop
  // `ContextualCueingController::ShowCue()` and `ukm.xml`.
  // `CanRecordUkm(source_id)` above already guarantees `web_state_` is
  // non-null.
  if (web::NavigationManager* navigation_manager =
          web_state_->GetNavigationManager()) {
    if (web::NavigationItem* item =
            navigation_manager->GetLastCommittedItem()) {
      const base::Time commit_time = item->GetTimestamp();
      if (!commit_time.is_null()) {
        builder.SetProactiveCueLatencyAfterPageLoad(std::max<int64_t>(
            0, (base::Time::Now() - commit_time).InMilliseconds()));
      }
    }
  }
  builder.Record(ukm::UkmRecorder::Get());
}

void ContextualCueingTabHelper::RecordDecision(
    ContextualCueingDecision decision,
    ukm::SourceId source_id) {
  RecordContextualCueingDecision(decision);
  // `ContextualCueing.CueShown` is singular; do not overwrite `kSuccess` if a
  // later non-`kSuccess` decision fires on the same committed UKM source ID
  // (e.g. after a same-document navigation).
  if (decision == ContextualCueingDecision::kSuccess ||
      source_id == ukm_success_source_id_ || !CanRecordUkm(source_id)) {
    return;
  }
  ukm::builders::ContextualCueing_CueShown(source_id)
      .SetProactiveCueDecision(static_cast<int64_t>(decision))
      .Record(ukm::UkmRecorder::Get());
}

void ContextualCueingTabHelper::RecordDecision(
    ContextualCueingDecision decision) {
  const ukm::SourceId source_id =
      web_state_ ? ukm::GetSourceIdForWebStateDocument(web_state_)
                 : ukm::kInvalidSourceId;
  RecordDecision(decision, source_id);
}

void ContextualCueingTabHelper::RecordCueInteractionMetrics(
    ContextualCueingInteraction interaction,
    const ShownCueMetricsState& state) {
  RecordContextualCueInteraction(interaction, state.form_factor,
                                 state.category);
  if (!CanRecordUkm(state.source_id)) {
    return;
  }
  const int64_t shown_duration_ms =
      state.shown_time.is_null()
          ? 0
          : std::max<int64_t>(
                0,
                (base::TimeTicks::Now() - state.shown_time).InMilliseconds());
  ukm::builders::ContextualCueing_CueInteraction(state.source_id)
      .SetProactiveCueInteraction(static_cast<int64_t>(interaction))
      .SetProactiveCueShownDurationMs(
          ukm::GetExponentialBucketMinForUserTiming(shown_duration_ms))
      .Record(ukm::UkmRecorder::Get());
}

void ContextualCueingTabHelper::RecordTerminalCueInteraction(
    ContextualCueingInteraction interaction) {
  if (!shown_cue_metrics_state_.has_value()) {
    return;
  }
  ShownCueMetricsState state =
      *std::exchange(shown_cue_metrics_state_, std::nullopt);
  RecordCueInteractionMetrics(interaction, state);
}

void ContextualCueingTabHelper::RecordSettingsSheetInteraction(
    ContextualCueingInteraction interaction) {
  if (!settings_sheet_metrics_state_.has_value()) {
    settings_sheet_snapshot_.reset();
    return;
  }
  ShownCueMetricsState state =
      *std::exchange(settings_sheet_metrics_state_, std::nullopt);
  RecordCueInteractionMetrics(interaction, state);
  ConsumeSnapshotAndLogToPrivateInsights(
      web_state_, settings_sheet_snapshot_,
      PrivateInsightsEventTypeForInteraction(interaction));
}

}  // namespace contextual_cueing
