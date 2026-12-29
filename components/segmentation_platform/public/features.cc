// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/segmentation_platform/public/features.h"

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/strings/strcat.h"
#include "build/build_config.h"
#include "components/segmentation_platform/embedder/home_modules/constants.h"

namespace segmentation_platform::features {

BASE_FEATURE(kSegmentationPlatformFeature,
             "SegmentationPlatform",
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformUkmEngine,

#if BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kSegmentationPlatformAdaptiveToolbarV2Feature,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformLowEngagementFeature,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kShoppingUserSegmentFeature, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformSearchUser, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformDeviceSwitcher,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformFeedSegmentFeature,
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kResumeHeavyUserSegmentFeature,
             "ResumeHeavyUserSegment",
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformPowerUserFeature,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kFrequentFeatureUserSegmentFeature,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kContextualPageActions, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kContextualPageActionTabGrouping,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kContextualPageActionTabGroupThrottling,
             base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<bool>
    kContextualPageActionTabGroupParamThrottleOnNewTab{
        &kContextualPageActionTabGroupThrottling, "throttle_on_new_tab", false};

const base::FeatureParam<bool>
    kContextualPageActionTabGroupParamShowWhenNotClickedInLastDay{
        &kContextualPageActionTabGroupThrottling,
        "show_when_not_clicked_in_last_day", false};

BASE_FEATURE(kSegmentationDefaultReportingSegments,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformDeviceTier, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformTabletProductivityUser,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformModelExecutionSampling,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformCrossDeviceUser,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformIntentionalUser,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformPasswordManagerUser,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformTabResumptionRanker,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformAndroidHomeModuleRanker,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformAndroidHomeModuleRankerV2,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformTimeDelaySampling,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Enabled only on iOS to improve startup performance of the module ranker.
BASE_FEATURE(kSegmentationPlatformSignalDbCache,
#if BUILDFLAG(IS_IOS)
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kSegmentationPlatformComposePromotion,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformUmaFromSqlDb,
#if !BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kSegmentationPlatformURLVisitResumptionRanker,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSegmentationPlatformEphemeralBottomRank,
#if BUILDFLAG(IS_IOS)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

const char kEphemeralCardRankerForceShowCardParam[] =
    "EphemeralCardRankerForceShowCardParam";
const char kEphemeralCardRankerForceHideCardParam[] =
    "EphemeralCardRankerForceHideCardParam";

// Feature flag for enabling the Emphemeral Card ranker.
BASE_FEATURE(kSegmentationPlatformEphemeralCardRanker,
#if BUILDFLAG(IS_IOS) || BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kSegmentationSurveyPage,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

constexpr base::FeatureParam<bool> kSegmentationSurveyInternalsPage{
    &kSegmentationSurveyPage, "survey_internals_page", /*default_value=*/true};

BASE_FEATURE(kAndroidAppIntegrationModule, base::FEATURE_ENABLED_BY_DEFAULT);

constexpr base::FeatureParam<bool> kMaxAuxiliarySearchForceShow{
    &kAndroidAppIntegrationModule, "force_card_shown",
    /*default_value=*/false};

constexpr base::FeatureParam<int> kMaxAuxiliarySearchCardImpressions{
    &kAndroidAppIntegrationModule, "max_auxiliary_search_card_impressions",
    /*default_value=*/3};

BASE_FEATURE_PARAM(bool,
                   kAndroidAppIntegrationModuleShowThirdPartyCard,
                   &kAndroidAppIntegrationModule,
                   "show_third_party_card",
                   false);

BASE_FEATURE(kSegmentationPlatformFedCmUser,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kDefaultBrowserPromoPropensityModel,
             base::FEATURE_DISABLED_BY_DEFAULT);

constexpr base::FeatureParam<bool>
    kDefaultBrowserPromoPropensityModelLogModelResultAndShowPromo{
        &kDefaultBrowserPromoPropensityModel, "log_model_result_and_show_promo",
        false};

constexpr base::FeatureParam<double>
    kDefaultBrowserPromoPropensityModelScoreThreshold{
        &kDefaultBrowserPromoPropensityModel, "score_threshold", 0.8};

constexpr base::FeatureParam<int>
    kDefaultBrowserPromoPropensityModelExperimentCohort{
        &kDefaultBrowserPromoPropensityModel, "opportunity_experiment_cohort",
        1};

BASE_FEATURE(kDefaultBrowserMagicStackIos,
#if BUILDFLAG(IS_IOS)
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif

constexpr base::FeatureParam<int> kMaxDefaultBrowserMagicStackIosImpressions{
    &kDefaultBrowserMagicStackIos,
    "max_default_browser_magic_stack_ios_impressions",
    /*default_value=*/6};

BASE_FEATURE(kAndroidTipsNotifications, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAndroidTipsNotificationsV2, base::FEATURE_DISABLED_BY_DEFAULT);

constexpr base::FeatureParam<bool> kEcosystemLockIn{
    &kAndroidTipsNotificationsV2, "ecosystem_lock_in",
    /*default_value=*/false};

constexpr base::FeatureParam<bool> kUtilityAndOrganization{
    &kAndroidTipsNotificationsV2, "utility_and_organization",
    /*default_value=*/false};

constexpr base::FeatureParam<bool> kEnablePasswordAutofillTip{
    &kAndroidTipsNotificationsV2, "enable_password_autofill_tip",
    /*default_value=*/true};

constexpr base::FeatureParam<bool> kEnableSigninTip{
    &kAndroidTipsNotificationsV2, "enable_signin_tip",
    /*default_value=*/true};

constexpr base::FeatureParam<bool> kEnableCreateTabGroupsTip{
    &kAndroidTipsNotificationsV2, "enable_create_tab_groups_tip",
    /*default_value=*/true};

constexpr base::FeatureParam<bool> kEnableCustomizeMVTTip{
    &kAndroidTipsNotificationsV2, "enable_customize_mvt_tip",
    /*default_value=*/true};

constexpr base::FeatureParam<bool> kEnableRecentTabsTip{
    &kAndroidTipsNotificationsV2, "enable_recent_tabs_tip",
    /*default_value=*/true};

BASE_FEATURE_PARAM(int,
                   kAndroidTipsNotificationsV2CooldownDays,
                   &kAndroidTipsNotificationsV2,
                   "tips_opt_in_promo_cooldown_days",
                   7);

BASE_FEATURE_PARAM(int,
                   kAndroidTipsNotificationsV2MaxShowCount,
                   &kAndroidTipsNotificationsV2,
                   "max_tips_opt_in_promo_show_count",
                   2);

BASE_FEATURE(kMagicStackNTPThemeTipIos, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kMagicStackNTPCustomizationTipIos,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kMagicStackTipsNotificationTipIos,
             base::FEATURE_DISABLED_BY_DEFAULT);

const char kMagicStackNTPThemeTipIosActionableParam[] = "actionable_variation";
constexpr base::FeatureParam<bool> kMagicStackNTPThemeTipIosActionable{
    &kMagicStackNTPThemeTipIos, kMagicStackNTPThemeTipIosActionableParam,
    /*default_value=*/false};

const char kMagicStackNTPCustomizationTipIosActionableParam[] =
    "actionable_variation";
constexpr base::FeatureParam<bool> kMagicStackNTPCustomizationTipIosActionable{
    &kMagicStackNTPCustomizationTipIos,
    kMagicStackNTPCustomizationTipIosActionableParam,
    /*default_value=*/false};

const char kMagicStackTipsNotificationTipIosActionableParam[] =
    "actionable_variation";
constexpr base::FeatureParam<bool> kMagicStackTipsNotificationTipIosActionable{
    &kMagicStackTipsNotificationTipIos,
    kMagicStackTipsNotificationTipIosActionableParam,
    /*default_value=*/false};

bool IsMagicStackNTPThemeTipIosActionableEnabled() {
  return base::FeatureList::IsEnabled(kMagicStackNTPThemeTipIos) &&
         kMagicStackNTPThemeTipIosActionable.Get();
}

bool IsMagicStackNTPCustomizationTipIosActionableEnabled() {
  return base::FeatureList::IsEnabled(kMagicStackNTPCustomizationTipIos) &&
         kMagicStackNTPCustomizationTipIosActionable.Get();
}

bool IsMagicStackTipsNotificationTipIosActionableEnabled() {
  return base::FeatureList::IsEnabled(kMagicStackTipsNotificationTipIos) &&
         kMagicStackTipsNotificationTipIosActionable.Get();
}

BASE_FEATURE(kMagicStackGeminiTipIos, base::FEATURE_DISABLED_BY_DEFAULT);

const char kMagicStackGeminiTipIosSubheaderVariantParam[] = "subheader_variant";
constexpr base::FeatureParam<int> kMagicStackGeminiTipIosSubheaderVariant{
    &kMagicStackGeminiTipIos, kMagicStackGeminiTipIosSubheaderVariantParam,
    /*default_value=*/
    static_cast<int>(MagicStackGeminiTipSubheaderVariant::kValueInCUJs)};

MagicStackGeminiTipSubheaderVariant
GetMagicStackGeminiTipIosSubheaderVariant() {
  if (!base::FeatureList::IsEnabled(kMagicStackGeminiTipIos)) {
    return MagicStackGeminiTipSubheaderVariant::kValueInCUJs;
  }

  switch (kMagicStackGeminiTipIosSubheaderVariant.Get()) {
    case static_cast<int>(MagicStackGeminiTipSubheaderVariant::kTabSharing):
      return MagicStackGeminiTipSubheaderVariant::kTabSharing;
    case static_cast<int>(MagicStackGeminiTipSubheaderVariant::kMultiTab):
      return MagicStackGeminiTipSubheaderVariant::kMultiTab;
    case static_cast<int>(MagicStackGeminiTipSubheaderVariant::kValueInCUJs):
    default:
      return MagicStackGeminiTipSubheaderVariant::kValueInCUJs;
  }
}

}  // namespace segmentation_platform::features
