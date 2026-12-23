// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/hats/survey_config.h"

#include <optional>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/features.h"
#include "base/strings/string_util.h"
#include "chrome/browser/metrics/variations/google_groups_manager_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "components/autofill/core/common/autofill_features.h"
#include "components/lens/lens_features.h"
#include "components/omnibox/common/omnibox_feature_configs.h"
#include "components/page_info/core/features.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/permissions/features.h"
#include "components/permissions/permission_hats_trigger_helper.h"
#include "components/privacy_sandbox/privacy_sandbox_features.h"
#include "components/safe_browsing/core/common/features.h"
#include "components/safe_browsing/core/common/safebrowsing_constants.h"
#include "components/signin/public/base/signin_switches.h"
#include "components/variations/service/google_groups_manager.h"
#include "extensions/common/extension_features.h"
#include "media/base/media_switches.h"
#include "ui/accessibility/accessibility_features.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/contextual_cueing/features.h"  // nogncheck
#include "chrome/browser/download/download_warning_desktop_hats_utils.h"
#include "chrome/browser/metrics/critical_user_journeys/critical_user_journey.h"
#include "chrome/browser/metrics/critical_user_journeys/features.h"
#include "components/performance_manager/public/features.h"  // nogncheck
#include "components/permissions/constants.h"                // nogncheck
#else
#include "chrome/browser/flags/android/chrome_feature_list.h"
#endif  // #if !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(ENABLE_COMPOSE)
#include "components/compose/core/browser/compose_features.h"
#endif  // #if !BUILDFLAG(ENABLE_COMPOSE)

#if BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
#include "pdf/pdf_features.h"  // nogncheck
#endif                         // BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)

