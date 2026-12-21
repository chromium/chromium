// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/public/provider_features.h"

#include <string>

#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/strings/string_split.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "pdf/buildflags.h"

namespace features {

BASE_FEATURE(kGlicExperimentalTriggering,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);
glic::GlicExperimentalTriggeringFeatureParams
PopulateExperimentalTriggeringFeatureParams(const base::Feature& feature) {
  glic::GlicExperimentalTriggeringFeatureParams params;
  params.opt_in_url = base::GetFieldTrialParamByFeatureAsString(
      feature, kGlicExperimentalTriggeringOptInUrlParam, params.opt_in_url);
  params.load_timeout = base::GetFieldTrialParamByFeatureAsTimeDelta(
      feature, kGlicExperimentalTriggeringLoadTimeoutParam,
      params.load_timeout);
  return params;
}

// Default-enabled platforms: all (killswitch; gated by
// kGlicExperimentalTriggering).
BASE_FEATURE(kGlicExperimentalTriggeringScreenshot,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(ENABLE_PDF)
BASE_FEATURE(kPdfGlicSummarize, base::FEATURE_DISABLED_BY_DEFAULT);
glic::GlicPdfSummarizeFeatureParams PopulatePdfSummarizeFeatureParams(
    const base::Feature& feature) {
  glic::GlicPdfSummarizeFeatureParams defaults;
  return {
      .use_long_button_text = base::GetFieldTrialParamByFeatureAsBool(
          feature, kPdfGlicSummarizeUseLongButtonTextParam,
          defaults.use_long_button_text),
  };
}
#endif  // BUILDFLAG(ENABLE_PDF)

BASE_FEATURE(kGlicSelectionPrompt, base::FEATURE_DISABLED_BY_DEFAULT);
glic::GlicSelectionInlineCueFeatureParams
PopulateSelectionInlineCueFeatureParams(const base::Feature& feature) {
  glic::GlicSelectionInlineCueFeatureParams params;
  params.show_copy_buttons = base::GetFieldTrialParamByFeatureAsBool(
      feature, kGlicSelectionShowCopyButtonsParam, params.show_copy_buttons);
  params.auto_send_prompt = base::GetFieldTrialParamByFeatureAsBool(
      feature, kGlicSelectionAutoSendPromptParam, params.auto_send_prompt);
  params.cta = base::GetFieldTrialParamByFeatureAsString(
      feature, kGlicSelectionCtaParam, params.cta);
  std::string sites_str = base::GetFieldTrialParamByFeatureAsString(
      feature, kGlicSelectionDefaultBlockedSitesParam, "");
  params.default_blocked_sites = base::flat_set<std::string>(base::SplitString(
      sites_str, ",", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY));
  return params;
}

BASE_FEATURE(kGlicSelectionSmallChip, base::FEATURE_DISABLED_BY_DEFAULT);
glic::GlicSelectionSmallChipFeatureParams
PopulateSelectionSmallChipFeatureParams(const base::Feature& feature) {
  glic::GlicSelectionSmallChipFeatureParams params;
  params.on_top = base::GetFieldTrialParamByFeatureAsBool(
      feature, kGlicSelectionSmallChipOnTopParam, params.on_top);
  return params;
}

BASE_FEATURE(kGlicTextSelectionContextMenu,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);
glic::GlicTextSelectionContextMenuFeatureParams
PopulateTextSelectionContextMenuFeatureParams(const base::Feature& feature) {
  glic::GlicTextSelectionContextMenuFeatureParams params;
  params.message_first_fre = base::GetFieldTrialParamByFeatureAsBool(
      feature, kGlicTextSelectionContextMenuMessageFirstFreParam,
      params.message_first_fre);
  params.auto_submit = base::GetFieldTrialParamByFeatureAsBool(
      feature, kGlicTextSelectionContextMenuAutoSubmitParam,
      params.auto_submit);
  return params;
}

BASE_FEATURE(kGlicContextMenu,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);
glic::GlicContextMenuFeatureParams PopulateContextMenuFeatureParams(
    const base::Feature& feature) {
  glic::GlicContextMenuFeatureParams params;
  params.variant = base::GetFieldTrialParamByFeatureAsString(
      feature, kGlicContextMenuVariantParam, params.variant);
  return params;
}

BASE_FEATURE(kGlicCaptureRegion,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kFirstRunFeatureShowcaseGeminiStep,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

BASE_FEATURE(kGlicMarketingAutoOpen, base::FEATURE_ENABLED_BY_DEFAULT);
glic::GlicMarketingAutoOpenFeatureParams PopulateMarketingAutoOpenFeatureParams(
    const base::Feature& feature) {
  static constexpr char kDefaultAllowlistedUrls[] =
#if BUILDFLAG(IS_ANDROID)
      "https://www.google.com/chrome/ai-innovations/gemini-in-chrome/,"
      "https://www.google.com/chrome/campaigns/gic-on-android/";
#else
      "";
#endif
  glic::GlicMarketingAutoOpenFeatureParams params;
  params.allowlisted_urls = base::GetFieldTrialParamByFeatureAsString(
      feature, kGlicMarketingAutoOpenAllowlistedUrlsParam,
      kDefaultAllowlistedUrls);
  params.max_impressions = base::GetFieldTrialParamByFeatureAsInt(
      feature, kGlicMarketingAutoOpenMaxImpressionsParam,
      params.max_impressions);
  return params;
}

BASE_FEATURE(kIndigoOpenGlic, base::FEATURE_DISABLED_BY_DEFAULT);
glic::GlicIndigoFeatureParams PopulateIndigoFeatureParams(
    const base::Feature& feature) {
  glic::GlicIndigoFeatureParams params;
  params.prompt = base::GetFieldTrialParamByFeatureAsString(
      feature, kIndigoGlicPromptParam, params.prompt);
  params.prompt_key = base::GetFieldTrialParamByFeatureAsString(
      feature, kIndigoGlicPromptKeyParam, params.prompt_key);
  params.skill_id = base::GetFieldTrialParamByFeatureAsString(
      feature, kIndigoGlicSkillIdParam, params.skill_id);
  params.trigger_delay = base::GetFieldTrialParamByFeatureAsTimeDelta(
      feature, kIndigoGlicTriggerDelayParam, params.trigger_delay);
  return params;
}

// TODO(crbug.com/588592255): Enable on Android once CreateAiOverlayTools is
// supported.
BASE_FEATURE(kGlicDynamicChromeTools,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

// Default-enabled platforms: all (pins daisy-chained tabs on bind for GEiC
// across desktop and Android after fixing sign-in tab daisy-chaining).
BASE_FEATURE(kGeicPinOnBind, base::FEATURE_ENABLED_BY_DEFAULT);

// Default-enabled platforms: all (kill switch for the modal Drive picker; only
// desktop advertises the capability, so this has no effect on Android).
BASE_FEATURE(kGlicDrivePicker, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicShareImage, base::FEATURE_DISABLED_BY_DEFAULT);

// When off, disables both live mode and the glic floating panel.
BASE_FEATURE(kGlicLiveMode,
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_LINUX)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kGlicActivityHub, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kGeicActivityHub, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicNetworkWarmup, base::FEATURE_DISABLED_BY_DEFAULT);
glic::GlicNetworkWarmupFeatureParams PopulateNetworkWarmupFeatureParams(
    const base::Feature& feature) {
  if (!base::FeatureList::IsEnabled(feature)) {
    return {};
  }
  glic::GlicNetworkWarmupFeatureParams params;
  params.enabled = true;
  params.interval = base::GetFieldTrialParamByFeatureAsTimeDelta(
      feature, kGlicNetworkWarmupIntervalParam, params.interval);
  params.startup_delay = base::GetFieldTrialParamByFeatureAsTimeDelta(
      feature, kGlicNetworkWarmupStartupDelayParam, params.startup_delay);
  params.allow_cellular = base::GetFieldTrialParamByFeatureAsBool(
      feature, kGlicNetworkWarmupAllowCellularParam, params.allow_cellular);
  params.allow_without_fre = base::GetFieldTrialParamByFeatureAsBool(
      feature, kGlicNetworkWarmupAllowWithoutFreParam,
      params.allow_without_fre);
  params.use_performance_manager = base::GetFieldTrialParamByFeatureAsBool(
      feature, kGlicNetworkWarmupUsePerformanceManagerParam,
      params.use_performance_manager);
  return params;
}

BASE_FEATURE(kGlicWakeTransportSession, base::FEATURE_DISABLED_BY_DEFAULT);
}  // namespace features
