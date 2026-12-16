// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/devtools/features.h"

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "build/build_config.h"

namespace features {

// Let the DevTools front-end query an AIDA endpoint for explanations and
// insights regarding console (error) messages.
BASE_FEATURE(kDevToolsConsoleInsights, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<std::string> kDevToolsConsoleInsightsModelId{
    &kDevToolsConsoleInsights, "aida_model_id", /*default_value=*/""};
const base::FeatureParam<double> kDevToolsConsoleInsightsTemperature{
    &kDevToolsConsoleInsights, "aida_temperature", /*default_value=*/-1};
const base::FeatureParam<bool> kDevToolsConsoleInsightsOptIn{
    &kDevToolsConsoleInsights, "opt_in", /*default_value=*/false};

const base::FeatureParam<DevToolsFreestylerUserTier>::Option
    devtools_freestyler_user_tier_options[] = {
        {DevToolsFreestylerUserTier::kTesters, "TESTERS"},
        {DevToolsFreestylerUserTier::kBeta, "BETA"},
        {DevToolsFreestylerUserTier::kPublic, "PUBLIC"}};

const base::FeatureParam<DevToolsFreestylerExecutionMode>::Option
    devtools_freestyler_execution_mode_options[] = {
        {DevToolsFreestylerExecutionMode::kAllScripts, "ALL_SCRIPTS"},
        {DevToolsFreestylerExecutionMode::kSideEffectFreeScriptsOnly,
         "SIDE_EFFECT_FREE_SCRIPTS_ONLY"},
        {DevToolsFreestylerExecutionMode::kNoScripts, "NO_SCRIPTS"}};

// Whether the DevTools styling assistant is enabled.
BASE_FEATURE(kDevToolsFreestyler, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<std::string> kDevToolsFreestylerModelId{
    &kDevToolsFreestyler, "aida_model_id", /*default_value=*/""};
const base::FeatureParam<double> kDevToolsFreestylerTemperature{
    &kDevToolsFreestyler, "aida_temperature", /*default_value=*/-1};
const base::FeatureParam<DevToolsFreestylerUserTier>
    kDevToolsFreestylerUserTier{
        &kDevToolsFreestyler, "user_tier",
        /*default_value=*/DevToolsFreestylerUserTier::kPublic,
        &devtools_freestyler_user_tier_options};
const base::FeatureParam<DevToolsFreestylerExecutionMode>
    kDevToolsFreestylerExecutionMode{
        &kDevToolsFreestyler, "execution_mode",
        /*default_value=*/DevToolsFreestylerExecutionMode::kAllScripts,
        &devtools_freestyler_execution_mode_options};
const base::FeatureParam<bool> kDevToolsFreestylerPatching{
    &kDevToolsFreestyler, "patching", /*default_value=*/true};
const base::FeatureParam<bool> kDevToolsFreestylerMultimodal{
    &kDevToolsFreestyler, "multimodal", /*default_value=*/true};
const base::FeatureParam<bool> kDevToolsFreestylerMultimodalUploadInput{
    &kDevToolsFreestyler, "multimodal_upload_input", /*default_value=*/true};
const base::FeatureParam<bool> kDevToolsFreestylerFunctionCalling{
    &kDevToolsFreestyler, "function_calling", /*default_value=*/true};

// Whether the DevTools AI Assistance Network Agent is enabled.
BASE_FEATURE(kDevToolsAiAssistanceNetworkAgent,
             base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<std::string> kDevToolsAiAssistanceNetworkAgentModelId{
    &kDevToolsAiAssistanceNetworkAgent, "aida_model_id",
    /*default_value=*/""};
const base::FeatureParam<double> kDevToolsAiAssistanceNetworkAgentTemperature{
    &kDevToolsAiAssistanceNetworkAgent, "aida_temperature",
    /*default_value=*/-1};
const base::FeatureParam<DevToolsFreestylerUserTier>
    kDevToolsAiAssistanceNetworkAgentUserTier{
        &kDevToolsAiAssistanceNetworkAgent, "user_tier",
        /*default_value=*/DevToolsFreestylerUserTier::kPublic,
        &devtools_freestyler_user_tier_options};

// Whether the DevTools AI Assistance Performance Agent is enabled.
BASE_FEATURE(kDevToolsAiAssistancePerformanceAgent,
             base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<std::string>
    kDevToolsAiAssistancePerformanceAgentModelId{
        &kDevToolsAiAssistancePerformanceAgent, "aida_model_id",
        /*default_value=*/""};
const base::FeatureParam<double>
    kDevToolsAiAssistancePerformanceAgentTemperature{
        &kDevToolsAiAssistancePerformanceAgent, "aida_temperature",
        /*default_value=*/-1};
const base::FeatureParam<DevToolsFreestylerUserTier>
    kDevToolsAiAssistancePerformanceAgentUserTier{
        &kDevToolsAiAssistancePerformanceAgent, "user_tier",
        /*default_value=*/DevToolsFreestylerUserTier::kPublic,
        &devtools_freestyler_user_tier_options};
const base::FeatureParam<bool>
    kDevToolsAiAssistancePerformanceAgentInsightsEnabled{
        &kDevToolsAiAssistancePerformanceAgent, "insights_enabled",
        /*default_value=*/true};

// Whether the DevTools AI Assistance File Agent is enabled.
BASE_FEATURE(kDevToolsAiAssistanceFileAgent, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<std::string> kDevToolsAiAssistanceFileAgentModelId{
    &kDevToolsAiAssistanceFileAgent, "aida_model_id",
    /*default_value=*/""};
const base::FeatureParam<double> kDevToolsAiAssistanceFileAgentTemperature{
    &kDevToolsAiAssistanceFileAgent, "aida_temperature",
    /*default_value=*/-1};
const base::FeatureParam<DevToolsFreestylerUserTier>
    kDevToolsAiAssistanceFileAgentUserTier{
        &kDevToolsAiAssistanceFileAgent, "user_tier",
        /*default_value=*/DevToolsFreestylerUserTier::kPublic,
        &devtools_freestyler_user_tier_options};

// Whether the DevTools AI Assistance Accessibility Agent is enabled.
BASE_FEATURE(kDevToolsAiAssistanceAccessibilityAgent,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Whether the DevTools AI Assistance Storage Agent is enabled.
BASE_FEATURE(kDevToolsAiAssistanceStorageAgent,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Whether the DevTools AI Code Completion is enabled.
BASE_FEATURE(kDevToolsAiCodeCompletion, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<std::string> kDevToolsAiCodeCompletionModelId{
    &kDevToolsAiCodeCompletion, "aida_model_id",
    /*default_value=*/""};
const base::FeatureParam<double> kDevToolsAiCodeCompletionTemperature{
    &kDevToolsAiCodeCompletion, "aida_temperature",
    /*default_value=*/-1};
const base::FeatureParam<DevToolsFreestylerUserTier>
    kDevToolsAiCodeCompletionUserTier{
        &kDevToolsAiCodeCompletion, "user_tier",
        /*default_value=*/DevToolsFreestylerUserTier::kPublic,
        &devtools_freestyler_user_tier_options};

// Whether the DevTools AI Code Generation is enabled.
BASE_FEATURE(kDevToolsAiCodeGeneration, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<std::string> kDevToolsAiCodeGenerationModelId{
    &kDevToolsAiCodeGeneration, "aida_model_id",
    /*default_value=*/""};
const base::FeatureParam<double> kDevToolsAiCodeGenerationTemperature{
    &kDevToolsAiCodeGeneration, "aida_temperature",
    /*default_value=*/-1};
const base::FeatureParam<DevToolsFreestylerUserTier>
    kDevToolsAiCodeGenerationUserTier{
        &kDevToolsAiCodeGeneration, "user_tier",
        /*default_value=*/DevToolsFreestylerUserTier::kPublic,
        &devtools_freestyler_user_tier_options};

// Whether the DevTools AI Code Completion for Styles pane is enabled.
BASE_FEATURE(kDevToolsAiCodeCompletionStyles, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<std::string> kDevToolsAiCodeCompletionStylesModelId{
    &kDevToolsAiCodeCompletionStyles, "aida_model_id",
    /*default_value=*/""};
const base::FeatureParam<double> kDevToolsAiCodeCompletionStylesTemperature{
    &kDevToolsAiCodeCompletionStyles, "aida_temperature",
    /*default_value=*/-1};
const base::FeatureParam<DevToolsFreestylerUserTier>
    kDevToolsAiCodeCompletionStylesUserTier{
        &kDevToolsAiCodeCompletionStyles, "user_tier",
        /*default_value=*/DevToolsFreestylerUserTier::kPublic,
        &devtools_freestyler_user_tier_options};

// Whether an infobar is shown when the process is shared.
BASE_FEATURE(kDevToolsSharedProcessInfobar, base::FEATURE_DISABLED_BY_DEFAULT);

// Whether showing animation styles in the styles tab is enabled.
BASE_FEATURE(kDevToolsAnimationStylesInStylesTab,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Whether the DevTools AI generated annotation labels in timeline are enabled.
BASE_FEATURE(kDevToolsAiGeneratedTimelineLabels,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Whether the DevTools AI generated annotation labels in timeline are enabled.
BASE_FEATURE(kDevToolsNewPermissionDialog, base::FEATURE_ENABLED_BY_DEFAULT);

// Whether DevTools drawer can be toggled to vertical orientation.
BASE_FEATURE(kDevToolsVerticalDrawer, base::FEATURE_ENABLED_BY_DEFAULT);

// Whether the global AI entrypoint is enabled.
BASE_FEATURE(kDevToolsGlobalAiButton, base::FEATURE_ENABLED_BY_DEFAULT);

// Whether the promotion animation is enabled.
const base::FeatureParam<bool> kDevToolsGlobalAiButtonPromotionEnabled{
    &kDevToolsGlobalAiButton, "promotion_enabled",
    /*default_value=*/false};

// Whether the Google Developer Program integration is enabled.
BASE_FEATURE(kDevToolsGdpProfiles, base::FEATURE_ENABLED_BY_DEFAULT);
// Whether the badges for the Google Developer Program is enabled. It's used
// as a kill-switch to disable granting badges in case something goes wrong and
// we start spamming users with badge notifications.
const base::FeatureParam<bool> kDevToolsGdpProfilesBadgesEnabled{
    &kDevToolsGdpProfiles, "badges_enabled",
    /*default_value=*/true};
// Whether the starter badge for the Google Developer Program is enabled.
const base::FeatureParam<bool> kDevToolsGdpProfilesStarterBadgeEnabled{
    &kDevToolsGdpProfiles, "starter_badge_enabled",
    /*default_value=*/true};

// Whether Network panel should use Durable Messages to preserve network bodies.
BASE_FEATURE(kDevToolsEnableDurableMessages, base::FEATURE_ENABLED_BY_DEFAULT);

// If enabled, allows starting remote debugging in a running Chrome instance.
#if BUILDFLAG(IS_CHROMEOS)
// Disabled on ChromeOS due to crbug.com/552883317.
BASE_FEATURE(kDevToolsAcceptDebuggingConnections,
             base::FEATURE_DISABLED_BY_DEFAULT);
#else
BASE_FEATURE(kDevToolsAcceptDebuggingConnections,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_CHROMEOS)

// Kill switch. If enabled, the remote debugging server issues an auth token
// when the user approves a connection. A client that sends the token connects
// again without a new approval dialog. If disabled, the server issues and
// accepts no tokens and shows the dialog for each connection.
BASE_FEATURE(kDevToolsRemoteDebuggingAuthTokens,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kDevToolsAiAssistanceContextSelectionAgent,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Whether Console Insights Teasers are enabled.
BASE_FEATURE(kDevToolsConsoleInsightsTeasers,
             base::FEATURE_DISABLED_BY_DEFAULT);
// Whether Console Insights Teasers are allowed to run on devices without a
// dedicated GPU.
const base::FeatureParam<bool> kDevToolsConsoleInsightsTeasersAllowWithoutGpu{
    &kDevToolsConsoleInsightsTeasers, "allow_without_gpu",
    /*default_value=*/false};

BASE_FEATURE(kDevToolsAiV2Architecture, base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<DevToolsFreestylerUserTier>
    kDevToolsAiV2ArchitectureUserTier{
        &kDevToolsAiV2Architecture, "user_tier",
        /*default_value=*/DevToolsFreestylerUserTier::kPublic,
        &devtools_freestyler_user_tier_options};

BASE_FEATURE(kDevToolsComments, base::FEATURE_ENABLED_BY_DEFAULT);

// Whether the Protocol Monitor panel is enabled.
BASE_FEATURE(kDevToolsProtocolMonitor, base::FEATURE_DISABLED_BY_DEFAULT);

// Whether to display the Gemini rebranding for AI Assistance.
BASE_FEATURE(kDevToolsGeminiRebranding, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kDevToolsAiOriginTrialsApis, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDevToolsUseGcaApi, base::FEATURE_DISABLED_BY_DEFAULT);
// Routes GCA API requests to the staging endpoint instead of production for
// pre-release testing when kDevToolsUseGcaApi is enabled. Applies only on
// non-Beta/Stable channels (UNKNOWN, CANARY, DEV).
const base::FeatureParam<bool> kDevToolsUseGcaApiStaging{
    &kDevToolsUseGcaApi, "use_staging", /*default_value=*/false};

// Whether the Plus Button is shown in main DevTools panel/drawer tabbed
// locations, replacing the "More tools" overflow menu.
BASE_FEATURE(kDevToolsPlusButton, base::FEATURE_DISABLED_BY_DEFAULT);

// Whether instrumentation breakpoints are enabled in DevTools.
BASE_FEATURE(kDevToolsInstrumentationBreakpoints,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Whether source map scopes are enabled in the DevTools Sources panel.
BASE_FEATURE(kDevToolsSourceMapScopesInSourcesPanel,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Whether the A11y Announcements recording subpane is enabled in DevTools.
BASE_FEATURE(kDevToolsAriaLiveRecording, base::FEATURE_DISABLED_BY_DEFAULT);

// Whether mobile safe area emulation is enabled in DevTools.
BASE_FEATURE(kDevToolsMobileSafeAreaEmulation,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Whether backend linking for network requests is enabled.
BASE_FEATURE(kDevToolsNetworkBackendLinking, base::FEATURE_DISABLED_BY_DEFAULT);

// Whether the Natural Language Interface feature enabled.
BASE_FEATURE(kDevToolsAiNaturalLanguageInterface,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Kill-switch for checking DevTools availability policy before allowing access
// to extension storage via CDP.
BASE_FEATURE(kDevToolsExtensionStorageInspectionCheck,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Whether the inline first-prompt consent dialog for DevTools AI Assistance is
// enabled.
BASE_FEATURE(kDevToolsAiAssistanceFirstPromptConsent,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Whether WebMCP debugging support in DevTools AI Assistance is enabled.
BASE_FEATURE(kDevToolsAiAssistanceWebMcp, base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
// Enables chrome://inspect and its DevTools target discovery/debugging
// backends on Android.
BASE_FEATURE(kAndroidDevToolsInspect, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)
}  // namespace features