namespace {

constexpr char kHatsHistogramPrefix[] = "Feedback.HappinessTrackingSurvey.";
constexpr char kHatsSurveyProbability[] = "probability";
constexpr char kHatsSurveyEnSiteID[] = "en_site_id";
constexpr char kHatsSurveyHistogramName[] = "hats_histogram_name";
constexpr char kHatsSurveyUkmId[] = "hats_survey_ukm_id";

// Survey configs must always be hardcoded here, so that they require review
// from HaTS owners. Do not move this method out of the anonymous namespace or
// change its signature to work around this.
std::vector<hats::SurveyConfig> GetAllSurveyConfigs() {
  std::vector<hats::SurveyConfig> survey_configs;

  // Always add the default survey.
  hats::SurveyConfig default_survey;
  default_survey.enabled = true;
  default_survey.probability = 1.0f;
  default_survey.trigger = kHatsSurveyTriggerTesting;
  default_survey.trigger_id = kHatsNextSurveyTriggerIDTesting;
  default_survey.product_specific_bits_data_fields = {"Test Field 1",
                                                      "Test Field 2"};
  default_survey.product_specific_string_data_fields = {"Test Field 3"};
  survey_configs.emplace_back(default_survey);

  // Permission prompt survey
  survey_configs.emplace_back(
      &permissions::features::kPermissionsPromptSurvey,
      kHatsSurveyTriggerPermissionsPrompt,
      /*presupplied_trigger_id=*/std::nullopt,
      std::vector<std::string>{
          permissions::kPermissionsPromptSurveyHadGestureKey},
      std::vector<std::string>{
          permissions::kPermissionsPromptSurveyPromptDispositionKey,
          permissions::kPermissionsPromptSurveyPromptDispositionReasonKey,
          permissions::kPermissionsPromptSurveyActionKey,
          permissions::kPermissionsPromptSurveyRequestTypeKey,
          permissions::kPermissionsPromptSurveyReleaseChannelKey,
          permissions::kPermissionsPromptSurveyDisplayTimeKey,
          permissions::kPermissionPromptSurveyOneTimePromptsDecidedBucketKey,
          permissions::kPermissionPromptSurveyUrlKey,
          permissions::kPermissionPromptSurveyPepcPromptPositionKey,
          permissions::kPermissionPromptSurveyInitialPermissionStatusKey,
          permissions::kPermissionPromptSurveyPromptOptionsKey,
          permissions::kPermissionPromptSurveyPromptDisplayDurationKey});

#if !BUILDFLAG(IS_ANDROID)
  // Dev tools surveys.
  survey_configs.emplace_back(&features::kHaTSDesktopDevToolsIssuesCOEP,
                              "devtools-issues-coep",
                              "1DbEs89FS0ugnJ3q1cK0Nx6T99yT");
  survey_configs.emplace_back(&features::kHaTSDesktopDevToolsIssuesMixedContent,
                              "devtools-issues-mixed-content",
                              "BhCYpUmyf0ugnJ3q1cK0VtxCftzo");
  survey_configs.emplace_back(
      &features::
          kHappinessTrackingSurveysForDesktopDevToolsIssuesCookiesSameSite,
      "devtools-issues-cookies-samesite", "w9JqqpmEr0ugnJ3q1cK0NezVg4iK");
  survey_configs.emplace_back(&features::kHaTSDesktopDevToolsIssuesHeavyAd,
                              "devtools-issues-heavy-ad",
                              "bAeiT5J4P0ugnJ3q1cK0Ra6jg7s8");
  survey_configs.emplace_back(&features::kHaTSDesktopDevToolsIssuesCSP,
                              "devtools-issues-csp",
                              "c9fjDmwjb0ugnJ3q1cK0USeAJJ9C");

  // Settings surveys.
  survey_configs.emplace_back(
      &features::kHappinessTrackingSurveysForDesktopSettings,
      kHatsSurveyTriggerSettings);
  survey_configs.emplace_back(
      &features::kHappinessTrackingSurveysForDesktopSettingsPrivacy,
      kHatsSurveyTriggerSettingsPrivacy,
      /*presupplied_trigger_id=*/std::nullopt,
      std::vector<std::string>{"3P cookies blocked"});
  survey_configs.emplace_back(
      &features::kHappinessTrackingSurveysForSecurityPage,
      kHatsSurveyTriggerSettingsSecurity,
      /*presupplied_trigger_id=*/
      features::kHappinessTrackingSurveysForSecurityPageTriggerId.Get(),
      std::vector<std::string>{},
      std::vector<std::string>{"Security Page User Action",
                               "Safe Browsing Setting Before Trigger",
                               "Safe Browsing Setting After Trigger",
                               "Client Channel", "Time On Page"});
  survey_configs.emplace_back(
      &features::kHappinessTrackingSurveysForDesktopPrivacyGuide,
      kHatsSurveyTriggerPrivacyGuide);

  // History page surveys.
  survey_configs.emplace_back(
      &features::kHappinessTrackingSurveysForDesktopHistoryPageExperiment,
      kHatsSurveyTriggerHistoryPageExperiment);
  survey_configs.emplace_back(
      &features::kHappinessTrackingSurveysForDesktopHistoryPageControl,
      kHatsSurveyTriggerHistoryPageControl);

  survey_configs.emplace_back(
      &features::kHappinessTrackingSurveysForDesktopSEHijacking,
      kHatsSurveyTriggerSEHijacking,
      base::FeatureList::IsEnabled(
          extensions_features::kSearchEngineExplicitChoiceDialog)
          ? "e4BYNZZ5u0ugnJ3q1cK0Q9A3oP6L"
          : "9yoU8xqnq0ugnJ3q1cK0WjmeXHFn",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/
      std::vector<std::string>{"Channel", "User choice",
                               "Duration dialog was visible",
                               "New extension name", "New extension ID"});

  // NTP modules survey.
  survey_configs.emplace_back(
      &features::kHappinessTrackingSurveysForDesktopNtpModules,
      kHatsSurveyTriggerNtpModules);

  // Next Panel survey.
  survey_configs.emplace_back(
      &features::kHappinessTrackingSurveysForDesktopNextPanel,
      kHatsSurveyTriggerNextPanel,
      /*presupplied_trigger_id=*/"XWXw3UM1k0ugnJ3q1cK0PKSCtgF3",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/
      std::vector<std::string>{"Experiment ID",
                               "ContextualTasksExpandButtonOptions",
                               "ContextualTasksEnableLensInContextualTasks",
                               "ContextualTasksTabAutoSuggestionChipEnabled"});

  // Trust & Safety Sentiment surveys.
  survey_configs.emplace_back(
      &features::kTrustSafetySentimentSurvey,
      kHatsSurveyTriggerTrustSafetyPrivacySettings,
      features::kTrustSafetySentimentSurveyPrivacySettingsTriggerId.Get(),
      std::vector<std::string>{"Non default setting", "Ran safety check"});
  survey_configs.emplace_back(
      &features::kTrustSafetySentimentSurvey,
      kHatsSurveyTriggerTrustSafetyTrustedSurface,
      features::kTrustSafetySentimentSurveyTrustedSurfaceTriggerId.Get(),
      std::vector<std::string>{"Interacted with Page Info"});
  survey_configs.emplace_back(
      &features::kTrustSafetySentimentSurvey,
      kHatsSurveyTriggerTrustSafetyTransactions,
      features::kTrustSafetySentimentSurveyTransactionsTriggerId.Get(),
      std::vector<std::string>{"Saved password"});

  // Trust & Safety Sentiment surveys - Version 2.
  // These surveys are launched and are no longer configured by Finch, so the
  // survey probability needs a non-zero default. How often a trigger leads to
  // a survey request is decided by the feature area probabilities in
  // chrome_features.cc.
  survey_configs.push_back(hats::PermanentSurveyConfig(
      &features::kTrustSafetySentimentSurveyV2,
      kHatsSurveyTriggerTrustSafetyV2BrowsingData,
      features::kTrustSafetySentimentSurveyV2BrowsingDataTriggerId.Get(),
      /*default_probability=*/1.0,
      std::vector<std::string>{"Deleted history", "Deleted downloads",
                               "Deleted autofill form data"}));
  survey_configs.push_back(hats::PermanentSurveyConfig(
      &features::kTrustSafetySentimentSurveyV2,
      kHatsSurveyTriggerTrustSafetyV2ControlGroup,
      features::kTrustSafetySentimentSurveyV2ControlGroupTriggerId.Get(),
      /*default_probability=*/1.0));
  survey_configs.push_back(hats::PermanentSurveyConfig(
      &features::kTrustSafetySentimentSurveyV2,
      kHatsSurveyTriggerTrustSafetyV2DownloadWarningUI,
      features::kTrustSafetySentimentSurveyV2DownloadWarningUITriggerId.Get(),
      /*default_probability=*/1.0,
      std::vector<std::string>{"Enhanced protection enabled", "Is mainpage UI",
                               "Is subpage UI", "Is downloads page UI",
                               "Is download prompt UI",
                               "User proceeded past warning"}));
  survey_configs.push_back(hats::PermanentSurveyConfig(
      &features::kTrustSafetySentimentSurveyV2,
      kHatsSurveyTriggerTrustSafetyV2PasswordCheck,
      features::kTrustSafetySentimentSurveyV2PasswordCheckTriggerId.Get(),
      /*default_probability=*/1.0));
  survey_configs.push_back(hats::PermanentSurveyConfig(
      &features::kTrustSafetySentimentSurveyV2,
      kHatsSurveyTriggerTrustSafetyV2PasswordProtectionUI,
      features::kTrustSafetySentimentSurveyV2PasswordProtectionUITriggerId
          .Get(),
      /*default_probability=*/1.0,
      std::vector<std::string>{
          "Enhanced protection enabled", "Is page info UI",
          "Is modal dialog UI", "Is interstitial UI",
          "User completed password change", "User clicked change password",
          "User ignored warning", "User marked as legitimate"}));
  survey_configs.push_back(hats::PermanentSurveyConfig(
      &features::kTrustSafetySentimentSurveyV2,
      kHatsSurveyTriggerTrustSafetyV2SafetyCheck,
      features::kTrustSafetySentimentSurveyV2SafetyCheckTriggerId.Get(),
      /*default_probability=*/1.0));
  std::vector<std::string> sh_psd_fields{
      "User visited Safety Hub page",
      "User clicked Safety Hub notification",
      "User interacted with Safety Hub",
      "Is notification module extensions",
      "Is notification module notification permissions",
      "Is notification module passwords",
      "Is notification module revoked permissions",
      "Is notification module safe browsing",
      "Global state is safe",
      "Global state is info",
      "Global state is warning",
      "Global state is weak"};
  survey_configs.emplace_back(
      &features::kTrustSafetySentimentSurveyV2,
      kHatsSurveyTriggerTrustSafetyV2SafetyHubInteraction,
      features::kTrustSafetySentimentSurveyV2SafetyHubInteractionTriggerId
          .Get(),
      sh_psd_fields);
  survey_configs.emplace_back(
      &features::kTrustSafetySentimentSurveyV2,
      kHatsSurveyTriggerTrustSafetyV2SafetyHubNotification,
      features::kTrustSafetySentimentSurveyV2SafetyHubNotificationTriggerId
          .Get(),
      sh_psd_fields);
  survey_configs.push_back(hats::PermanentSurveyConfig(
      &features::kTrustSafetySentimentSurveyV2,
      kHatsSurveyTriggerTrustSafetyV2TrustedSurface,
      features::kTrustSafetySentimentSurveyV2TrustedSurfaceTriggerId.Get(),
      /*default_probability=*/1.0,
      std::vector<std::string>{"Interacted with Page Info"}));
  survey_configs.push_back(hats::PermanentSurveyConfig(
      &features::kTrustSafetySentimentSurveyV2,
      kHatsSurveyTriggerTrustSafetyV2PrivacyGuide,
      features::kTrustSafetySentimentSurveyV2PrivacyGuideTriggerId.Get(),
      /*default_probability=*/1.0));
  survey_configs.push_back(hats::PermanentSurveyConfig(
      &features::kTrustSafetySentimentSurveyV2,
      kHatsSurveyTriggerTrustSafetyV2SafeBrowsingInterstitial,
      features::kTrustSafetySentimentSurveyV2SafeBrowsingInterstitialTriggerId
          .Get(),
      /*default_probability=*/1.0,
      std::vector<std::string>{
          "User proceeded past interstitial", "Enhanced protection enabled",
          "Threat is phishing", "Threat is malware",
          "Threat is unwanted software", "Threat is billing"}));

  // Autofill surveys.
  survey_configs.emplace_back(
      &::autofill::features::kAutofillAiSavePromptSurvey,
      kHatsSurveyTriggerAutofillAiSavePrompt,
      /*presupplied_trigger_id=*/std::nullopt, std::vector<std::string>{},
      std::vector<std::string>{"Entity type", "Saved entities"});

  survey_configs.emplace_back(
      &::autofill::features::kAutofillAddressUserDeclinedSuggestionSurvey,
      kHatsSurveyTriggerAutofillAddressUserDeclinedSuggestion,
      /*presupplied_trigger_id=*/std::nullopt);

  survey_configs.emplace_back(
      &::autofill::features::kAutofillAddressUserDeclinedSaveSurvey,
      kHatsSurveyTriggerAutofillAddressUserDeclinedSave);

  survey_configs.emplace_back(&features::kAutofillAddressSurvey,
                              kHatsSurveyTriggerAutofillAddress);
  survey_configs.emplace_back(&features::kAutofillCardSurvey,
                              kHatsSurveyTriggerAutofillCard);
  survey_configs.emplace_back(&features::kAutofillPasswordSurvey,
                              kHatsSurveyTriggerAutofillPassword);

  std::vector<std::string> data_management_psd_bits_fields{
      "Visit from Your saved info"};
  survey_configs.emplace_back(
      &::autofill::features::kManageYourSavedInfoPerceptionSurvey,
      kHatsSurveyTriggerManageYourSavedInfoPerception, std::nullopt,
      data_management_psd_bits_fields);
  survey_configs.emplace_back(
      &::autofill::features::kManagePasswordsPerceptionSurvey,
      kHatsSurveyTriggerManagePasswordsPerception, std::nullopt,
      data_management_psd_bits_fields);
  survey_configs.emplace_back(
      &::autofill::features::kManagePaymentsPerceptionSurvey,
      kHatsSurveyTriggerManagePaymentsPerception, std::nullopt,
      data_management_psd_bits_fields);
  survey_configs.emplace_back(
      &::autofill::features::kManageContactInfoPerceptionSurvey,
      kHatsSurveyTriggerManageContactInfoPerception, std::nullopt,
      data_management_psd_bits_fields);
  survey_configs.emplace_back(
      &::autofill::features::kManageIdentityDocsPerceptionSurvey,
      kHatsSurveyTriggerManageIdentityDocsPerception, std::nullopt,
      data_management_psd_bits_fields);
  survey_configs.emplace_back(
      &::autofill::features::kManageTravelPerceptionSurvey,
      kHatsSurveyTriggerManageTravelPerception, std::nullopt,
      data_management_psd_bits_fields);

  std::vector<std::string> autopip_string_psd_fields{
      "AutoPip Reason", "Opener site domain", "Pip window duration"};
  survey_configs.emplace_back(&media::kAutoPictureInPictureSurveys,
                              kHatsSurveyTriggerAutoPipPermissionPromptIgnored,
                              /*presupplied_trigger_id=*/std::nullopt,
                              std::vector<std::string>{},
                              autopip_string_psd_fields);

  survey_configs.emplace_back(
      &media::kAutoPictureInPictureSurveys, kHatsSurveyTriggerAutoPipBlocked,
      /*presupplied_trigger_id=*/std::nullopt, std::vector<std::string>{},
      autopip_string_psd_fields);

  std::vector<std::string> autopip_allowed_string_psd_fields =
      autopip_string_psd_fields;
  autopip_allowed_string_psd_fields.push_back("Prompt Result");
  survey_configs.emplace_back(
      &media::kAutoPictureInPictureSurveys, kHatsSurveyTriggerAutoPipAllowed,
      /*presupplied_trigger_id=*/std::nullopt, std::vector<std::string>{},
      autopip_allowed_string_psd_fields);

  // Wallpaper Search survey.
  survey_configs.emplace_back(
      &features::kHappinessTrackingSurveysForWallpaperSearch,
      kHatsSurveyTriggerWallpaperSearch);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  // Default Browser survey.
  // LINT.IfChange(DefaultBrowserHatsPsdFields)
  survey_configs.emplace_back(
      &features::kHappinessTrackingSurveysForDesktopDefaultBrowser,
      kHatsSurveyTriggerDefaultBrowser,
      /*presupplied_trigger_id=*/std::nullopt,
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/
      std::vector<std::string>{"Prompt surface", "Setter type",
                               "Dismiss count"});
  // LINT.ThenChange(//chrome/browser/default_browser/default_browser_manager.cc:DefaultBrowserHatsPsdFields)

  // Scheduled Restart survey.
  // LINT.IfChange(ScheduledRestartHatsPsdFields)
  survey_configs.emplace_back(
      &features::kHappinessTrackingSurveysForDesktopScheduledRestart,
      kHatsSurveyTriggerScheduledRestart,
      /*presupplied_trigger_id=*/std::nullopt,
      /*product_specific_bits_data_fields=*/
      std::vector<std::string>{
          // Whether any incognito window is currently open (excludes Guest).
          "Incognito window present",
      },
      /*product_specific_string_data_fields=*/
      std::vector<std::string>{
          "Client channel",
          // Exponentially bucketed duration in seconds the prompt was visible.
          "Seconds the prompt was visible",
          // User action: "restart now", "restart when idle", or "dismiss".
          "User choice",
          // Elapsed days since update became available (capped at 90 days).
          "Days since update became available",
          // Tab and window counts across all normal browser windows.
          "Number of open tabs and windows",
          // Whether the dialog was triggered automatically or manually:
          // "automatic" or "manual".
          "Trigger type",
          // Configured first nudge delay in days.
          "First nudge delay in days",
          // Configured nudge cooldown in days.
          "Nudge cooldown in days",
      });
  // LINT.ThenChange(//chrome/browser/ui/views/scheduled_restart/scheduled_restart_hats.h:ScheduledRestartHatsPsdFields)

  constexpr double kIdentitySurveyMediumProbability = 0.08;
  constexpr double kIdentitySurveyLowProbability = 0.008;
  constexpr double kIdentitySurveyVeryLowProbability = 0.001;
  auto add_identity_survey =
      [&](const base::Feature* feature, const std::string& trigger,
          const std::string& trigger_id, double default_probability,
          hats::SurveyConfig::ProfileAgeRequirement age_requirement =
              hats::SurveyConfig::ProfileAgeRequirement::kOneMonthOrOlder,
          const std::vector<std::string>& extra_string_psd_fields = {}) {
        std::vector<std::string> string_psd_fields{
            "Channel", "Chrome Version", "Number of Chrome Profiles",
            "Number of Google Accounts", "Sign-in Status"};
        string_psd_fields.insert(string_psd_fields.end(),
                                 extra_string_psd_fields.begin(),
                                 extra_string_psd_fields.end());
        survey_configs.push_back(hats::PermanentSurveyConfig(
            feature, trigger, trigger_id, default_probability,
            /*product_specific_bits_data_fields=*/{},
            std::move(string_psd_fields), /*log_responses_to_uma=*/false,
            /*log_responses_to_ukm=*/false, age_requirement));
      };

  add_identity_survey(&switches::kChromeIdentitySurveyAddressBubbleSignin,
                      kHatsSurveyTriggerIdentityAddressBubbleSignin,
                      "QLEtVmyw80ugnJ3q1cK0UGdNayod",
                      kIdentitySurveyMediumProbability);
  add_identity_survey(&switches::kChromeIdentitySurveyDiceWebSigninAccepted,
                      kHatsSurveyTriggerIdentityDiceWebSigninAccepted,
                      "xEt7e5g7R0ugnJ3q1cK0VZ7N4MUU",
                      kIdentitySurveyMediumProbability);
  add_identity_survey(&switches::kChromeIdentitySurveyDiceWebSigninDeclined,
                      kHatsSurveyTriggerIdentityDiceWebSigninDeclined,
                      "2LBpsLxW40ugnJ3q1cK0YRjYGpmV",
                      kIdentitySurveyMediumProbability);

  // This survey is for the First Run Experience, so it must run on new
  // profiles.
  add_identity_survey(&switches::kChromeIdentitySurveyFirstRunSignin,
                      kHatsSurveyTriggerIdentityFirstRunSignin,
                      "RyaBY3Nkt0ugnJ3q1cK0NsYdHNN6",
                      kIdentitySurveyMediumProbability,
                      hats::SurveyConfig::ProfileAgeRequirement::kAnyAge);
  add_identity_survey(&switches::kChromeIdentitySurveyPasswordBubbleSignin,
                      kHatsSurveyTriggerIdentityPasswordBubbleSignin,
                      "Y6Y4fzSar0ugnJ3q1cK0WNKdFDWW",
                      kIdentitySurveyMediumProbability);
  add_identity_survey(&switches::kChromeIdentitySurveyProfileMenuDismissed,
                      kHatsSurveyTriggerIdentityProfileMenuDismissed,
                      "AHS3hpM2h0ugnJ3q1cK0TTUsr4mM",
                      kIdentitySurveyLowProbability);
  add_identity_survey(&switches::kChromeIdentitySurveyProfileMenuSignin,
                      kHatsSurveyTriggerIdentityProfileMenuSignin,
                      "5BV1ygFHd0ugnJ3q1cK0WVqeKyud",
                      kIdentitySurveyMediumProbability);

  // This survey is for a newly added profile.
  add_identity_survey(
      &switches::kChromeIdentitySurveyProfilePickerAddProfileSignin,
      kHatsSurveyTriggerIdentityProfilePickerAddProfileSignin,
      "dQhvVytAT0ugnJ3q1cK0WmcCsZxn", kIdentitySurveyMediumProbability,
      hats::SurveyConfig::ProfileAgeRequirement::kAnyAge);

  // Sign-in intercept profile separation creates a new profile.
  add_identity_survey(
      &switches::kChromeIdentitySurveySigninInterceptProfileSeparation,
      kHatsSurveyTriggerIdentitySigninInterceptProfileSeparation,
      "EpkbgSho80ugnJ3q1cK0XfvvYoum", kIdentitySurveyMediumProbability,
      hats::SurveyConfig::ProfileAgeRequirement::kAnyAge);
  add_identity_survey(
      &switches::kChromeIdentitySurveySigninPromoBubbleDismissed,
      kHatsSurveyTriggerIdentitySigninPromoBubbleDismissed,
      "LSwnpVNg60ugnJ3q1cK0Uj5JGisJ", kIdentitySurveyMediumProbability,
      hats::SurveyConfig::ProfileAgeRequirement::kOneMonthOrOlder,
      /*extra_string_psd_fields=*/{"Data type Sign-in Bubble Dismissed"});
  // Profile switching from the profile menu is much more frequent than other
  // Identity triggers; use a lower probability to avoid over-sampling and
  // exhausting 180-day per-profile survey cooldowns.
  add_identity_survey(
      &switches::kChromeIdentitySurveySwitchProfileFromProfileMenu,
      kHatsSurveyTriggerIdentitySwitchProfileFromProfileMenu,
      "buPSkStWM0ugnJ3q1cK0RmiQgzK1", kIdentitySurveyVeryLowProbability);
  add_identity_survey(
      &switches::kChromeIdentitySurveySwitchProfileFromProfilePicker,
      kHatsSurveyTriggerIdentitySwitchProfileFromProfilePicker,
      "b5zoUGRaf0ugnJ3q1cK0RaxK8yrp", kIdentitySurveyMediumProbability);

  survey_configs.emplace_back(
      &switches::kBeforeFirstRunDesktopRefreshSurvey,
      kHatsSurveyTriggerIdentityFirstRunCompleted,
      "XhHJ3uboj0ugnJ3q1cK0S6RQC7u7",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/
      std::vector<std::string>{"Channel"},
      /*log_responses_to_uma=*/true,
      /*log_responses_to_ukm=*/false,
      hats::SurveyConfig::ProfileAgeRequirement::kAnyAge);

  survey_configs.emplace_back(
      &switches::kFirstRunDesktopRefreshSurvey,
      kHatsSurveyTriggerIdentityRefreshedFirstRunCompleted,
      "o8AU42wsG0ugnJ3q1cK0PBwPwK1J",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/
      std::vector<std::string>{"Channel"},
      /*log_responses_to_uma=*/true,
      /*log_responses_to_ukm=*/false,
      hats::SurveyConfig::ProfileAgeRequirement::kAnyAge);

  survey_configs.emplace_back(
      &switches::kFirstRunDesktopRevampSurvey,
      kHatsSurveyTriggerFirstRunDesktopRevampCompleted,
      "VDqYHs99T0ugnJ3q1cK0Woy3NNEL",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/
      std::vector<std::string>{"Channel"},
      /*log_responses_to_uma=*/false,
      /*log_responses_to_ukm=*/false,
      hats::SurveyConfig::ProfileAgeRequirement::kAnyAge);

  survey_configs.emplace_back(
      &switches::kFirstRunDesktopRevampNoFeatureShowcaseSurvey,
      kHatsSurveyTriggerFirstRunDesktopRevampNoFeatureShowcaseCompleted,
      "o1LKfYgQ60ugnJ3q1cK0Ny2XhLRU",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/
      std::vector<std::string>{"Channel"},
      /*log_responses_to_uma=*/false,
      /*log_responses_to_ukm=*/false,
      hats::SurveyConfig::ProfileAgeRequirement::kAnyAge);

  survey_configs.emplace_back(
      &switches::kPreFirstRunDesktopRefreshSurvey,
      kHatsSurveyTriggerPreFirstRunDesktopRefreshCompleted,
      "rgsmp9eR40ugnJ3q1cK0W7736JPw",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/
      std::vector<std::string>{"Channel"},
      /*log_responses_to_uma=*/false,
      /*log_responses_to_ukm=*/false,
      hats::SurveyConfig::ProfileAgeRequirement::kAnyAge);

  survey_configs.emplace_back(
      &switches::kPreFirstRunDesktopRefreshNoFeatureShowcaseSurvey,
      kHatsSurveyTriggerPreFirstRunDesktopRefreshNoFeatureShowcaseCompleted,
      "ogAXyULef0ugnJ3q1cK0PYjDMTYs",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/
      std::vector<std::string>{"Channel"},
      /*log_responses_to_uma=*/false,
      /*log_responses_to_ukm=*/false,
      hats::SurveyConfig::ProfileAgeRequirement::kAnyAge);

#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(ENABLE_COMPOSE)
  // Compose surveys.
  survey_configs.emplace_back(
      &compose::features::kHappinessTrackingSurveysForComposeAcceptance,
      kHatsSurveyTriggerComposeAcceptance,
      /*presupplied_trigger_id=*/std::nullopt,
      std::vector<std::string>{
          "Session used a modifier, like elaborate or formal",
          "A safety filter edited a response in this session",
          "Any error appeared in this session",
          "This session started with nudge"},
      std::vector<std::string>{
          "Execution ID linked to your recent input and page context", "Url",
          "Locale"});

  survey_configs.emplace_back(
      &compose::features::kHappinessTrackingSurveysForComposeClose,
      kHatsSurveyTriggerComposeClose,
      /*presupplied_trigger_id=*/std::nullopt,
      std::vector<std::string>{
          "Session used a modifier, like elaborate or formal",
          "A safety filter edited a response in this session",
          "Any error appeared in this session",
          "This session started with nudge"},
      std::vector<std::string>{
          "Execution ID linked to your recent input and page context", "Url",
          "Locale"});

  survey_configs.emplace_back(
      &compose::features::kHappinessTrackingSurveysForComposeNudgeClose,
      kHatsSurveyTriggerComposeNudgeClose);
#endif  // BUILDFLAG(ENABLE_COMPOSE)

  // What's New survey.2
  survey_configs.emplace_back(
      &features::kHappinessTrackingSurveysForDesktopWhatsNew,
      kHatsSurveyTriggerWhatsNew);

  // Reading Mode survey.
  survey_configs.emplace_back(&features::kHatsReadingModeSurvey,
                              kHatsSurveyTriggerReadingModeExit);

  // Performance Controls surveys.
  survey_configs.emplace_back(
      &performance_manager::features::kPerformanceControlsPerformanceSurvey,
      kHatsSurveyTriggerPerformanceControlsPerformance,
      /*presupplied_trigger_id=*/std::nullopt,
      std::vector<std::string>{"Memory Saver Mode Enabled",
                               "Battery Saver Mode Enabled"},
      std::vector<std::string>{});
  survey_configs.emplace_back(
      &performance_manager::features::kPerformanceControlsPPMSurvey,
      kHatsSurveyTriggerPerformanceControlsPPM,
      /*presupplied_trigger_id=*/std::nullopt,
      std::vector<std::string>{"Memory Saver Mode Enabled",
                               "Battery Saver Mode Enabled",
                               "Selected for Uniform Sample"},
      std::vector<std::string>{
          "Channel",
          // Note memory is reported as a range, eg. "Windows, 4 to 8 GB".
          "Performance Characteristics (OS and Total Memory)"},
      /*log_responses_to_uma=*/true,
      /*log_responses_to_ukm=*/true);
  survey_configs.emplace_back(
      &performance_manager::features::
          kPerformanceControlsBatteryPerformanceSurvey,
      kHatsSurveyTriggerPerformanceControlsBatteryPerformance,
      /*presupplied_trigger_id=*/std::nullopt,
      std::vector<std::string>{"Memory Saver Mode Enabled",
                               "Battery Saver Mode Enabled"},
      std::vector<std::string>{});
  survey_configs.emplace_back(
      &performance_manager::features::
          kPerformanceControlsMemorySaverOptOutSurvey,
      kHatsSurveyTriggerPerformanceControlsMemorySaverOptOut);
  survey_configs.emplace_back(
      &performance_manager::features::
          kPerformanceControlsBatterySaverOptOutSurvey,
      kHatsSurveyTriggerPerformanceControlsBatterySaverOptOut);

  // Red Warning surveys.
  survey_configs.emplace_back(
      &safe_browsing::kRedWarningSurvey, kHatsSurveyTriggerRedWarning,
      safe_browsing::kRedWarningSurveyTriggerId.Get(),
      std::vector<std::string>{},
      std::vector<std::string>{
          safe_browsing::kFlaggedUrl, safe_browsing::kMainFrameUrl,
          safe_browsing::kReferrerUrl, safe_browsing::kUserActivityWithUrls});

  // Desktop download warning surveys.
  survey_configs.emplace_back(
      &safe_browsing::kDownloadWarningSurvey,
      kHatsSurveyTriggerDownloadWarningBubbleBypass,
      /*presupplied_trigger_id=*/std::nullopt,
      DownloadWarningHatsProductSpecificData::GetBitsDataFields(
          DownloadWarningHatsType::kDownloadBubbleBypass),
      DownloadWarningHatsProductSpecificData::GetStringDataFields(
          DownloadWarningHatsType::kDownloadBubbleBypass));
  survey_configs.emplace_back(
      &safe_browsing::kDownloadWarningSurvey,
      kHatsSurveyTriggerDownloadWarningBubbleHeed,
      /*presupplied_trigger_id=*/std::nullopt,
      DownloadWarningHatsProductSpecificData::GetBitsDataFields(
          DownloadWarningHatsType::kDownloadBubbleHeed),
      DownloadWarningHatsProductSpecificData::GetStringDataFields(
          DownloadWarningHatsType::kDownloadBubbleHeed));
  survey_configs.emplace_back(
      &safe_browsing::kDownloadWarningSurvey,
      kHatsSurveyTriggerDownloadWarningBubbleIgnore,
      /*presupplied_trigger_id=*/std::nullopt,
      DownloadWarningHatsProductSpecificData::GetBitsDataFields(
          DownloadWarningHatsType::kDownloadBubbleIgnore),
      DownloadWarningHatsProductSpecificData::GetStringDataFields(
          DownloadWarningHatsType::kDownloadBubbleIgnore));
  survey_configs.emplace_back(
      &safe_browsing::kDownloadWarningSurvey,
      kHatsSurveyTriggerDownloadWarningPageBypass,
      /*presupplied_trigger_id=*/std::nullopt,
      DownloadWarningHatsProductSpecificData::GetBitsDataFields(
          DownloadWarningHatsType::kDownloadsPageBypass),
      DownloadWarningHatsProductSpecificData::GetStringDataFields(
          DownloadWarningHatsType::kDownloadsPageBypass));
  survey_configs.emplace_back(
      &safe_browsing::kDownloadWarningSurvey,
      kHatsSurveyTriggerDownloadWarningPageHeed,
      /*presupplied_trigger_id=*/std::nullopt,
      DownloadWarningHatsProductSpecificData::GetBitsDataFields(
          DownloadWarningHatsType::kDownloadsPageHeed),
      DownloadWarningHatsProductSpecificData::GetStringDataFields(
          DownloadWarningHatsType::kDownloadsPageHeed));
  survey_configs.emplace_back(
      &safe_browsing::kDownloadWarningSurvey,
      kHatsSurveyTriggerDownloadWarningPageIgnore,
      /*presupplied_trigger_id=*/std::nullopt,
      DownloadWarningHatsProductSpecificData::GetBitsDataFields(
          DownloadWarningHatsType::kDownloadsPageIgnore),
      DownloadWarningHatsProductSpecificData::GetStringDataFields(
          DownloadWarningHatsType::kDownloadsPageIgnore));

  std::vector<std::string> cuj_string_psd_fields{
      metrics::kCujJourneyOutcomeKey, metrics::kCujJourneyNameKey,
      metrics::kCujEntryStepKey, metrics::kCujJourneyDurationKey};
  survey_configs.emplace_back(
      &metrics::kHappinessTrackingSurveysForDownloadJourney,
      metrics::kHatsSurveyTriggerDownloadJourney,
      /*presupplied_trigger_id=*/"mL46CjHkE0ugnJ3q1cK0NsAQJpTP",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/cuj_string_psd_fields);

  survey_configs.emplace_back(
      &metrics::kHappinessTrackingSurveysForPinExtensionJourney,
      metrics::kHatsSurveyTriggerPinExtensionJourney,
      /*presupplied_trigger_id=*/"8RJXcn5t20ugnJ3q1cK0VLDGHPAz",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/cuj_string_psd_fields);

  survey_configs.emplace_back(
      &metrics::kHappinessTrackingSurveysForClearBrowsingHistory,
      metrics::kHatsSurveyTriggerClearBrowsingHistory,
      /*presupplied_trigger_id=*/"R8iDTcjjT0ugnJ3q1cK0TiRRjjy4",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/cuj_string_psd_fields);

  survey_configs.emplace_back(
      &metrics::kHappinessTrackingSurveysForCustomizeChromeJourney,
      metrics::kHatsSurveyTriggerCustomizeChromeJourney,
      /*presupplied_trigger_id=*/"nJLJ12m7C0ugnJ3q1cK0VCq4ZXpB",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/cuj_string_psd_fields);

  survey_configs.emplace_back(
      &metrics::kHappinessTrackingSurveysForReadAnythingJourney,
      metrics::kHatsSurveyTriggerReadAnythingJourney,
      /*presupplied_trigger_id=*/"rmkq5NvrA0ugnJ3q1cK0SNirMLq1",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/cuj_string_psd_fields);

  survey_configs.emplace_back(
      &metrics::kHappinessTrackingSurveysForShareUrlJourney,
      metrics::kHatsSurveyTriggerShareUrlJourney,
      /*presupplied_trigger_id=*/"gEAQsbU910ugnJ3q1cK0UaoRjpYW",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/cuj_string_psd_fields);

  survey_configs.emplace_back(
      &metrics::kHappinessTrackingSurveysForPrintPreviewJourney,
      metrics::kHatsSurveyTriggerPrintPreviewJourney,
      /*presupplied_trigger_id=*/"PfADLutFJ0ugnJ3q1cK0U8SsapjD",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/cuj_string_psd_fields);

  survey_configs.emplace_back(
      &metrics::kHappinessTrackingSurveysForSplitViewJourney,
      metrics::kHatsSurveyTriggerSplitViewJourney,
      /*presupplied_trigger_id=*/"JWstXsEYP0ugnJ3q1cK0V5mWVWfQ",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/cuj_string_psd_fields);

  survey_configs.emplace_back(
      &metrics::kHappinessTrackingSurveysForTabSearchJourney,
      metrics::kHatsSurveyTriggerTabSearchJourney,
      /*presupplied_trigger_id=*/"AD85aHvUu0ugnJ3q1cK0UCSRt6XZ",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/cuj_string_psd_fields);

  survey_configs.emplace_back(
      &metrics::kHappinessTrackingSurveysForFocusModeJourney,
      metrics::kHatsSurveyTriggerFocusModeJourney,
      /*presupplied_trigger_id=*/"3yyNn5c7t0ugnJ3q1cK0YPkmCCXa",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/cuj_string_psd_fields);

  survey_configs.emplace_back(
      &metrics::kHappinessTrackingSurveysForPickUpJourney,
      metrics::kHatsSurveyTriggerPickUpJourney,
      /*presupplied_trigger_id=*/"tVsCZ2mLS0ugnJ3q1cK0RT87iGKb",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/cuj_string_psd_fields);

  survey_configs.emplace_back(
      &metrics::kHappinessTrackingSurveysForEditPdfJourney,
      metrics::kHatsSurveyTriggerEditPdfJourney,
      /*presupplied_trigger_id=*/"R8AcGDYzm0ugnJ3q1cK0YarDvL8r",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/cuj_string_psd_fields);

  survey_configs.emplace_back(
      &metrics::kHappinessTrackingSurveysForSearchJourney,
      metrics::kHatsSurveyTriggerSearchJourney,
      /*presupplied_trigger_id=*/"BKy8JpnJ50ugnJ3q1cK0YpTiy7AG",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/cuj_string_psd_fields);

  // Lens overlay surveys.
  survey_configs.emplace_back(
      &lens::features::kLensOverlaySurvey, kHatsSurveyTriggerLensOverlayResults,
      /*presupplied_trigger_id=*/std::nullopt, std::vector<std::string>{},
      std::vector<std::string>{"ID that's tied to your Google Lens session"});

  // Contextual cueing surveys.
  survey_configs.emplace_back(
      &contextual_cueing::kHappinessTrackingSurveysForContextualCueingDismissed,
      kHatsSurveyTriggerContextualCueingDismissed,
      /*presupplied_trigger_id=*/std::nullopt,
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/
      std::vector<std::string>{"CUJ", "hostname"});

#else  // BUILDFLAG(IS_ANDROID)
  survey_configs.emplace_back(&chrome::android::kChromeSurveyNextAndroid,
                              kHatsSurveyTriggerAndroidStartupSurvey);

  // TODO(crbug.com/587328974): Migrate Android Identity surveys to
  // `hats::PermanentSurveyConfig`.
  std::vector<std::string> signin_string_psd_fields{"Number of Google Accounts",
                                                    "Sign-in Status"};
  // This survey is for the First Run Experience, so it must run on new
  // profiles.
  survey_configs.emplace_back(
      &switches::kChromeAndroidIdentitySurveyFirstRun,
      kHatsSurveyTriggerSigninFirstRun, "HhgAhQYhw0tK1KeaPYj0NeTaRKBh",
      std::vector<std::string>{}, signin_string_psd_fields,
      /*log_responses_to_uma=*/false,
      /*log_responses_to_ukm=*/false,
      hats::SurveyConfig::ProfileAgeRequirement::kAnyAge);
  survey_configs.emplace_back(
      &switches::kChromeAndroidIdentitySurveyWeb, kHatsSurveyTriggerSigninWeb,
      "36F2N72TP0tK1KeaPYj0SdXcHEJ4", std::vector<std::string>{},
      signin_string_psd_fields);
  survey_configs.emplace_back(
      &switches::kChromeAndroidIdentitySurveyNtpSigninButton,
      kHatsSurveyTriggerSigninNtpSigninButton, "yirfCKnhD0tK1KeaPYj0P9BTzPNw",
      std::vector<std::string>{}, signin_string_psd_fields);
  survey_configs.emplace_back(
      &switches::kChromeAndroidIdentitySurveyNtpAccountAvatarTap,
      kHatsSurveyTriggerSigninNtpAccountAvatarTap,
      "DujcsCGkZ0tK1KeaPYj0RGm9FgKX", std::vector<std::string>{},
      signin_string_psd_fields);
  survey_configs.emplace_back(
      &switches::kChromeAndroidIdentitySurveyNtpPromo,
      kHatsSurveyTriggerSigninNtpPromo, "15CWgMniG0tK1KeaPYj0RkWoZ4B9",
      std::vector<std::string>{}, signin_string_psd_fields);
  survey_configs.emplace_back(
      &switches::kChromeAndroidIdentitySurveyBookmarkPromo,
      kHatsSurveyTriggerSigninBookmarkPromo, "o2YBX3ZJc0tK1KeaPYj0UveLWhmf",
      std::vector<std::string>{}, signin_string_psd_fields);

  // Red Warning Android surveys.
  survey_configs.emplace_back(
      &safe_browsing::kRedWarningSurveyAndroid,
      kHatsSurveyTriggerRedWarningAndroid,
      safe_browsing::kRedWarningSurveyAndroidTriggerId.Get(),
      std::vector<std::string>{safe_browsing::kLearnMoreClicked,
                               safe_browsing::kOpenDiagnostic,
                               safe_browsing::kRepeatVisit,
                               safe_browsing::kReportPhishingErrorClicked,
                               safe_browsing::kShowMoreClicked},
      std::vector<std::string>{
          safe_browsing::kFlaggedUrl, safe_browsing::kMainFrameUrl,
          safe_browsing::kReferrerUrl, safe_browsing::kReferringApp,
          safe_browsing::kReportType, safe_browsing::kTimeWarningVisible,
          safe_browsing::kUserAction, safe_browsing::kUserActivityWithUrls});

#endif  // #if !BUILDFLAG(IS_ANDROID)

  // Suspicious Site Warning surveys.
  survey_configs.emplace_back(
      &safe_browsing::kSuspiciousSiteWarningSurvey,
      kHatsSurveyTriggerSuspiciousSiteWarning,
      safe_browsing::kSuspiciousSiteWarningSurveyTriggerId.Get(),
      std::vector<std::string>{"Did proceed", "Learn more clicked",
                               "Repeat visit"},
      std::vector<std::string>{
          // TODO(crbug.com/516759212): Coarsen site origin and referrer origin
          // to eTLD+1.
          "Site origin",
          "User choice",
          "Time prompt visible",
          "Referrer origin",
#if BUILDFLAG(IS_ANDROID)
          "Referring app",
#endif
      });

  auto with_client_context_psd_fields = [](std::vector<std::string> fields) {
    fields.insert(
        fields.end(),
        {
            // Whether the user has accepted the Gemini in Chrome opt-in.
            "GIC opt-in accepted",
            // Whether Personal Intelligence is available for the user.
            "Personal Intelligence available",
            // eTLD+1 of the origin of the primary main frame where the survey
            // was triggered.
            "Origin of the website (eTLD+1)",
        });
    return fields;
  };
  const std::vector<std::string>
      autofill_personalization_and_trust_product_specific_data =
          with_client_context_psd_fields({
              // Comma-separated list of all field types in the submitted form.
              // The types are sent in canonical order with duplicates removed.
              "All field types",

              // Due to privacy constraints, these counts are only accurately
              // recorded until 20. For higher values, "20+" is stored instead.
              "Total number of fields in form",
              "Number of correctly filled fields",
              "Number of fields that were submitted empty without filling",
              "Number of fields that were modified after filling",
              "Number of fields that were cleared after filling",
              "Number of fields that were manually filled without filling",

              // Comma-separated list of the filling products that were used on
              // the fields of the submitted form. The list is in canonical
              // order with duplicates removed.
              "Filling products used",
              // For each filling using AutofillAi, the kind of record that was
              // used (local, wallet, personal context).
              "AutofillAi entity record types used",
              // For each filling using AutofillAi, the entity type that was
              // filled.
              "AutofillAi entity types used",
              // Indicates whether a BNPL virtual card was used to fill any
              // field.
              "BNPL used",
              // Time between form submission and the last Autofill use, in
              // seconds.
              "Time since last Autofill use",
          });
  survey_configs.emplace_back(
      &::autofill::features::kAutofillPersonalizationAndTrustAddressSurvey,
      kHatsSurveyTriggerAutofillPersonalizationAndTrustAddressFilled,
      /*presupplied_trigger_id=*/std::nullopt,
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      autofill_personalization_and_trust_product_specific_data);
  survey_configs.emplace_back(
      &::autofill::features::kAutofillPersonalizationAndTrustAutofillAiSurvey,
      kHatsSurveyTriggerAutofillPersonalizationAndTrustAutofillAiFilled,
      /*presupplied_trigger_id=*/std::nullopt,
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      autofill_personalization_and_trust_product_specific_data);
  survey_configs.emplace_back(
      &::autofill::features::kAutofillPersonalizationAndTrustCreditCardSurvey,
      kHatsSurveyTriggerAutofillPersonalizationAndTrustCreditCardFilled,
      /*presupplied_trigger_id=*/std::nullopt,
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      autofill_personalization_and_trust_product_specific_data);
  survey_configs.emplace_back(
      &::autofill::features::
          kAutofillPersonalizationAndTrustOneTimePasswordFilledSurvey,
      kHatsSurveyTriggerAutofillPersonalizationAndTrustOneTimePasswordFilled,
      /*presupplied_trigger_id=*/std::nullopt,
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      autofill_personalization_and_trust_product_specific_data);
  survey_configs.emplace_back(
      &::autofill::features::
          kAutofillPersonalizationAndTrustOneTimePasswordDismissedSurvey,
      kHatsSurveyTriggerAutofillPersonalizationAndTrustOneTimePasswordDismissed,
      /*presupplied_trigger_id=*/std::nullopt,
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/
      with_client_context_psd_fields({
          // Description of how the OTP suggestion popup was dismissed.
          "Type of dismissal",
          // Source of the OTP offer that was dismissed (e.g. Gmail, SMS).
          "OTP type",
      }));
  survey_configs.emplace_back(
      &password_manager::features::
          kAutofillPersonalizationAndTrustPasswordSurvey,
      kHatsSurveyTriggerAutofillPersonalizationAndTrustPasswordFilled,
      /*presupplied_trigger_id=*/std::nullopt,
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/
      std::vector<std::string>{"Filling assistance"});
  const std::vector<std::string>
      autofill_personalization_and_trust_fedcm_product_specific_data{
          // Whether the FedCM request was triggered using active or
          // passive mode.
          "FedCM UI mode",
          // Whether the FedCM interaction was a sign-in or sign-up.
          "FedCM interaction type",
          // Number of accounts offered to the user. Due to privacy
          // constraints, counts are only accurately recorded until 5 ("5+"
          // for higher values).
          "Number of accounts shown",
          // eTLD+1 of the origin of the primary main frame where the survey
          // was triggered.
          "Origin of the website (eTLD+1)",
      };
  survey_configs.emplace_back(
      &::autofill::features::
          kAutofillPersonalizationAndTrustFedCmAcceptedSurvey,
      kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmAccepted,
      /*presupplied_trigger_id=*/std::nullopt,
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      autofill_personalization_and_trust_fedcm_product_specific_data);
  survey_configs.emplace_back(
      &::autofill::features::
          kAutofillPersonalizationAndTrustFedCmAutoReauthnSurvey,
      kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmAutoReauthn,
      /*presupplied_trigger_id=*/std::nullopt,
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      autofill_personalization_and_trust_fedcm_product_specific_data);
  survey_configs.emplace_back(
      &::autofill::features::
          kAutofillPersonalizationAndTrustFedCmDismissedSurvey,
      kHatsSurveyTriggerAutofillPersonalizationAndTrustFedCmDismissed,
      /*presupplied_trigger_id=*/std::nullopt,
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      autofill_personalization_and_trust_fedcm_product_specific_data);

  survey_configs.emplace_back(
      &omnibox_feature_configs::HappinessTrackingSurveyForOmniboxOnFocusZps::
          kHappinessTrackingSurveyForOmniboxOnFocusZps,
      kHatsSurveyTriggerOnFocusZpsSuggestionsHappiness,
      /*presupplied_trigger_id=*/"DzFWc1ACp0ugnJ3q1cK0RPxBRdLT",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/
      std::vector<std::string>{"page classification", "channel"});

  survey_configs.emplace_back(
      &omnibox_feature_configs::HappinessTrackingSurveyForOmniboxOnFocusZps::
          kHappinessTrackingSurveyForOmniboxOnFocusZps,
      kHatsSurveyTriggerOnFocusZpsSuggestionsUtility,
      /*presupplied_trigger_id=*/"7USxn1X280ugnJ3q1cK0P67JEQ7Y",
      /*product_specific_bits_data_fields=*/std::vector<std::string>{},
      /*product_specific_string_data_fields=*/
      std::vector<std::string>{"page classification", "channel"});

#if BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
  survey_configs.emplace_back(
      &chrome_pdf::features::kPdfSaveToDriveSurvey,
      kHatsSurveyConsumerTriggerPdfSaveToDrive,
      chrome_pdf::features::kPdfSaveToDriveSurveyConsumerTriggerId.Get(),
      /*product_specific_bits_data_fields=*/
      std::vector<std::string>{"Upload status", "Multipart upload",
                               "Resumable upload"});
  survey_configs.emplace_back(
      &chrome_pdf::features::kPdfSaveToDriveSurvey,
      kHatsSurveyEnterpriseTriggerPdfSaveToDrive,
      chrome_pdf::features::kPdfSaveToDriveSurveyEnterpriseTriggerId.Get(),
      /*product_specific_bits_data_fields=*/
      std::vector<std::string>{"Upload status", "Multipart upload",
                               "Resumable upload"});
#endif  // BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)

  return survey_configs;
}

}  // namespace

