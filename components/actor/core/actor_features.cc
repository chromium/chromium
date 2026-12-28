// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/actor/core/actor_features.h"

#include "base/feature.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"

namespace actor {

BASE_FEATURE(kUseTabHandleAsSurfaceHandle, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicExternalProtocolActionResultCode,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicBlockNavigationToDangerousContentTypes,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kGlicBlockFileSystemAccessApiFilePicker,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicDeferDownloadFilePickerToUserTakeover,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicActorLocalhostIsSensitive, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicActorSubframeGatingDryRun, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicCrossOriginNavigationGating,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_PARAM(bool,
                   kGlicConfirmNavigationToNewOrigins,
                   &kGlicCrossOriginNavigationGating,
                   "confirm_navigation_to_new_origins",
                   true);
BASE_FEATURE_PARAM(bool,
                   kGlicPromptUserForNavigationToNewOrigins,
                   &kGlicCrossOriginNavigationGating,
                   "prompt_user_for_navigation_to_new_origins",
                   false);
BASE_FEATURE_PARAM(bool,
                   kGlicNavigationGatingUseSiteNotOrigin,
                   &kGlicCrossOriginNavigationGating,
                   "gate_on_site_not_origin",
                   false);
BASE_FEATURE_PARAM(bool,
                   kGlicEnforceComponentUpdaterBlockListEntries,
                   &kGlicCrossOriginNavigationGating,
                   "enforce_component_updater_block_list_entries",
                   true);
BASE_FEATURE_PARAM(bool,
                   kGlicAllowImplicitToolOriginGrants,
                   &kGlicCrossOriginNavigationGating,
                   "allow_implicit_tool_origin_grants",
                   false);

BASE_FEATURE(kGlicAttachNavigationThrottleToPausedTasks,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicPageActivationGating, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicSkipAwaitVisualStateForNewTabs,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicTabScreenshotPaintPreviewBackend,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Whether to use BrowserNavigator::Navigate in NavigateTool. Fix for
// b/460113906.
BASE_FEATURE(kGlicNavigateUsingLoadURL, base::FEATURE_ENABLED_BY_DEFAULT);

// Whether to specify that an opaque origin should be set for the initiator
// in NavigateTool requests. Fix for http://crbug.com/436224875
BASE_FEATURE(kGlicNavigateToolUseOpaqueInitiator,
             base::FEATURE_ENABLED_BY_DEFAULT);

// When the above NavigateWithBrowserNavigator is off, uses the legacy
// NavigateTool path but with user gesture disabled. Also a fix for b/460113906
// but with different risk profile.  No-op if above flag is on.
BASE_FEATURE(kGlicNavigateWithoutUserGesture, base::FEATURE_ENABLED_BY_DEFAULT);

// Killswitch for updating the Glic Actor API to ensure that calls to
// performAction return first when a task is stopped or paused.
BASE_FEATURE(kGlicPerformActionsReturnsBeforeStateChange,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicSkipBeforeUnloadDialogAndNavigate,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Killswitch for b/465690937.
BASE_FEATURE(kGlicDeferActUntilUninterrupted, base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<bool> kFullPageScreenshot{
    &kGlicTabScreenshotPaintPreviewBackend, "full_page_screenshot", false};

const base::FeatureParam<size_t> kScreenshotMaxPerCaptureBytes{
    &kGlicTabScreenshotPaintPreviewBackend, "screenshot_max_per_capture_bytes",
    0};

constexpr base::FeatureParam<
    page_content_annotations::ScreenshotIframeRedactionScope>::Option
    kScreenshotIframeRedactionOptions[] = {
        {page_content_annotations::ScreenshotIframeRedactionScope::kNone,
         "none"},
        {page_content_annotations::ScreenshotIframeRedactionScope::kCrossSite,
         "cross-site"},
        {page_content_annotations::ScreenshotIframeRedactionScope::kCrossOrigin,
         "cross-origin"},
};

const base::FeatureParam<
    page_content_annotations::ScreenshotIframeRedactionScope>
    kScreenshotIframeRedaction{
        &kGlicTabScreenshotPaintPreviewBackend, "screenshot_iframe_redaction",
        page_content_annotations::ScreenshotIframeRedactionScope::kCrossSite,
        &kScreenshotIframeRedactionOptions};

BASE_FEATURE(kActorBindCreatedTabToTask, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicActorSkipScreenshot, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kGlicActorWithholdEnterpriseBlockedObservations,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kActorRestartObservationDelayControllerOnNavigate,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kActorLoginObservationStartDelay,
             base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<base::TimeDelta>
    kActorLoginObservationStartDelayDuration{&kActorLoginObservationStartDelay,
                                             "start_delay", base::Seconds(3)};

BASE_FEATURE(kActorTypeToolObservationStartDelay,
             base::FEATURE_ENABLED_BY_DEFAULT);
const base::FeatureParam<base::TimeDelta>
    kActorTypeToolObservationStartDelayDuration{
        &kActorTypeToolObservationStartDelay, "start_delay",
        base::Milliseconds(500)};

BASE_FEATURE(kActorSendBrowserSignalForAction,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicActorLoadAndExtractContentTool,
             base::FEATURE_DISABLED_BY_DEFAULT);

const base::TimeDelta kGlicActorLoadAndExtractContentToolTimeoutDefault =
    base::Seconds(30);
const base::FeatureParam<base::TimeDelta>
    kGlicActorLoadAndExtractContentToolTimeout{
        &kGlicActorLoadAndExtractContentTool, "timeout",
        kGlicActorLoadAndExtractContentToolTimeoutDefault};

BASE_FEATURE(kActorGetPointerTool, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<double> kActorGetPointerToolDwellRadiusDip{
    &kActorGetPointerTool, "dwell_radius_dip", 12.0};
const base::FeatureParam<base::TimeDelta> kActorGetPointerToolMinDwellDuration{
    &kActorGetPointerTool, "min_dwell_duration", base::Milliseconds(300)};
const base::FeatureParam<base::TimeDelta> kActorGetPointerToolPreTurnLookback{
    &kActorGetPointerTool, "pre_turn_lookback", base::Seconds(1)};
const base::FeatureParam<base::TimeDelta> kActorGetPointerToolIdleLimit{
    &kActorGetPointerTool, "idle_limit", base::Seconds(15)};
const base::FeatureParam<int> kActorGetPointerToolMaxResults{
    &kActorGetPointerTool, "max_results", 1};
const base::FeatureParam<base::TimeDelta> kActorGetPointerToolCaptureTimeout{
    &kActorGetPointerTool, "capture_timeout", base::Seconds(3)};
const base::FeatureParam<bool> kActorGetPointerToolSpeechCapture{
    &kActorGetPointerTool, "speech_capture", false};
const base::FeatureParam<base::TimeDelta> kActorGetPointerToolSpeechLag{
    &kActorGetPointerTool, "speech_lag", base::Milliseconds(400)};
const base::FeatureParam<int> kActorGetPointerToolMaxSnapshots{
    &kActorGetPointerTool, "max_snapshots", 3};

BASE_FEATURE(kGlicActorFileUploadTool, base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<int> kGlicActorFileUploadToolMaxFileSizeBytes{
    &kGlicActorFileUploadTool, "max_file_size_bytes", 100 * 1024 * 1024};

const base::FeatureParam<base::TimeDelta> kGlicActorFileUploadToolTimeout{
    &kGlicActorFileUploadTool, "timeout", base::Seconds(30)};

// The hosts serving files uploaded to Gemini (ContribService).
const base::FeatureParam<std::string> kGlicActorFileUploadToolCredentialedHosts{
    &kGlicActorFileUploadTool, "credentialed_hosts",
    "contribution.usercontent.google.com,"
    "contribution-autopush.usercontent.corp.google.com"};

BASE_FEATURE(kGlicActorFileUploadToolCredentialedHostsOnly,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicActorBlockFilePicker, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kGlicActorTransientTasks, base::FEATURE_DISABLED_BY_DEFAULT);
const base::FeatureParam<bool> kGlicActorTransientTasksForceTransient{
    &kGlicActorTransientTasks, "force_transient", false};
const base::FeatureParam<base::TimeDelta> kGlicActorTransientTasksDelay{
    &kGlicActorTransientTasks, "delay", base::Seconds(2)};

BASE_FEATURE(kGlicActorEnableScriptTools, base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<base::TimeDelta> kActorScriptToolExecutionTimeout{
    &kGlicActorEnableScriptTools, "execution_timeout", base::Seconds(30)};

const base::FeatureParam<base::TimeDelta> kActorScriptToolCrossDocumentTimeout{
    &kGlicActorEnableScriptTools, "cross_document_timeout", base::Seconds(5)};

BASE_FEATURE(kActorObserveScreenshotDefault, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kActorObservePageContentDefault, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kActorScriptToolSkipScreenshot, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kActorScriptToolSkipPageContent,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kActorScriptToolTransientUserActivation,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kActorScriptToolIdValidation, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kActorExecuteJsTool, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kActorInterceptJavaScriptDialogs,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kActorExecuteJsIsolatedWorldCsp,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kActorExecuteJsIsolatedWorldTrustedTypes,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kActorRecordInvocationSourceCompletionMetrics,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Experiment with different page stability delays and timeouts for Actor.
BASE_FEATURE(kActorPageStability, base::FEATURE_ENABLED_BY_DEFAULT);

// The overall observation timeout when waiting on a renderer tool to complete.
const base::FeatureParam<base::TimeDelta> kActorPageStabilityTimeout{
    &kActorPageStability, "actor-page-stability-timeout", base::Seconds(4)};

// The minimum amount of time to wait for page stability before invoking the
// callback.
const base::FeatureParam<base::TimeDelta> kActorPageStabilityMinWait{
    &kActorPageStability, "actor-page-stability-min-wait",
    base::Milliseconds(500)};

// Timeout controlling how long the paint stability monitor waits after the
// initial contentful paint before considering the UI to have stabilized.
const base::FeatureParam<base::TimeDelta>
    kActorPaintStabilityInitialPaintTimeout{
        &kActorPageStability, "actor-paint-stability-initial-paint-timeout",
        base::Milliseconds(500)};

// Timeout controlling how long the paint stability monitor waits for subsequent
// contenful paints before considering the UI to have stabilized.
const base::FeatureParam<base::TimeDelta>
    kActorPaintStabilitySubsequentPaintTimeout{
        &kActorPageStability, "actor-paint-stability-subsequent-paint-timeout",
        base::Milliseconds(500)};

// Experiment with different observation delays and timeouts for Actor.
BASE_FEATURE(kActorObservationDelay, base::FEATURE_ENABLED_BY_DEFAULT);

// The overall observation timeout when waiting for a tool to complete.
// This timeout is long but based on the NavigationToLoadEventFired UMA. This
// should be tuned with real world usage.
const base::FeatureParam<base::TimeDelta> kActorObservationDelayTimeout{
    &kActorObservationDelay, "actor-observation-delay-timeout",
    base::Seconds(10)};

// The additional delay before completing a tool if LCP is not detected yet upon
// loading.
const base::FeatureParam<base::TimeDelta> kActorObservationDelayLcp{
    &kActorObservationDelay, "actor-observation-delay-lcp", base::Seconds(1)};

// The time for Autofill to parse and classify form fields.
// Autofill is expected to return within this timeout (having successfully
// parsed the form fields or not).
// LINT.IfChange(kActorObservationDelayAutofillPredictionsTimeout)
const base::FeatureParam<base::TimeDelta>
    kActorObservationDelayAutofillPredictionsTimeout{
        &kActorObservationDelay,
        "actor-observation-delay-autofill-predictions-timeout",
        base::Seconds(1)};
// LINT.ThenChange(//ios/chrome/browser/intelligence/features/features.mm:kActorPageStabilityAutofillPredictionsTimeout)

BASE_FEATURE(kActorStabilizeOncePerBundle, base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<bool> kActorBundleSameDocumentNavigationIsBoundary{
    &kActorStabilizeOncePerBundle, "same_document_navigation_is_boundary",
    true};

const base::FeatureParam<base::TimeDelta> kActorBundleInterActionDelay{
    &kActorStabilizeOncePerBundle, "inter_action_delay", base::TimeDelta()};

// Experiment with different tool execution delays and timeouts for Actor.
BASE_FEATURE(kActorPageToolTimeout, base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<base::TimeDelta> kActorPageToolTimeoutParam{
    &kActorPageToolTimeout, "actor-page-tool-timeout", base::Seconds(30)};

BASE_FEATURE(kActorNavigateToolTimeout, base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<base::TimeDelta> kActorNavigateToolTimeoutParam{
    &kActorNavigateToolTimeout, "actor-navigate-tool-timeout",
    base::Seconds(30)};

BASE_FEATURE(kActorClickDelay, base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<base::TimeDelta> kActorClickDelayParam{
    &kActorClickDelay, "actor-click-delay", base::Milliseconds(5)};

BASE_FEATURE(kActorTypeToolEnterDelay, base::FEATURE_ENABLED_BY_DEFAULT);

// If the TypeTool is invoked with followed_by_enter, the enter key is
// dispatched with this delay.
const base::FeatureParam<base::TimeDelta> kActorTypeToolEnterDelayParam{
    &kActorTypeToolEnterDelay, "actor-type-tool-enter-delay",
    base::Milliseconds(600)};

BASE_FEATURE(kActorTypeToolKeyboardSelectAll,
             base::FEATURE_DISABLED_BY_DEFAULT);

constexpr base::FeatureParam<ActorTypeToolKeyboardSelectAllScope>::Option
    kActorTypeToolKeyboardSelectAllScopeOptions[] = {
        {ActorTypeToolKeyboardSelectAllScope::kProxyOrVirtual,
         "proxy_or_virtual"},
        {ActorTypeToolKeyboardSelectAllScope::kAllEditable, "all_editable"},
};

const base::FeatureParam<ActorTypeToolKeyboardSelectAllScope>
    kActorTypeToolKeyboardSelectAllScope{
        &kActorTypeToolKeyboardSelectAll, "scope",
        ActorTypeToolKeyboardSelectAllScope::kProxyOrVirtual,
        &kActorTypeToolKeyboardSelectAllScopeOptions};

BASE_FEATURE(kActorThrottleOffscreenFrameRate,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kActorOffscreenFrameInterval,
                   &kActorThrottleOffscreenFrameRate,
                   base::Milliseconds(60));

BASE_FEATURE(kActorTaskViewerDebugUI, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kActorTransportCredentialSelectionYield,
             base::FEATURE_ENABLED_BY_DEFAULT);

}  // namespace actor
