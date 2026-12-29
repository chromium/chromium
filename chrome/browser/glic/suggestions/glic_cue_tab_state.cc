// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/suggestions/glic_cue_tab_state.h"

#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/contextual_cueing/cueing_log.h"
#include "chrome/browser/contextual_cueing/features.h"
#include "chrome/browser/contextual_cueing/prefs.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names_internal.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/suggestions/glic_cue_target.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/page_content_annotations/page_content_annotations_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "components/optimization_guide/core/feature_registry/feature_keys.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"

namespace glic {
namespace {

GURL UrlWithoutQueryAndRef(const GURL& url) {
  GURL::Replacements replacements;
  replacements.ClearQuery();
  replacements.ClearRef();
  return url.ReplaceComponents(replacements);
}

}  // namespace

DEFINE_USER_DATA(GlicCueTabState);

GlicCueTabState::GlicCueTabState(tabs::TabInterface& tab)
    : content::WebContentsObserver(tab.GetContents()),
      profile_(CHECK_DEREF(
          Profile::FromBrowserContext(tab.GetContents()->GetBrowserContext()))),
      scoped_unowned_user_data_(tab.GetUnownedUserDataHost(), *this) {
  content::WebContents* web_contents = tab.GetContents();
  optimization_guide_keyed_service_ =
      OptimizationGuideKeyedServiceFactory::GetForProfile(&profile_.get());
  annotation_service_ =
      PageContentAnnotationsServiceFactory::GetForProfile(&profile_.get());
  sync_service_ = SyncServiceFactory::GetForProfile(&profile_.get());
  if (sync_service_) {
    sync_service_observation_.Observe(sync_service_);
  }
  base::RepeatingClosure update_callback =
      base::BindRepeating(&GlicCueTabState::UpdateCategoryClassifierObservation,
                          base::Unretained(this));
  if (GlicKeyedService* glic_service = GlicKeyedService::Get(&profile_.get())) {
    glic_enabling_ = &glic_service->enabling();
    glic_allowed_changed_subscription_ =
        glic_enabling_->RegisterAllowedChanged(update_callback);
  }
  if (PrefService* prefs = profile_->GetPrefs()) {
    pref_change_registrar_.Init(prefs);
    pref_change_registrar_.Add(prefs::kGlicPinnedToTabstrip, update_callback);
    pref_change_registrar_.Add(prefs::kGlicLastInvokedTime, update_callback);
    pref_change_registrar_.Add(
        optimization_guide::prefs::kChromeSuggestionsSettings, update_callback);
    pref_change_registrar_.Add(
        optimization_guide::prefs::GetSettingEnabledPrefName(
            optimization_guide::UserVisibleFeatureKey::kContextualCueing),
        update_callback);
  }
  UpdateCategoryClassifierObservation();
  last_committed_url_ = web_contents->GetLastCommittedURL();
}

// static
GlicCueTabState* GlicCueTabState::From(tabs::TabInterface* tab) {
  return Get(tab->GetUnownedUserDataHost());
}

GlicCueTabState::~GlicCueTabState() {
  CancelPendingCheck();
  if (is_observing_category_classifier_ && annotation_service_) {
    annotation_service_->RemoveObserver(
        page_content_annotations::AnnotationType::kCategoryClassifier, this);
  }
}

void GlicCueTabState::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->IsInPrimaryMainFrame() ||
      !navigation_handle->HasCommitted()) {
    return;
  }

  if (!navigation_handle->IsSameDocument()) {
    last_committed_url_ = navigation_handle->GetURL();
    cached_result_ = std::nullopt;
    CancelPendingCheck();
  }

  // Re-evaluate on both cross-document and same-document navigations so
  // active-user backoff expiry re-enables observation without a timer.
  UpdateCategoryClassifierObservation();
}

void GlicCueTabState::OnPageContentAnnotated(
    const page_content_annotations::HistoryVisit& visit,
    const page_content_annotations::PageContentAnnotationsResult& result) {
  if (UrlWithoutQueryAndRef(visit.url) !=
      UrlWithoutQueryAndRef(last_committed_url_)) {
    CUEING_LOG(base::StringPrintf(
        "GlicCueTabState::OnPageContentAnnotated URL mismatch: %s vs %s",
        visit.url.spec(), last_committed_url_.spec()));
    return;
  }

  CUEING_LOG(base::StringPrintf(
      "GlicCueTabState::OnPageContentAnnotated received annotation for %s",
      visit.url.spec()));
  cached_result_ = result;
  ResolvePendingCheck();
}

void GlicCueTabState::OnStateChanged(syncer::SyncService* sync) {
  UpdateCategoryClassifierObservation();
}

void GlicCueTabState::OnSyncShutdown(syncer::SyncService* sync) {
  sync_service_observation_.Reset();
  sync_service_ = nullptr;
  UpdateCategoryClassifierObservation();
}

void GlicCueTabState::SetAnnotationServiceForTesting(
    page_content_annotations::PageContentAnnotationsService* service) {
  if (is_observing_category_classifier_ && annotation_service_) {
    annotation_service_->RemoveObserver(
        page_content_annotations::AnnotationType::kCategoryClassifier, this);
    is_observing_category_classifier_ = false;
  }
  annotation_service_ = service;
  UpdateCategoryClassifierObservation();
}

