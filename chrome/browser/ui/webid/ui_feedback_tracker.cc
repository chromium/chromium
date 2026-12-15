// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webid/ui_feedback_tracker.h"

#include <algorithm>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/metrics/histogram_functions.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service.h"
#include "chrome/browser/optimization_guide/optimization_guide_keyed_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/segmentation_platform/segmentation_platform_service_factory.h"
#include "chrome/browser/ui/hats/hats_service.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/browser/ui/hats/survey_config.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/webid/proto/fedcm_clickthrough_rate_metadata.pb.h"
#include "components/autofill/core/browser/studies/hats_surveys_util.h"
#include "components/segmentation_platform/public/constants.h"
#include "components/segmentation_platform/public/features.h"
#include "components/segmentation_platform/public/result.h"
#include "components/segmentation_platform/public/segmentation_platform_service.h"
#include "content/public/browser/web_contents.h"
#include "net/base/registry_controlled_domains/registry_controlled_domain.h"

namespace webid {

namespace {

// Estimates the likely `LoginState` for a given list of accounts for HaT
// surveys where the user dismisses the offer without selecting an account.
// Returns `kSignIn` if any account is for signing in, otherwise `kSignUp`
// (including if there are no available accounts).
content::IdentityRequestAccount::LoginState EstimateLoginStateForHats(
    const std::vector<scoped_refptr<content::IdentityRequestAccount>>&
        accounts) {
  return std::ranges::any_of(
             accounts,
             [](const auto& account) {
               return account->idp_claimed_login_state.value_or(
                          account->browser_trusted_login_state) ==
                      content::IdentityRequestAccount::LoginState::kSignIn;
             })
             ? content::IdentityRequestAccount::LoginState::kSignIn
             : content::IdentityRequestAccount::LoginState::kSignUp;
}

// Triggers HaT survey about the personalization experience with FedCM. Only
// shows the survey when the user did not close or switch the tab and the user
// is eligible according to the HaTS guidelines.
void MaybeTriggerPersonalizationAndTrustHatsSurvey(
    content::WebContents* web_contents,
    const std::string& trigger,
    blink::mojom::RpMode rp_mode,
    content::IdentityRequestAccount::LoginState login_state,
    size_t num_accounts_shown) {
  if (!web_contents) {
    return;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  HatsService* hats_service =
      HatsServiceFactory::GetForProfile(profile, /*create_if_necessary=*/true);
  if (!hats_service) {
    return;
  }

  // Prevent identification of the user or visited website by recording
  // (potentially unique) high account counts as "5+".
  constexpr int kMaxRecordedAccountsCount = 5;
  SurveyStringData survey_data{
      {"FedCM UI mode",
       rp_mode == blink::mojom::RpMode::kActive ? "active" : "passive"},
      {"FedCM interaction type",
       login_state == content::IdentityRequestAccount::LoginState::kSignIn
           ? "sign-in"
           : "sign-up"},
      {"Number of accounts shown",
       autofill::FormatCountForHats(num_accounts_shown,
                                    kMaxRecordedAccountsCount)},
      {"Origin of the website (eTLD+1)",
       net::registry_controlled_domains::GetDomainAndRegistry(
           web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin(),
           net::registry_controlled_domains::INCLUDE_PRIVATE_REGISTRIES)},
  };
  // Launch survey with delay of 0ms in order to avoid running it
  // synchronously which might disrupt tear-down on dismissal surveys.
  hats_service->LaunchDelayedSurveyForWebContents(
      trigger, web_contents,
      /*timeout_ms=*/0,
      /*product_specific_bits_data=*/{},
      /*product_specific_string_data=*/std::move(survey_data));
}

}  // namespace

UiFeedbackTracker::UiFeedbackTracker(
    content::WebContents* rp_web_contents,
    segmentation_platform::SegmentationPlatformService* service,
    optimization_guide::OptimizationGuideDecider* decider)
    : content::WebContentsObserver(rp_web_contents),
      segmentation_platform_service_(service),
      optimization_guide_decider_(decider) {
  CHECK(web_contents());
  Profile* profile = Profile::FromBrowserContext(
      web_contents()->GetPrimaryMainFrame()->GetBrowserContext());

  if (!base::FeatureList::IsEnabled(
          segmentation_platform::features::kSegmentationPlatformFedCmUser)) {
    passive_dialog_volume_ = PassiveDialogVolume::kDefault;
    return;
  }
  if (profile->IsOffTheRecord()) {
    passive_dialog_volume_ = PassiveDialogVolume::kDefault;
    return;
  }

  if (!segmentation_platform_service_) {
    segmentation_platform_service_ = segmentation_platform::
        SegmentationPlatformServiceFactory::GetForProfile(profile);
  }

  if (!optimization_guide_decider_) {
    optimization_guide_decider_ =
        OptimizationGuideKeyedServiceFactory::GetForProfile(profile);
  }
  if (optimization_guide_decider_) {
    optimization_guide_decider_->RegisterOptimizationTypes(
        {optimization_guide::proto::OptimizationType::FEDCM_CLICKTHROUGH_RATE});
  }

  if (segmentation_platform_service_) {
    RequestUiVolumeRecommendation();
  } else {
    passive_dialog_volume_ = PassiveDialogVolume::kDefault;
  }
}

UiFeedbackTracker::~UiFeedbackTracker() = default;

void UiFeedbackTracker::GetPassiveDialogVolume(
    GetPassiveDialogVolumeCallback cb) {
  if (passive_dialog_volume_.has_value()) {
    std::move(cb).Run(*passive_dialog_volume_);
    return;
  }
  CHECK(!passive_dialog_volume_callback_);
  passive_dialog_volume_callback_ = std::move(cb);
}

UiFeedbackTracker::PassiveDialogVolume
UiFeedbackTracker::GetPassiveDialogVolume() const {
  return passive_dialog_volume_.value_or(PassiveDialogVolume::kDefault);
}

void UiFeedbackTracker::OnLoadingShown() {
  // Because the loading dialog is not interactable, we do not count it for
  // `did_show_ui_`, as it is not useful for IDPs in calculating a
  // click-through rate.
  did_show_loading_ui_ = true;
}

void UiFeedbackTracker::OnVerifyingDialogStarted(bool is_auto_reauthn) {
  is_auto_reauthn_ = is_auto_reauthn;
}

void UiFeedbackTracker::OnAccountsShown(
    const std::vector<scoped_refptr<content::IdentityRequestAccount>>& accounts,
    bool account_already_selected,
    bool can_show_ui) {
  if (!account_already_selected) {
    // `OnAccountSelected()` may be called synchronously from `Show()`, e.g.
    // after the IdP login pop-up. Only set this estimate if
    // `OnAccountSelected()`, which sets the login state to a more accurate
    // value, was not yet executed.
    chooser_survey_data_ = {
        .login_state = EstimateLoginStateForHats(accounts),
        .num_accounts_shown = accounts.size(),
    };
  } else if (chooser_survey_data_) {
    chooser_survey_data_->num_accounts_shown = accounts.size();
  }
  OnUiInvoked(can_show_ui);
}

void UiFeedbackTracker::OnUiInvoked(bool can_show_ui) {
  did_invoke_show_ui_ = true;
  did_show_ui_ |= can_show_ui;
}

void UiFeedbackTracker::OnModalDialogShown() {
  did_invoke_show_ui_ = true;
  did_show_ui_ = true;
}

void UiFeedbackTracker::OnCanShowUiBecameTrue() {
  if (did_invoke_show_ui_) {
    did_show_ui_ = true;
  }
}

void UiFeedbackTracker::OnAccountSelected(
    content::IdentityRequestAccount::LoginState login_state) {
  if (chooser_survey_data_) {
    chooser_survey_data_->login_state = login_state;
  } else {
    chooser_survey_data_ = {.login_state = login_state};
  }
  CollectTrainingData(UserAction::kSuccess);
}

void UiFeedbackTracker::OnDismissed(DismissReason dismiss_reason,
                                    bool is_account_selection) {
  if (did_show_ui_) {
    // With `kFedCmIdpLinks` enabled in passive mode, `kTapScrim` occurs on
    // Android after switching to the active mode sheet, where tapping the scrim
    // explicitly closes the dialog like `kSwipe` or desktop's Cancel button.
    if (dismiss_reason == DismissReason::kCloseButton ||
        dismiss_reason == DismissReason::kSwipe ||
        (dismiss_reason == DismissReason::kTapScrim &&
         rp_mode_ == blink::mojom::RpMode::kPassive &&
         base::FeatureList::IsEnabled(features::kFedCmIdpLinks))) {
      CollectTrainingData(UserAction::kClosed);
      if (is_account_selection && chooser_survey_data_) {
        // Only trigger if the user dismissed the account selection dialog
        // without selecting an account (excludes error/failure dialogs and
        // post-selection cancellation in active mode).
        MaybeTriggerPersonalizationAndTrustHatsSurvey(
            web_contents(),
            kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmDismissed,
            rp_mode_, chooser_survey_data_->login_state,
            chooser_survey_data_->num_accounts_shown);
      }
    } else {
      CollectTrainingData(UserAction::kIgnored);
    }
  }

  chooser_survey_data_.reset();
  is_auto_reauthn_ = false;
}

void UiFeedbackTracker::OnFedCmFederatedLogin(bool success) {
  if (success) {
    // Only trigger surveys if login succeeded and UI was displayed to the user
    // (excluding headless/silent flows).
    if (is_auto_reauthn_ && (did_show_ui_ || did_show_loading_ui_)) {
      // Trigger the auto-reauthn survey when the flow completed automatically
      // after presenting the verifying UI or active-mode loading UI.
      MaybeTriggerPersonalizationAndTrustHatsSurvey(
          web_contents(),
          kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmAutoReauthn,
          rp_mode_, content::IdentityRequestAccount::LoginState::kSignIn,
          /*num_accounts_shown=*/1);
    } else if (did_show_ui_ && chooser_survey_data_) {
      // Trigger the explicit acceptance survey only if an account was
      // explicitly selected in the account selection dialog. If the dialog was
      // closed before completion, `chooser_survey_data_` was reset in
      // `OnDismissed()`.
      MaybeTriggerPersonalizationAndTrustHatsSurvey(
          web_contents(),
          kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmAccepted,
          rp_mode_, chooser_survey_data_->login_state,
          chooser_survey_data_->num_accounts_shown);
    }
  }

  // Clear transient flow state once the login event has been handled.
  chooser_survey_data_.reset();
  is_auto_reauthn_ = false;
}

void UiFeedbackTracker::RequestUiVolumeRecommendation() {
  CHECK(segmentation_platform_service_);

  segmentation_platform::PredictionOptions prediction_options;
  prediction_options.on_demand_execution = true;
  scoped_refptr<segmentation_platform::InputContext> input_context =
      base::MakeRefCounted<segmentation_platform::InputContext>();
  FedCmClickthroughRateMetadata metadata = GetFedCmClickthroughRateMetadata();
  input_context->metadata_args.emplace(
      segmentation_platform::kFedCmHost,
      segmentation_platform::processing::ProcessedValue(
          web_contents()->GetLastCommittedURL().GetHost()));
  input_context->metadata_args.emplace(
      segmentation_platform::kFedCmUrl,
      segmentation_platform::processing::ProcessedValue(
          web_contents()->GetLastCommittedURL()));
  input_context->metadata_args.emplace(
      segmentation_platform::kFedCmPerPageLoadClickthroughRate,
      segmentation_platform::processing::ProcessedValue(
          metadata.per_page_load_clickthrough_rate()));
  input_context->metadata_args.emplace(
      segmentation_platform::kFedCmPerClientClickthroughRate,
      segmentation_platform::processing::ProcessedValue(
          metadata.per_client_clickthrough_rate()));
  input_context->metadata_args.emplace(
      segmentation_platform::kFedCmPerImpressionClickthroughRate,
      segmentation_platform::processing::ProcessedValue(
          metadata.per_impression_clickthrough_rate()));
  input_context->metadata_args.emplace(
      segmentation_platform::kFedCmLikelyToSignin,
      segmentation_platform::processing::ProcessedValue(
          metadata.likely_to_signin()));
  input_context->metadata_args.emplace(
      segmentation_platform::kFedCmLikelyInsufficientData,
      segmentation_platform::processing::ProcessedValue(
          metadata.likely_insufficient_data()));
  segmentation_platform_service_->GetClassificationResult(
      segmentation_platform::kFedCmUserKey, prediction_options, input_context,
      base::BindOnce(
          &UiFeedbackTracker::OnRequestUiVolumeRecommendationResultReceived,
          weak_ptr_factory_.GetWeakPtr()));
}

void UiFeedbackTracker::OnRequestUiVolumeRecommendationResultReceived(
    const segmentation_platform::ClassificationResult&
        ui_volume_recommendation) {
  training_request_id_ = ui_volume_recommendation.request_id;

  // Default to showing loud UI if the prediction fails for any reason.
  if (ui_volume_recommendation.status !=
          segmentation_platform::PredictionStatus::kSucceeded ||
      ui_volume_recommendation.ordered_labels.empty() ||
      ui_volume_recommendation.ordered_labels[0] == "FedCmUserLoud") {
    passive_dialog_volume_ = PassiveDialogVolume::kDefault;
  } else {
    passive_dialog_volume_ = PassiveDialogVolume::kAmbient;
  }

  if (passive_dialog_volume_callback_) {
    std::move(passive_dialog_volume_callback_).Run(*passive_dialog_volume_);
  }
}

void UiFeedbackTracker::CollectTrainingData(UserAction user_action) {
  if (!training_request_id_.has_value() || !segmentation_platform_service_) {
    return;
  }

  ukm::SourceId source_id =
      (web_contents() && web_contents()->GetPrimaryMainFrame())
          ? web_contents()->GetPrimaryMainFrame()->GetPageUkmSourceId()
          : ukm::kInvalidSourceId;

  segmentation_platform::TrainingLabels training_labels;
  base::UmaHistogramEnumeration("Blink.FedCm.SegmentationPlatform.UserAction",
                                user_action);
  training_labels.output_metric =
      std::make_pair("Blink.FedCm.SegmentationPlatform.UserAction",
                     static_cast<base::HistogramBase::Sample32>(user_action));

  segmentation_platform_service_->CollectTrainingData(
      segmentation_platform::proto::SegmentId::
          OPTIMIZATION_TARGET_SEGMENTATION_FEDCM_USER,
      *training_request_id_, source_id, training_labels, base::DoNothing());
  training_request_id_ = std::nullopt;
  segmentation_platform_service_ = nullptr;
}

FedCmClickthroughRateMetadata
UiFeedbackTracker::GetFedCmClickthroughRateMetadata() {
  if (!optimization_guide_decider_) {
    return FedCmClickthroughRateMetadata();
  }

  optimization_guide::OptimizationMetadata opt_guide_metadata;
  auto opt_guide_has_hint = optimization_guide_decider_->CanApplyOptimization(
      web_contents()->GetPrimaryMainFrame()->GetLastCommittedURL(),
      optimization_guide::proto::OptimizationType::FEDCM_CLICKTHROUGH_RATE,
      &opt_guide_metadata);
  if (opt_guide_has_hint !=
          optimization_guide::OptimizationGuideDecision::kTrue ||
      !opt_guide_metadata.any_metadata().has_value()) {
    return FedCmClickthroughRateMetadata();
  }

  std::optional<FedCmClickthroughRateMetadata> parsed_metadata =
      optimization_guide::ParsedAnyMetadata<FedCmClickthroughRateMetadata>(
          opt_guide_metadata.any_metadata().value());
  if (!parsed_metadata.has_value()) {
    return FedCmClickthroughRateMetadata();
  }
  return parsed_metadata.value();
}

}  // namespace webid
