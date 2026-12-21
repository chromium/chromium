// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_PUBLIC_PROVIDER_FEATURES_H_
#define CHROME_BROWSER_GLIC_PUBLIC_PROVIDER_FEATURES_H_

#include "base/feature_list.h"
#include "build/build_config.h"
#include "pdf/buildflags.h"

// Feature flags and parameters whose availability depends on the Glic provider.
// Production code must query `GlicProviderSpec` instead; only the spec,
// `public_feature_access.cc`, tests, and flag registration may include this
// file.

namespace glic {
struct GlicContextMenuFeatureParams;
struct GlicExperimentalTriggeringFeatureParams;
struct GlicIndigoFeatureParams;
struct GlicMarketingAutoOpenFeatureParams;
struct GlicNetworkWarmupFeatureParams;
struct GlicPdfSummarizeFeatureParams;
struct GlicSelectionInlineCueFeatureParams;
struct GlicSelectionSmallChipFeatureParams;
struct GlicTextSelectionContextMenuFeatureParams;
}  // namespace glic

namespace features {

// Experimental triggering ("Spark"). See GlicFeature::kExperimentalTriggering.
BASE_DECLARE_FEATURE(kGlicExperimentalTriggering);
inline constexpr char kGlicExperimentalTriggeringOptInUrlParam[] =
    "glic-experimental-triggering-opt-in-url";
inline constexpr char kGlicExperimentalTriggeringLoadTimeoutParam[] =
    "glic-experimental-triggering-load-timeout";
glic::GlicExperimentalTriggeringFeatureParams
PopulateExperimentalTriggeringFeatureParams(const base::Feature& feature);

// Screenshots for experimental triggering. See
// GlicFeature::kExperimentalTriggeringScreenshot.
BASE_DECLARE_FEATURE(kGlicExperimentalTriggeringScreenshot);

#if BUILDFLAG(ENABLE_PDF)
// The PDF viewer's summarize button and its API. See
// GlicFeature::kPdfSummarize.
BASE_DECLARE_FEATURE(kPdfGlicSummarize);
inline constexpr char kPdfGlicSummarizeUseLongButtonTextParam[] =
    "use_long_button_text";
glic::GlicPdfSummarizeFeatureParams PopulatePdfSummarizeFeatureParams(
    const base::Feature& feature);
#endif  // BUILDFLAG(ENABLE_PDF)

// The inline cue shown for text selections. See
// GlicFeature::kSelectionInlineCue.
BASE_DECLARE_FEATURE(kGlicSelectionPrompt);
inline constexpr char kGlicSelectionShowCopyButtonsParam[] =
    "show_copy_buttons";
inline constexpr char kGlicSelectionAutoSendPromptParam[] = "auto_send_prompt";
inline constexpr char kGlicSelectionCtaParam[] = "cta";
inline constexpr char kGlicSelectionDefaultBlockedSitesParam[] =
    "GlicSelectionDefaultBlockedSites";
glic::GlicSelectionInlineCueFeatureParams
PopulateSelectionInlineCueFeatureParams(const base::Feature& feature);

// The small-chip text selection inline cue. See
// `GlicFeature::kSelectionSmallChip`.
BASE_DECLARE_FEATURE(kGlicSelectionSmallChip);
inline constexpr char kGlicSelectionSmallChipOnTopParam[] = "on_top";
glic::GlicSelectionSmallChipFeatureParams
PopulateSelectionSmallChipFeatureParams(const base::Feature& feature);

// The contextual menu entry shown for text selections. See
// GlicFeature::kTextSelectionContextMenu.
BASE_DECLARE_FEATURE(kGlicTextSelectionContextMenu);
inline constexpr char kGlicTextSelectionContextMenuMessageFirstFreParam[] =
    "message_first_fre";
inline constexpr char kGlicTextSelectionContextMenuAutoSubmitParam[] =
    "auto_submit";
glic::GlicTextSelectionContextMenuFeatureParams
PopulateTextSelectionContextMenuFeatureParams(const base::Feature& feature);

// The "Ask Gemini" item in the page context menu. External code reaches the
// flag only through `public_feature_access.h`. See `GlicFeature::kContextMenu`.
BASE_DECLARE_FEATURE(kGlicContextMenu);
inline constexpr char kGlicContextMenuVariantParam[] = "variant";
glic::GlicContextMenuFeatureParams PopulateContextMenuFeatureParams(
    const base::Feature& feature);

// Capturing a page region via the region selection overlay. See
// GlicFeature::kCaptureRegion.
BASE_DECLARE_FEATURE(kGlicCaptureRegion);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// The Gemini step of the first run feature showcase. This feature is a no-op
// unless the first run desktop revamp is enabled. See
// GlicFeature::kFirstRunShowcase.
//
// Note: This flag can be bypassed via the command line switch
// --force-fre-feature-showcase-steps (which should be used only for testing).
BASE_DECLARE_FEATURE(kFirstRunFeatureShowcaseGeminiStep);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

// Auto-opening Glic on allowlisted marketing pages. See
// GlicFeature::kMarketingAutoOpen.
BASE_DECLARE_FEATURE(kGlicMarketingAutoOpen);
inline constexpr char kGlicMarketingAutoOpenAllowlistedUrlsParam[] =
    "allowlisted_urls";
inline constexpr char kGlicMarketingAutoOpenMaxImpressionsParam[] =
    "max_impressions";
glic::GlicMarketingAutoOpenFeatureParams PopulateMarketingAutoOpenFeatureParams(
    const base::Feature& feature);

// Opening Glic from the Indigo page action. See GlicFeature::kIndigoOpenGlic.
BASE_DECLARE_FEATURE(kIndigoOpenGlic);
inline constexpr char kIndigoGlicPromptParam[] = "indigo_glic_prompt";
inline constexpr char kIndigoGlicPromptKeyParam[] = "indigo_glic_prompt_key";
inline constexpr char kIndigoGlicSkillIdParam[] = "indigo_glic_skill_id";
inline constexpr char kIndigoGlicTriggerDelayParam[] =
    "indigo_glic_trigger_delay";
glic::GlicIndigoFeatureParams PopulateIndigoFeatureParams(
    const base::Feature& feature);

// Dynamic Chrome tools offered to the Glic web client
// (`HostCapability::kChromeTools` and `AiOverlayTools`). See
// GlicFeature::kDynamicChromeTools.
BASE_DECLARE_FEATURE(kGlicDynamicChromeTools);

// GEiC pins daisy-chained tabs like Gemini in Chrome (b/553983194).
// See `GlicProviderSpec::PinOnBindEnabled()`.
BASE_DECLARE_FEATURE(kGeicPinOnBind);

// Lets Glic show Chrome's modal Google Drive picker
// (chrome://drive-picker-host) by advertising `HostCapability::kDrivePicker`
// to the web client, starting in M160. This does not turn on Drive upload in
// Glic by itself: the web client decides server-side whether to offer "Add
// from Drive", and whether to open this modal picker or its own in-panel
// picker. Kept as a kill switch for the modal picker. See
// GlicFeature::kDrivePicker.
BASE_DECLARE_FEATURE(kGlicDrivePicker);

// Sharing images with Glic from the context menu. See
// GlicFeature::kShareImage.
BASE_DECLARE_FEATURE(kGlicShareImage);

// Live mode and the glic floating panel. See GlicFeature::kLive.
BASE_DECLARE_FEATURE(kGlicLiveMode);

// The Activity Hub on consumer Gemini profiles. See GlicFeature::kActivityHub.
BASE_DECLARE_FEATURE(kGlicActivityHub);

// The Activity Hub on Gemini Enterprise profiles. See
// GlicFeature::kActivityHub.
BASE_DECLARE_FEATURE(kGeicActivityHub);

// Enables lightweight network-only HTTP cache warming for Glic via
// Sec-Purpose: prefetch and Link: rel=preload / rel=modulepreload /
// rel=compression-dictionary headers. See
// `GlicProviderSpec::GetNetworkWarmupFeatureParams()`.
BASE_DECLARE_FEATURE(kGlicNetworkWarmup);
inline constexpr char kGlicNetworkWarmupIntervalParam[] = "interval";
inline constexpr char kGlicNetworkWarmupStartupDelayParam[] = "startup_delay";
inline constexpr char kGlicNetworkWarmupAllowCellularParam[] = "allow_cellular";
inline constexpr char kGlicNetworkWarmupAllowWithoutFreParam[] =
    "allow_without_fre";
inline constexpr char kGlicNetworkWarmupUsePerformanceManagerParam[] =
    "use_performance_manager";
glic::GlicNetworkWarmupFeatureParams PopulateNetworkWarmupFeatureParams(
    const base::Feature& feature);

// Waking `stream_transport` sessions from the Glic web client. See
// GlicFeature::kWakeTransportSession.
BASE_DECLARE_FEATURE(kGlicWakeTransportSession);
}  // namespace features

#endif  // CHROME_BROWSER_GLIC_PUBLIC_PROVIDER_FEATURES_H_
