// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/safe_browsing/core/common/features.h"

#include <stddef.h>

#include <algorithm>
#include <utility>

#include "base/feature.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/user_metrics_action.h"
#include "base/system/sys_info.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "components/safe_browsing/buildflags.h"
#include "features.h"

namespace safe_browsing {
// Please define any new SafeBrowsing related features in this file, and add
// them to the ExperimentalFeaturesList below to start displaying their status
// on the chrome://safe-browsing page.
//
// These options group together non-empty lines, then sorts by the name
// of the feature in each block. It's recommended to keep all
// FeatureParams for a given Feature in the same group as as the Feature
// declaration.
//
// clang-format off
// keep-sorted start group_end_regex=^$ allow_yaml_lists=yes by_regex=["BASE_FEATURE\\(.*,"] skip_lines=2 newline_separated=true sticky_comments=false
// clang-format on

BASE_FEATURE(kAdSamplerTriggerFeature,
             "SafeBrowsingAdSamplerTrigger",
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAddWarningShownTSToClientSafeBrowsingReport,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kAntivirusTelemetryForDownloads,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAutoRevokeSuspiciousNotification,
             base::FEATURE_ENABLED_BY_DEFAULT);
constexpr base::FeatureParam<int>
    kAutoRevokeSuspiciousNotificationLookBackPeriod{
        &kAutoRevokeSuspiciousNotification, "LookBackPeriod",
        /*default_value=*/7};
constexpr base::FeatureParam<double>
    kAutoRevokeSuspiciousNotificationEngagementScoreCutOff{
        &kAutoRevokeSuspiciousNotification, "MaxEngagementScore",
        /*default_value=*/50.0};
constexpr base::FeatureParam<int>
    kAutoRevokeSuspiciousNotificationMinNotificationCount{
        &kAutoRevokeSuspiciousNotification, "MinNotificationCount",
        /*default_value=*/9};

BASE_FEATURE(kBundledSecuritySettings, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kBundledSecuritySettingsAskBeforeHttp,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kClientSideDetectionBypassTiers,
             base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<std::string> kClientSideDetectionBypassTiersList{
    &kClientSideDetectionBypassTiers, "ClientSideDetectionBypassTiersList",
    /*default_value=*/""};

BASE_FEATURE(kClientSideDetectionClipboardCopyApi,
#if BUILDFLAG(IS_IOS) || BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif
constexpr base::FeatureParam<double> kCsdClipboardCopyApiHCAcceptanceRate{
    &kClientSideDetectionClipboardCopyApi, "HCAcceptanceRate",
    /*default_value=*/1.0};
constexpr base::FeatureParam<double> kCsdClipboardCopyApiSampleRate{
    &kClientSideDetectionClipboardCopyApi, "SampleRate",
    /*default_value=*/1.0};
constexpr base::FeatureParam<int> kCsdClipboardCopyApiMaxLength{
    &kClientSideDetectionClipboardCopyApi, "MaxLength",
    /*default_value=*/1000};
constexpr base::FeatureParam<int> kCsdClipboardCopyApiMinLength{
    &kClientSideDetectionClipboardCopyApi, "MinLength",
    /*default_value=*/10};
const base::FeatureParam<bool> kCSDClipboardCopyApiProcessPayload{
    &kClientSideDetectionClipboardCopyApi, "ProcessPayload",
    /*default_value=*/true};
const base::FeatureParam<bool> kCSDClipboardCopyApiIncludeFullPayload{
    &kClientSideDetectionClipboardCopyApi, "IncludeFullPayload",
    /*default_value=*/true};
const base::FeatureParam<std::string> kCsdClipboardCopyApiLoaders{
    &kClientSideDetectionClipboardCopyApi, "Loaders",
    /*default_value=*/
    "curl,wget,invoke-webrequest,iwr,invoke-restmethod,irm,certutil,"
    "bitsadmin,echo,cat,finger,gc,nslookup"};
const base::FeatureParam<std::string> kCsdClipboardCopyApiRunners{
    &kClientSideDetectionClipboardCopyApi, "Runners",
    /*default_value=*/
    "powershell,cmd,invoke-expression,iex,bash,python,python3,perl,php,"
    "conhost,ssh,sftp,wt,zsh,%comspec%,[scriptblock],pwsh,rundll32"};
const base::FeatureParam<std::string> kCsdClipboardCopyApiRemoteRunners{
    &kClientSideDetectionClipboardCopyApi, "RemoteRunners",
    /*default_value=*/"mshta,[scriptblock]"};
const base::FeatureParam<std::string> kCsdClipboardCopyApiDecoders{
    &kClientSideDetectionClipboardCopyApi, "Decoders",
    /*default_value=*/"base64,base32,[convert],tr,-encodedcommand,-enc,-ec"};
const base::FeatureParam<bool> kCSDClipboardCopyApiSuspiciousTokenFilter{
    &kClientSideDetectionClipboardCopyApi, "SuspiciousTokenFilter",
    /*default_value=*/true};

BASE_FEATURE(kClientSideDetectionClipboardObfuscationSignals,
             base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<std::string>
    kCsdClipboardCopyApiAdditionalDelimiters{
        &kClientSideDetectionClipboardObfuscationSignals,
        "AdditionalDelimiters", /*default_value=*/"='&"};
constexpr base::FeatureParam<std::string> kCsdClipboardCopyApiLocators{
    &kClientSideDetectionClipboardObfuscationSignals, "Locators",
    /*default_value=*/"where,which"};
constexpr base::FeatureParam<int>
    kCsdClipboardCopyApiSubstringExpansionThreshold{
        &kClientSideDetectionClipboardObfuscationSignals,
        "SubstringExpansionThreshold", /*default_value=*/3};
constexpr base::FeatureParam<int>
    kCsdClipboardCopyApiVariableExpansionThreshold{
        &kClientSideDetectionClipboardObfuscationSignals,
        "VariableExpansionThreshold", /*default_value=*/3};

BASE_FEATURE(kClientSideDetectionCopyFromSurface,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kCsdCopyFromSurfaceTimeout,
                   &kClientSideDetectionCopyFromSurface,
                   base::Seconds(1));

BASE_FEATURE(kClientSideDetectionCreditCardForm,
             base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<double> kCsdCreditCardFormHCAcceptanceRate{
    &kClientSideDetectionCreditCardForm, "HCAcceptanceRate",
    /*default_value=*/1.0};
const base::FeatureParam<double> kCsdCreditCardFormSampleRate{
    &kClientSideDetectionCreditCardForm, "SampleRate",
    /*default_value=*/0.0};
const base::FeatureParam<int> kCsdCreditCardFormMaxUserVisit{
    &kClientSideDetectionCreditCardForm, "MaxUserVisit",
    /*default_value=*/1};
const base::FeatureParam<int> kCsdCreditCardFormUserVisitLookback{
    &kClientSideDetectionCreditCardForm, "UserVisitLookback",
    /*default_value=*/10};
const base::FeatureParam<bool> kCsdCreditCardFormEnableNewSiteFilter{
    &kClientSideDetectionCreditCardForm, "EnableNewSiteFilter",
    /*default_value=*/false};
const base::FeatureParam<bool> kCsdCreditCardFormEnableHeuristicFilter{
    &kClientSideDetectionCreditCardForm, "EnableHeuristicFilter",
    /*default_value=*/false};
const base::FeatureParam<bool> kCsdCreditCardFormEnableReferringAppFilter{
    &kClientSideDetectionCreditCardForm, "EnableReferringAppFilter",
    /*default_value=*/false};
const base::FeatureParam<bool> kCsdCreditCardFormEnableInteractionTrigger{
    &kClientSideDetectionCreditCardForm, "EnableInteractionTrigger",
    /*default_value=*/false};
const base::FeatureParam<bool> kCsdCreditCardFormEnableDetectionTrigger{
    &kClientSideDetectionCreditCardForm, "EnableDetectionTrigger",
    /*default_value=*/false};

BASE_FEATURE(kClientSideDetectionEnabledIos, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<bool> kCsdEnforceIos{&kClientSideDetectionEnabledIos,
                                              "CsdEnforceIos",
                                              /*default_value=*/false};

BASE_FEATURE(kClientSideDetectionForcedLlamaRedirectChainKillswitch,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kClientSideDetectionIframeInnerText,
             base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<int> kClientSideDetectionMaxIframesToExtract{
    &kClientSideDetectionIframeInnerText, "MaxIframesToExtract",
    /*default_value=*/10};
constexpr base::FeatureParam<base::TimeDelta>
    kClientSideDetectionIframeInnerTextTimeout{
        &kClientSideDetectionIframeInnerText, "Timeout",
        /*default_value=*/base::Milliseconds(100)};

BASE_FEATURE(kClientSideDetectionImageEmbeddingMatch,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif
const base::FeatureParam<bool> kCsdImageEmbeddingMatchWithIntelligentScan{
    &kClientSideDetectionImageEmbeddingMatch,
    "CsdImageEmbeddingMatchWithIntelligentScan", /*default_value=*/true};

BASE_FEATURE(kClientSideDetectionIncludeTitleInInnerText,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kClientSideDetectionKeyboardLockUniformPageDelay,
             base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<int> kCsdKeyboardLockUniformPageDelayDurationMs{
    &kClientSideDetectionKeyboardLockUniformPageDelay, "DelayDurationMs",
    /*default_value=*/500};
constexpr base::FeatureParam<int> kCsdKeyboardLockUniformPageMaxRetries{
    &kClientSideDetectionKeyboardLockUniformPageDelay, "MaxRetries",
    /*default_value=*/3};
constexpr base::FeatureParam<int> kCsdKeyboardLockUniformPageMaxColorRange{
    &kClientSideDetectionKeyboardLockUniformPageDelay, "MaxColorRange",
    /*default_value=*/10};

BASE_FEATURE(kClientSideDetectionKillswitch, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kClientSideDetectionLocalResourceCheckFix,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kClientSideDetectionNewObservers,
             base::FEATURE_ENABLED_BY_DEFAULT);
constexpr base::FeatureParam<double> kCsdClassificationDelay{
    &kClientSideDetectionNewObservers, "ClassificationDelay", 0.0};

BASE_FEATURE(kClientSideDetectionOnlyESBClassification,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kClientSideDetectionRedirectChainKillswitch,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kClientSideDetectionRetryLimit, base::FEATURE_ENABLED_BY_DEFAULT);
constexpr base::FeatureParam<int> kClientSideDetectionRetryLimitTime{
    &kClientSideDetectionRetryLimit, /*name=*/"RetryTimeMax",
    /*default_value=*/15};

BASE_FEATURE(kClientSideDetectionScamDetectionRequestWithUrl,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kClientSideDetectionScamScore, base::FEATURE_ENABLED_BY_DEFAULT);

#if !BUILDFLAG(IS_IOS)
BASE_FEATURE(kClientSideDetectionSecondForceRequestWithDelay,
             base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<int> kCsdForceRequestDelayMs{
    &kClientSideDetectionSecondForceRequestWithDelay, "RequestDelayMs", 2000};
constexpr base::FeatureParam<bool>
    kCsdForceRequestSkipSecondPingIfInnerTextUnchanged{
        &kClientSideDetectionSecondForceRequestWithDelay,
        "SkipIfInnerTextUnchanged", true};
#endif

#if BUILDFLAG(IS_IOS)
BASE_FEATURE(kClientSideDetectionServerModelForScamDetectionIos,
             base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<int>
    kClientSideDetectionServerModelMaxScansPerDayIos{
        &kClientSideDetectionServerModelForScamDetectionIos,
        "MaxIntelligentScansPerDayIos",
        /*default_value=*/5};
#endif

BASE_FEATURE(kClientSideDetectionServerModelMultimodal,
             base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<bool>
    kClientSideDetectionServerModelMultimodalExcludeLowEndDevices{
        &kClientSideDetectionServerModelMultimodal, "ExcludeLowEndDevices",
        /*default_value=*/true};
constexpr base::FeatureParam<int>
    kClientSideDetectionServerModelMultimodalMaxScreenshotBytes{
        &kClientSideDetectionServerModelMultimodal, "MaxScreenshotBytes",
        /*default_value=*/2 * 1024 * 1024};
constexpr base::FeatureParam<base::TimeDelta>
    kClientSideDetectionServerModelMultimodalCopyFromSurfaceTimeout{
        &kClientSideDetectionServerModelMultimodal, "CopyFromSurfaceTimeout",
        /*default_value=*/base::Seconds(1)};

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kClientSideDetectionServerModelRolloutAndroid,
             base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<int>
    kClientSideDetectionServerModelRolloutVersionAndroid{
        &kClientSideDetectionServerModelRolloutAndroid, "ModelVersion",
        /*default_value=*/1000};
#endif

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
BASE_FEATURE(kClientSideDetectionServerModelRolloutDesktop,
             base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<int>
    kClientSideDetectionServerModelRolloutVersionDesktop{
        &kClientSideDetectionServerModelRolloutDesktop, "ModelVersion",
        /*default_value=*/1000};
#endif

#if BUILDFLAG(IS_IOS)
BASE_FEATURE(kClientSideDetectionServerModelRolloutIos,
             base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<int>
    kClientSideDetectionServerModelRolloutVersionIos{
        &kClientSideDetectionServerModelRolloutIos, "ModelVersion",
        /*default_value=*/1000};
#endif

BASE_FEATURE(kClientSideDetectionSkipErrorPage,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kClientSideDetectionTierSystem, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kClientSideDetectionTrickToBill, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kConditionalImageResize, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kCreateNotificationsAcceptedClientSafeBrowsingReports,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCreateWarningShownClientSafeBrowsingReports,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDlpRegionalizedEndpoints, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDownloadWarningSurvey, base::FEATURE_DISABLED_BY_DEFAULT);
// A default value of -1 indicates configuration error.
constexpr base::FeatureParam<int> kDownloadWarningSurveyType{
    &kDownloadWarningSurvey, "survey_type", -1};
constexpr base::FeatureParam<int> kDownloadWarningSurveyIgnoreDelaySeconds{
    &kDownloadWarningSurvey, "ignore_delay_seconds", 300};

BASE_FEATURE(kEnableBlockV8OptimizerOnUnfamiliarSitesForEsbClients,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(bool,
                   kEsbDryRun,
                   &kEnableBlockV8OptimizerOnUnfamiliarSitesForEsbClients,
                   false);
BASE_FEATURE_PARAM(int,
                   kEsbMinSiteEngagementScore,
                   &kEnableBlockV8OptimizerOnUnfamiliarSitesForEsbClients,
                   10);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kEsbMinAgeOfInitialVisit,
                   &kEnableBlockV8OptimizerOnUnfamiliarSitesForEsbClients,
                   base::Hours(24));

BASE_FEATURE(kEnhancedFieldsForSecOps,
#if BUILDFLAG(IS_IOS) || BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif

BASE_FEATURE(kEnhancedSafeBrowsingPromo,
#if BUILDFLAG(IS_IOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kEnterpriseFileSystemAccessDeepScan,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kEnterprisePasswordReuseUiRefresh,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kEnterpriseRealTimeUrlCheckNewUrl,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kEnterpriseRealTimeUrlCheckUrlSkiplist,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kEsbAsASyncedSetting, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kExtendedReportingRemovePrefDependency,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionBlocklistSkipNetworkQuery,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionTelemetryConfiguration,
             "SafeBrowsingExtensionTelemetryConfiguration",
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionTelemetryEnterpriseShortReportingInterval,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionTelemetrySearchHijackingSignal,
             "SafeBrowsingExtensionTelemetrySearchHijackingSignal",
             base::FEATURE_ENABLED_BY_DEFAULT);
constexpr base::FeatureParam<int>
    kExtensionTelemetrySearchHijackingSignalHeuristicCheckIntervalSeconds{
        &kExtensionTelemetrySearchHijackingSignal,
        "HeuristicCheckIntervalSeconds", 28800 /* 8 hours */};
constexpr base::FeatureParam<int>
    kExtensionTelemetrySearchHijackingSignalHeuristicThreshold{
        &kExtensionTelemetrySearchHijackingSignal, "HeuristicThreshold", 2};

BASE_FEATURE(kGeminiAntiscamProtectionForMetricsCollection,
             base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<double>
    kGeminiAntiscamProtectionMinScamScoreLogPageContent{
        &kGeminiAntiscamProtectionForMetricsCollection,
        "GeminiAntiscamProtectionMinScamScoreLogPageContent",
        /*default_value=*/0.5};

BASE_FEATURE(kGlobalCacheListForGatingNotificationProtections,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGooglePlayProtectInApkTelemetry,
             "SafeBrowsingGooglePlayProtectInApkTelemetry",
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGooglePlayProtectReducesWarnings,
             "SafeBrowsingGooglePlayProtectReducesWarnings",
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGoogleStandardDeviceBoundSessionCredentials,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kHashPrefixRealTimeLookups,
             "SafeBrowsingHashPrefixRealTimeLookups",
             base::FEATURE_ENABLED_BY_DEFAULT);
constexpr base::FeatureParam<std::string> kHashPrefixRealTimeLookupsRelayUrl{
    &kHashPrefixRealTimeLookups,
    "SafeBrowsingHashPrefixRealTimeLookupsRelayUrl",
    /*default_value=*/
    "https://ohttp-relay-safebrowsing-chrome.google.fastly-edge.com/"};
constexpr base::FeatureParam<std::string> kHashPrefixRealTimeLookupsKeyFetchUrl{
    &kHashPrefixRealTimeLookups,
    "SafeBrowsingHashPrefixRealTimeLookupsKeyFetchUrl",
    /*default_value=*/
    "https://www.gstatic.com/ohttp_gateway/hpke_public_keys/v1/sbc_prod"};
constexpr base::FeatureParam<std::string>
    kHashPrefixRealTimeLookupsKeyFetchKeyTypeHeader{
        &kHashPrefixRealTimeLookups,
        "SafeBrowsingHashPrefixRealTimeLookupsKeyFetchKeyTypeHeader",
        /*default_value=*/
        "X-OhttpPublickey-Fst"};
constexpr base::FeatureParam<std::string>
    kHashPrefixRealTimeLookupsKeyFetchCustomHeader{
        &kHashPrefixRealTimeLookups,
        "SafeBrowsingHashPrefixRealTimeLookupsKeyFetchCustomHeader",
        /*default_value=*/""};

BASE_FEATURE(kHashPrefixRealTimeLookupsOhttpKeyServiceForEsb,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kHashPrefixRealTimeLookupsOnIncognitoAndGuest,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kHashPrefixRealTimeLookupsSamplePing,
             "SafeBrowsingHashPrefixRealTimeLookupsSamplePing",
             base::FEATURE_ENABLED_BY_DEFAULT);
constexpr base::FeatureParam<int> kHashPrefixRealTimeLookupsSampleRate{
    &kHashPrefixRealTimeLookupsSamplePing,
    "HashPrefixRealTimeLookupsSampleRate", /*default_value=*/5};

BASE_FEATURE(kLocalListsUseSBv5,
             "SafeBrowsingLocalListsUseSBv5",
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kMigrateToBlockV8OptimizerOnUnfamiliarSites,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(
    int,
    kMigrateToBlockV8OptimizerOnUnfamiliarSitesMinSiteEngagementScore,
    &kMigrateToBlockV8OptimizerOnUnfamiliarSites,
    10);
BASE_FEATURE_PARAM(
    base::TimeDelta,
    kMigrateToBlockV8OptimizerOnUnfamiliarSitesMinAgeOfInitialVisit,
    &kMigrateToBlockV8OptimizerOnUnfamiliarSites,
    base::Hours(24));
BASE_FEATURE_PARAM(bool,
                   kMigrateToBlockV8OptimizerOnUnfamiliarSitesDryRun,
                   &kMigrateToBlockV8OptimizerOnUnfamiliarSites,
                   false);

BASE_FEATURE(kNoticeQueueForEsb, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kNotificationTelemetry, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPrioritizeSafeBrowsingNavigationCallbacks,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kProactivePasswordProtection, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<double> kCsdProactivePasswordProtectionSampleRate{
    &kProactivePasswordProtection, "CsdProactivePasswordProtectionSampleRate",
    0.0};

BASE_FEATURE(kRedWarningSurvey, base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<std::string> kRedWarningSurveyTriggerId{
    &kRedWarningSurvey, "RedWarningSurveyTriggerId", /*default_value=*/""};
constexpr base::FeatureParam<std::string> kRedWarningSurveyReportTypeFilter{
    &kRedWarningSurvey, "RedWarningSurveyReportTypeFilter",
    /*default_value=*/
    "URL_PHISHING,URL_MALWARE,URL_UNWANTED,URL_CLIENT_SIDE_PHISHING"};
constexpr base::FeatureParam<std::string> kRedWarningSurveyDidProceedFilter{
    &kRedWarningSurvey, "RedWarningSurveyDidProceedFilter",
    /*default_value=*/"TRUE,FALSE"};

BASE_FEATURE(kRedWarningSurveyAndroid, base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<std::string> kRedWarningSurveyAndroidTriggerId{
    &kRedWarningSurveyAndroid, "RedWarningSurveyAndroidTriggerId",
    /*default_value=*/""};
constexpr base::FeatureParam<std::string>
    kRedWarningSurveyAndroidProceedTriggerId{
        &kRedWarningSurveyAndroid, "RedWarningSurveyAndroidProceedTriggerId",
        /*default_value=*/""};
constexpr base::FeatureParam<std::string> kRedWarningSurveyAndroidHeedTriggerId{
    &kRedWarningSurveyAndroid, "RedWarningSurveyAndroidHeedTriggerId",
    /*default_value=*/""};

BASE_FEATURE(kRelaunchNotificationForAdvancedProtection,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kReportNotificationContentDetectionData,
             base::FEATURE_ENABLED_BY_DEFAULT);
constexpr base::FeatureParam<int> kReportNotificationContentDetectionDataRate{
    &kReportNotificationContentDetectionData,
    "ReportNotificationContentDetectionDataRate",
    /*default_value=*/100};

BASE_FEATURE(kRustPhishingModelSetter, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSafeBrowsingDailyPhishingReportsLimit,
             base::FEATURE_ENABLED_BY_DEFAULT);
constexpr base::FeatureParam<int> kSafeBrowsingDailyPhishingReportsLimitESB{
    &kSafeBrowsingDailyPhishingReportsLimit,
    /*name=*/"kMaxReportsPerIntervalESB", /*default_value=*/10};

BASE_FEATURE(kSafeBrowsingDeleteUnusedStores, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSafeBrowsingNoProtectionSuppressWarnings,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSafeBrowsingNoProtectionTemporary,
             base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<int>
    kSafeBrowsingNoProtectionTemporaryDurationInSeconds{
        &kSafeBrowsingNoProtectionTemporary, "duration_seconds",
        /*default_value=*/0};

BASE_FEATURE(kSafeBrowsingRetainSameOriginAsyncCheck,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSafeBrowsingRetainSameOriginAsyncQueries,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSafeBrowsingRustDmgParser, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSafeBrowsingWaitForDnsForRealTimeLookup,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(base::TimeDelta,
                   kSafeBrowsingWaitForDnsTimeout,
                   &kSafeBrowsingWaitForDnsForRealTimeLookup,
                   base::Milliseconds(500));

BASE_FEATURE(kSavePasswordHashFromProfilePicker,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kShowManualNotificationRevocationsSafetyHub,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kShowUrlsInV5GetHashLookupsWebUI,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kShowWarningsForSuspiciousNotifications,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);
constexpr base::FeatureParam<int>
    kShowWarningsForSuspiciousNotificationsScoreThreshold{
        &kShowWarningsForSuspiciousNotifications,
        "ShowWarningsForSuspiciousNotificationsScoreThreshold",
        /*default_value=*/90};
constexpr base::FeatureParam<bool>
    kShowWarningsForSuspiciousNotificationsShouldSwapButtons{
        &kShowWarningsForSuspiciousNotifications,
        "ShowWarningsForSuspiciousNotificationsShouldSwapButtons",
        /*default_value=*/false};

BASE_FEATURE(kSkipImageClassificationScoringForNonPageLoadTriggers,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSuspiciousSiteTriggerQuotaFeature,
             "SafeBrowsingSuspiciousSiteTriggerQuota",
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSuspiciousSiteWarningPersistOnNonHttpNavigation,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kSuspiciousSiteWarningSurvey, base::FEATURE_DISABLED_BY_DEFAULT);
constexpr base::FeatureParam<std::string> kSuspiciousSiteWarningSurveyTriggerId{
    &kSuspiciousSiteWarningSurvey, "SuspiciousSiteWarningSurveyTriggerId",
    /*default_value=*/""};
constexpr base::FeatureParam<std::string>
    kSuspiciousSiteWarningSurveyProceedTriggerId{
        &kSuspiciousSiteWarningSurvey,
        "SuspiciousSiteWarningSurveyProceedTriggerId",
#if BUILDFLAG(IS_ANDROID)
        /*default_value=*/"HguD8vrc50tK1KeaPYj0R37AzmWa"
#else
        /*default_value=*/"qKoRRzn180ugnJ3q1cK0WX7PXscX"
#endif
    };
constexpr base::FeatureParam<std::string>
    kSuspiciousSiteWarningSurveyHeedTriggerId{
        &kSuspiciousSiteWarningSurvey,
        "SuspiciousSiteWarningSurveyHeedTriggerId",
#if BUILDFLAG(IS_ANDROID)
        /*default_value=*/"LZD24fmuf0tK1KeaPYj0Z79hw2qC"
#else
        /*default_value=*/"BjcqKTVFY0ugnJ3q1cK0VD1dNzUU"
#endif
    };

BASE_FEATURE(kSuspiciousSiteWarnings, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kTailoredSecurityIntegration, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kThreatDomDetailsTagAndAttributeFeature,
             "ThreatDomDetailsTagAttributes",
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kVisualFeaturesSizes, base::FEATURE_DISABLED_BY_DEFAULT);

// keep-sorted end

// Returns the list of the experimental features that are enabled or disabled,
// as part of currently running Safe Browsing experiments.
base::ListValue GetFeatureStatusList() {
  // List of Safe Browsing feature that should be listed on
  // chrome://safe-browsing. Features should be listed in alphabetical order.
  const base::Feature* kExperimentalFeatures[] = {
      // keep-sorted start
      &kAutoRevokeSuspiciousNotification,
      &kBundledSecuritySettings,
      &kBundledSecuritySettingsAskBeforeHttp,
      &kClientSideDetectionClipboardCopyApi,
      &kClientSideDetectionClipboardObfuscationSignals,
      &kClientSideDetectionCopyFromSurface,
      &kClientSideDetectionEnabledIos,
      &kClientSideDetectionForcedLlamaRedirectChainKillswitch,
      &kClientSideDetectionIframeInnerText,
      &kClientSideDetectionImageEmbeddingMatch,
      &kClientSideDetectionIncludeTitleInInnerText,
      &kClientSideDetectionKeyboardLockUniformPageDelay,
      &kClientSideDetectionKillswitch,
      &kClientSideDetectionLocalResourceCheckFix,
      &kClientSideDetectionRedirectChainKillswitch,
      &kCreateNotificationsAcceptedClientSafeBrowsingReports,
      &kDlpRegionalizedEndpoints,
      &kEnhancedFieldsForSecOps,
      &kEnhancedSafeBrowsingPromo,
      &kEnterprisePasswordReuseUiRefresh,
      &kEnterpriseRealTimeUrlCheckUrlSkiplist,
      &kEsbAsASyncedSetting,
      &kExtensionBlocklistSkipNetworkQuery,
      &kHashPrefixRealTimeLookups,
      &kHashPrefixRealTimeLookupsOhttpKeyServiceForEsb,
      &kHashPrefixRealTimeLookupsOnIncognitoAndGuest,
      &kLocalListsUseSBv5,
      &kProactivePasswordProtection,
      &kReportNotificationContentDetectionData,
      &kRustPhishingModelSetter,
      &kSafeBrowsingDeleteUnusedStores,
      &kSafeBrowsingNoProtectionSuppressWarnings,
      &kSafeBrowsingNoProtectionTemporary,
      &kSafeBrowsingRetainSameOriginAsyncCheck,
      &kSafeBrowsingRetainSameOriginAsyncQueries,
      &kSafeBrowsingRustDmgParser,
      &kSafeBrowsingWaitForDnsForRealTimeLookup,
      &kShowManualNotificationRevocationsSafetyHub,
      &kShowUrlsInV5GetHashLookupsWebUI,
      &kShowWarningsForSuspiciousNotifications,
      &kSuspiciousSiteTriggerQuotaFeature,
      &kTailoredSecurityIntegration,
      &kVisualFeaturesSizes,
      // keep-sorted end
  };

  base::ListValue param_list;
  for (const base::Feature* feature : kExperimentalFeatures) {
    param_list.Append(feature->name);
    if (base::FeatureList::IsEnabled(*feature)) {
      param_list.Append("Enabled");
    } else {
      param_list.Append("Disabled");
    }
  }
#if !BUILDFLAG(IS_IOS)
  param_list.Append(kClientSideDetectionSecondForceRequestWithDelay.name);
  param_list.Append(base::FeatureList::IsEnabled(
                        kClientSideDetectionSecondForceRequestWithDelay)
                        ? "Enabled"
                        : "Disabled");
#endif

  // Manually add experimental features that we want param values for.
  param_list.Append(kCsdEnforceIos.Get());
  param_list.Append(kCsdEnforceIos.name);
  param_list.Append(kCsdProactivePasswordProtectionSampleRate.Get());
  param_list.Append(kCsdProactivePasswordProtectionSampleRate.name);
  param_list.Append(kHashPrefixRealTimeLookupsRelayUrl.Get());
  param_list.Append(kHashPrefixRealTimeLookupsRelayUrl.name);
  param_list.Append(kHashPrefixRealTimeLookupsKeyFetchUrl.Get());
  param_list.Append(kHashPrefixRealTimeLookupsKeyFetchUrl.name);

  return param_list;
}

}  // namespace safe_browsing