void GlicCueTabState::UpdateCategoryClassifierObservation() {
  if (!annotation_service_) {
    return;
  }
  const bool should_observe = ShouldObserveCategoryClassifier();
  if (should_observe == is_observing_category_classifier_) {
    return;
  }
  is_observing_category_classifier_ = should_observe;
  if (should_observe) {
    annotation_service_->AddObserver(
        page_content_annotations::AnnotationType::kCategoryClassifier, this);
  } else {
    annotation_service_->RemoveObserver(
        page_content_annotations::AnnotationType::kCategoryClassifier, this);
    cached_result_ = std::nullopt;
    CancelPendingCheck();
  }
}

bool GlicCueTabState::ShouldObserveCategoryClassifier() const {
  if (!glic_enabling_) {
    return false;
  }
  PrefService* prefs = profile_->GetPrefs();
  if (!prefs) {
    return false;
  }
  // Checked here rather than in GlicCueTarget::IsEligible() so
  // ContextualCueingController keeps attributing user opt-out and enterprise
  // policy rejections separately from kTargetFeatureNotEligible.
  const auto opt_in_state = static_cast<
      optimization_guide::prefs::FeatureOptInState>(
      prefs->GetInteger(optimization_guide::prefs::GetSettingEnabledPrefName(
          optimization_guide::UserVisibleFeatureKey::kContextualCueing)));
  if (opt_in_state == optimization_guide::prefs::FeatureOptInState::kDisabled) {
    return false;
  }
  if (prefs->GetInteger(
          optimization_guide::prefs::kChromeSuggestionsSettings) ==
      static_cast<int>(
          contextual_cueing::ChromeSuggestionsSettingsValue::kDisabled)) {
    return false;
  }
  return GlicCueTarget::IsProfileEligible(&profile_.get(), sync_service_,
                                          *glic_enabling_);
}

void GlicCueTabState::CheckEligibility(
    contextual_cueing::CueIntrusiveness intrusiveness,
    contextual_cueing::CueTarget::EligibilityCallback callback,
    GlicCueTarget* target) {
  // Re-evaluate so active-user backoff expiry re-enables observation without a
  // timer.
  UpdateCategoryClassifierObservation();
  if (!annotation_service_ || !is_observing_category_classifier_) {
    CUEING_LOG(
        "GlicCueTabState::CheckEligibility failed: No annotation service or "
        "not observing category classifier.");
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(callback),
                       contextual_cueing::CueTarget::EligibilityCheckResult{
                           .eligible = false}));
    return;
  }

  if (cached_result_.has_value()) {
    PostEligibilityResult(std::move(callback), target,
                          "CheckEligibility using cached result");
    return;
  }

  CUEING_LOG("GlicCueTabState::CheckEligibility waiting for annotation.");
  CancelPendingCheck();

  pending_check_ = PendingCheck{
      .intrusiveness = intrusiveness,
      .callback = std::move(callback),
      .target = target->GetWeakPtr(),
  };
  annotation_timeout_timer_.Start(FROM_HERE,
                                  contextual_cueing::kAnnotationTimeout.Get(),
                                  this, &GlicCueTabState::OnAnnotationTimeout);
}

void GlicCueTabState::CancelPendingCheck() {
  if (pending_check_.has_value()) {
    CUEING_LOG(
        "GlicCueTabState::CancelPendingCheck: cancelling pending check.");
    annotation_timeout_timer_.Stop();
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(pending_check_->callback),
                       contextual_cueing::CueTarget::EligibilityCheckResult{
                           .eligible = false}));
    pending_check_.reset();
  }
}

void GlicCueTabState::ResolvePendingCheck() {
  if (!pending_check_.has_value() || !cached_result_.has_value()) {
    CUEING_LOG(
        "GlicCueTabState::ResolvePendingCheck: no pending check or "
        "cached result.");
    return;
  }

  annotation_timeout_timer_.Stop();
  contextual_cueing::CueTarget::EligibilityCallback callback =
      std::move(pending_check_->callback);
  base::WeakPtr<GlicCueTarget> target = pending_check_->target;
  pending_check_.reset();

  PostEligibilityResult(std::move(callback), target.get(),
                        "ResolvePendingCheck resolved pending check");
}

void GlicCueTabState::PostEligibilityResult(
    contextual_cueing::CueTarget::EligibilityCallback callback,
    GlicCueTarget* target,
    const char* source) {
  std::vector<contextual_cueing::UcbTargetKey> matched_keys =
      target ? target->GetMatchedUcbTargetKeys(*cached_result_, web_contents())
             : std::vector<contextual_cueing::UcbTargetKey>();
  const bool eligible = !matched_keys.empty();
  const bool include_active_tab_script_tools =
      eligible && target && target->ShouldIncludeActiveTabScriptTools();
  const bool supports_personal_context =
      eligible && target && target->SupportsPersonalContext();
  CUEING_LOG(base::StringPrintf(
      "GlicCueTabState::%s: eligible=%d, include_active_tab_script_tools=%d, "
      "supports_personal_context=%d",
      source, eligible, include_active_tab_script_tools,
      supports_personal_context));

  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          std::move(callback),
          contextual_cueing::CueTarget::EligibilityCheckResult{
              .eligible = eligible,
              .ucb_keys = std::move(matched_keys),
              .include_active_tab_script_tools =
                  include_active_tab_script_tools,
              .supports_personal_context = supports_personal_context}));
}

void GlicCueTabState::OnAnnotationTimeout() {
  CUEING_LOG("GlicCueTabState::OnAnnotationTimeout: annotation timed out.");
  CancelPendingCheck();
}

}  // namespace glic