namespace hats {

SurveyConfig::SurveyConfig() = default;
SurveyConfig::SurveyConfig(const SurveyConfig&) = default;
SurveyConfig::~SurveyConfig() = default;

SurveyConfig::SurveyConfig(
    const base::Feature* feature,
    const std::string& trigger,
    const std::optional<std::string>& presupplied_trigger_id,
    const std::vector<std::string>& product_specific_bits_data_fields,
    const std::vector<std::string>& product_specific_string_data_fields,
    bool log_responses_to_uma,
    bool log_responses_to_ukm,
    ProfileAgeRequirement profile_age_requirement,
    RequestedBrowserType requested_browser_type)
    : SurveyConfig(feature,
                   trigger,
                   presupplied_trigger_id,
                   product_specific_bits_data_fields,
                   product_specific_string_data_fields,
                   log_responses_to_uma,
                   log_responses_to_ukm,
                   profile_age_requirement,
                   requested_browser_type,
                   /*default_probability=*/0.0) {}

SurveyConfig::SurveyConfig(
    const base::Feature* feature,
    const std::string& trigger,
    const std::optional<std::string>& presupplied_trigger_id,
    const std::vector<std::string>& product_specific_bits_data_fields,
    const std::vector<std::string>& product_specific_string_data_fields,
    bool log_responses_to_uma,
    bool log_responses_to_ukm,
    ProfileAgeRequirement profile_age_requirement,
    RequestedBrowserType requested_browser_type,
    double default_probability)
    : trigger(trigger),
      product_specific_bits_data_fields(product_specific_bits_data_fields),
      product_specific_string_data_fields(product_specific_string_data_fields),
      profile_age_requirement(profile_age_requirement),
      requested_browser_type(requested_browser_type),
      survey_feature(feature) {
  enabled = base::FeatureList::IsEnabled(*feature);
  if (!enabled) {
    return;
  }

  probability = base::FeatureParam<double>(feature, kHatsSurveyProbability,
                                           default_probability)
                    .Get();

  // The trigger_id may be provided through the associated feature parameter or
  // may have been included in the source code. The latter is required to enable
  // multiple surveys with a single finch group, as a limitation with finch
  // prevents duplicate param names even for different features within a group.
  // The feature parameter name is "en_site_id" for legacy reasons, as this
  // was the HaTS v1 equivalent of a trigger ID in HaTS Next.
  trigger_id = presupplied_trigger_id ? *presupplied_trigger_id
                                      : base::FeatureParam<std::string>(
                                            feature, kHatsSurveyEnSiteID, "")
                                            .Get();

  if (log_responses_to_uma) {
    hats_histogram_name = ValidateHatsHistogramName(
        base::FeatureParam<std::string>(feature, kHatsSurveyHistogramName, "")
            .Get());
  }

  if (log_responses_to_ukm) {
    hats_survey_ukm_id = ValidateHatsSurveyUkmId(
        base::FeatureParam<int>(feature, kHatsSurveyUkmId, 0).Get());
  }

  user_prompted =
      base::FeatureParam<bool>(feature, "user_prompted", false).Get();
}

PermanentSurveyConfig::PermanentSurveyConfig(
    const base::Feature* feature,
    const std::string& trigger,
    const std::string& presupplied_trigger_id,
    double default_probability,
    const std::vector<std::string>& product_specific_bits_data_fields,
    const std::vector<std::string>& product_specific_string_data_fields,
    bool log_responses_to_uma,
    bool log_responses_to_ukm,
    ProfileAgeRequirement profile_age_requirement,
    RequestedBrowserType requested_browser_type)
    : SurveyConfig(feature,
                   trigger,
                   presupplied_trigger_id,
                   product_specific_bits_data_fields,
                   product_specific_string_data_fields,
                   log_responses_to_uma,
                   log_responses_to_ukm,
                   profile_age_requirement,
                   requested_browser_type,
                   default_probability) {
  CHECK(!presupplied_trigger_id.empty());
  CHECK(default_probability > 0.0 && default_probability <= 1.0);
}

PermanentSurveyConfig::PermanentSurveyConfig(const PermanentSurveyConfig&) =
    default;
PermanentSurveyConfig::~PermanentSurveyConfig() = default;

// static
std::optional<std::string> SurveyConfig::ValidateHatsHistogramName(
    const std::optional<std::string>& hats_histogram_name) {
  return hats_histogram_name.has_value() &&
                 !hats_histogram_name.value().empty() &&
                 base::StartsWith(hats_histogram_name.value(),
                                  kHatsHistogramPrefix)
             ? hats_histogram_name
             : std::nullopt;
}

// static
std::optional<uint64_t> SurveyConfig::ValidateHatsSurveyUkmId(
    const std::optional<uint64_t> hats_survey_ukm_id) {
  return hats_survey_ukm_id.has_value() && hats_survey_ukm_id.value() > 0
             ? hats_survey_ukm_id
             : std::nullopt;
}

void GetActiveSurveyConfigs(SurveyConfigs& survey_configs_by_triggers_) {
  auto surveys = GetAllSurveyConfigs();

  // Filter down to active surveys configs and store them in a map for faster
  // access. Triggers within the browser may attempt to show surveys regardless
  // of whether the feature is enabled, so checking whether a particular survey
  // is enabled should be fast.
  for (const SurveyConfig& survey : surveys) {
    if (!survey.enabled) {
      continue;
    }

    survey_configs_by_triggers_.emplace(survey.trigger, survey);
  }
}

std::vector<SurveyConfig> GetAllSurveyConfigsForTesting() {
  return GetAllSurveyConfigs();
}

}  // namespace hats
