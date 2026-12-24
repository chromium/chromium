// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ACTOR_CORE_ACTOR_FEATURES_H_
#define COMPONENTS_ACTOR_CORE_ACTOR_FEATURES_H_

#include <string>

#include "base/feature.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "components/page_content_annotations/core/page_content_annotations_enums.h"

namespace actor {

// Temporary migration flag: when enabled, a tab-backed ActorSurface uses its
// TabHandle value as its ActorSurfaceHandle (> 0), and headless surfaces
// allocate negative handles (< 0) so the two ranges never collide. When
// disabled, every surface takes the next positive handle (> 0) from one shared
// counter, independent of TabHandle.
BASE_DECLARE_FEATURE(kUseTabHandleAsSurfaceHandle);

BASE_DECLARE_FEATURE(kGlicExternalProtocolActionResultCode);

BASE_DECLARE_FEATURE(kGlicBlockNavigationToDangerousContentTypes);

BASE_DECLARE_FEATURE(kGlicBlockFileSystemAccessApiFilePicker);

BASE_DECLARE_FEATURE(kGlicDeferDownloadFilePickerToUserTakeover);

// When enabled: localhost URLs (e.g. 127.0.0.1, localhost, [::1]) are treated
// as sensitive origins, requiring user confirmation for page actions and
// navigations.
// When disabled: localhost URLs are treated as safe.
BASE_DECLARE_FEATURE(kGlicActorLocalhostIsSensitive);

// When enabled, page actions that have passed main-frame origin gating and
// target a subframe that is cross-origin to the tab's main frame (or has a
// cross-origin ancestor) are evaluated against page-action origin gating as a
// dry run (never blocking the action or prompting the user), and the outcome is
// recorded to UMA.
BASE_DECLARE_FEATURE(kGlicActorSubframeGatingDryRun);

BASE_DECLARE_FEATURE(kGlicCrossOriginNavigationGating);
// Feature params to kGlicCrossOriginNavigationGating to enable individual
// checks for debugging.
// Toggles confirming actor navigations to new origins.
BASE_DECLARE_FEATURE_PARAM(bool, kGlicConfirmNavigationToNewOrigins);
// Toggles displaying a user confirmation to confirm the navigation instead of
// relying on the web client making a server call.
// kGlicConfirmNavigationToNewOrigins must be enabled for this feature to work.
BASE_DECLARE_FEATURE_PARAM(bool, kGlicPromptUserForNavigationToNewOrigins);
// Toggles whether novel origin gating is based on site (true) or origin
// (false).
BASE_DECLARE_FEATURE_PARAM(bool, kGlicNavigationGatingUseSiteNotOrigin);
// Controls whether the component updater provided blocklist should be enforced.
BASE_DECLARE_FEATURE_PARAM(bool, kGlicEnforceComponentUpdaterBlockListEntries);
// Controls whether tool requests can implicitly allow new origins.
BASE_DECLARE_FEATURE_PARAM(bool, kGlicAllowImplicitToolOriginGrants);

BASE_DECLARE_FEATURE(kGlicAttachNavigationThrottleToPausedTasks);

// Apply navigation gating protections to "page activation" events (navigations
// served from the BFCache, prerender page activations).
BASE_DECLARE_FEATURE(kGlicPageActivationGating);

// When enabled, `beforeunload` dialog will not be displayed and the callback
// indicating the dialog outcome will be called with `true`.
// Warning: Enabling this feature can lead to data loss when navigating.
BASE_DECLARE_FEATURE(kGlicSkipBeforeUnloadDialogAndNavigate);

// Kill switch for skipping waiting for visual state update on new tabs.
BASE_DECLARE_FEATURE(kGlicSkipAwaitVisualStateForNewTabs);

// Enables the Paint Preview backend for taking screenshots.
BASE_DECLARE_FEATURE(kGlicTabScreenshotPaintPreviewBackend);

BASE_DECLARE_FEATURE(kGlicNavigateUsingLoadURL);

BASE_DECLARE_FEATURE(kGlicNavigateToolUseOpaqueInitiator);

BASE_DECLARE_FEATURE(kGlicNavigateWithoutUserGesture);

BASE_DECLARE_FEATURE(kGlicPerformActionsReturnsBeforeStateChange);

BASE_DECLARE_FEATURE(kGlicDeferActUntilUninterrupted);

// Enables a full page screenshot to be taken rather than only the viewport.
extern const base::FeatureParam<bool> kFullPageScreenshot;

// Controls the maximum memory/file bytes used for the capture of a single
// frame. 0 means no maximum.
extern const base::FeatureParam<size_t> kScreenshotMaxPerCaptureBytes;

// Controls whether iframe redaction is enabled, and which scope is used if so.
extern const base::FeatureParam<
    page_content_annotations::ScreenshotIframeRedactionScope>
    kScreenshotIframeRedaction;

// Kill switch for binding the created tab to the task that created it.
BASE_DECLARE_FEATURE(kActorBindCreatedTabToTask);

// When enabled, the actor will skip uploading screenshots when an actor turn
// is completed.
BASE_DECLARE_FEATURE(kGlicActorSkipScreenshot);

// Kill switch for withholding actor observations and context on URLs blocked by
// enterprise policy. Remove after M163 if no issues are reported.
BASE_DECLARE_FEATURE(kGlicActorWithholdEnterpriseBlockedObservations);

BASE_DECLARE_FEATURE(kActorRestartObservationDelayControllerOnNavigate);

BASE_DECLARE_FEATURE(kActorLoginObservationStartDelay);
extern const base::FeatureParam<base::TimeDelta>
    kActorLoginObservationStartDelayDuration;

BASE_DECLARE_FEATURE(kActorTypeToolObservationStartDelay);
extern const base::FeatureParam<base::TimeDelta>
    kActorTypeToolObservationStartDelayDuration;

// Kill switch to disable sending a browser signal (which is used for user
// interaction) before sending action to renderer.
BASE_DECLARE_FEATURE(kActorSendBrowserSignalForAction);

BASE_DECLARE_FEATURE(kGlicActorLoadAndExtractContentTool);
extern const base::FeatureParam<base::TimeDelta>
    kGlicActorLoadAndExtractContentToolTimeout;

// Enables the get_pointer tool, which tells the model what the user pointed at
// in a tab, so that it can answer "what is this?". If they are not pointing,
// it tells what they have selected, e.g. on a tablet, where there is no
// pointer. The tool's client, TTC
// (chrome/browser/ttc), tracks the pointer, builds the tool's request and
// marks the spot, so the client reads the params below, not the tool.
// Design: go/ttc-get-pointer.
BASE_DECLARE_FEATURE(kActorGetPointerTool);
// How the client decides where the user pointed during their turn. Pointer
// positions within this distance of each other, in DIPs, are one spot.
extern const base::FeatureParam<double> kActorGetPointerToolDwellRadiusDip;
// The pointer must rest on a spot for at least this long to count as pointing
// at it.
extern const base::FeatureParam<base::TimeDelta>
    kActorGetPointerToolMinDwellDuration;
// People often point just before they speak, so the window in which pointing
// counts opens this long before the user's turn.
extern const base::FeatureParam<base::TimeDelta>
    kActorGetPointerToolPreTurnLookback;
// A pointer that had not moved for this long when that window opened is
// parked, not pointing.
extern const base::FeatureParam<base::TimeDelta> kActorGetPointerToolIdleLimit;
// The most locations get_pointer reports; more than one serves "compare this
// with that".
extern const base::FeatureParam<int> kActorGetPointerToolMaxResults;
// How long get_pointer waits for the page to be captured before it gives up.
extern const base::FeatureParam<base::TimeDelta>
    kActorGetPointerToolCaptureTimeout;
// The client listens on-device for deictic words ("this", "that", etc.) and
// captures where the user pointed when each word was spoken. This is the
// look-back subtracted from a hypothesis's arrival time when the speech source
// does not report audio timing (for example, Android's recognizer).
extern const base::FeatureParam<base::TimeDelta> kActorGetPointerToolSpeechLag;
// Maximum number of speech-triggered snapshots kept per turn.
extern const base::FeatureParam<int> kActorGetPointerToolMaxSnapshots;

// Enables the file upload tool, which lets the actor fulfill a page's file
// chooser request with files downloaded from model-provided URLs instead of
// showing the native file picker.
BASE_DECLARE_FEATURE(kGlicActorFileUploadTool);
// Maximum size, in bytes, of a single downloaded file.
extern const base::FeatureParam<int> kGlicActorFileUploadToolMaxFileSizeBytes;
// How long the tool waits for the page to open a file chooser after the target
// element is clicked before giving up and tearing down the staged files.
extern const base::FeatureParam<base::TimeDelta>
    kGlicActorFileUploadToolTimeout;
// Comma-separated list of hosts whose files are downloaded with the user's
// credentials (cookies). These hosts only serve a file to the user who uploaded
// it, so an anonymous request is rejected. Files on any other host are only
// accepted if kGlicActorFileUploadToolCredentialedHostsOnly is disabled, and
// are then downloaded without credentials.
// TODO(b/591338666): Move the hardcoded list of hosts to a service that can be
// updated without Finch.
extern const base::FeatureParam<std::string>
    kGlicActorFileUploadToolCredentialedHosts;
// Restricts the file upload tool to files on the hosts listed in
// kGlicActorFileUploadToolCredentialedHosts. Enabled by default; disabling it
// also lets files on any other host be uploaded.
BASE_DECLARE_FEATURE(kGlicActorFileUploadToolCredentialedHostsOnly);

// Suppresses file choosers opened by a page while an actor task controls its
// tab, e.g. because the actor clicked an `<input type=file>`, instead of
// showing the native file picker. The action that opened the chooser fails
// with `kFilePickerBlocked`. Choosers answered by the file upload tool are not
// affected.
BASE_DECLARE_FEATURE(kGlicActorBlockFilePicker);

BASE_DECLARE_FEATURE(kGlicActorTransientTasks);
extern const base::FeatureParam<bool> kGlicActorTransientTasksForceTransient;
extern const base::FeatureParam<base::TimeDelta> kGlicActorTransientTasksDelay;

BASE_DECLARE_FEATURE(kGlicActorEnableScriptTools);
extern const base::FeatureParam<base::TimeDelta>
    kActorScriptToolExecutionTimeout;
extern const base::FeatureParam<base::TimeDelta>
    kActorScriptToolCrossDocumentTimeout;

BASE_DECLARE_FEATURE(kActorObserveScreenshotDefault);
BASE_DECLARE_FEATURE(kActorObservePageContentDefault);

BASE_DECLARE_FEATURE(kActorScriptToolSkipScreenshot);
BASE_DECLARE_FEATURE(kActorScriptToolSkipPageContent);
BASE_DECLARE_FEATURE(kActorScriptToolTransientUserActivation);
// When enabled, a script tool action is pinned to the internal ID of the tool
// with that name in the last observed page content, so that the action fails
// instead of running a different tool that the page registered under the same
// name since the observation.
BASE_DECLARE_FEATURE(kActorScriptToolIdValidation);

BASE_DECLARE_FEATURE(kActorExecuteJsTool);
// When enabled, allows `kActorExecuteJsTool` and the bundled
// `kActorInterceptJavaScriptDialogs` on enterprise-managed browsers, managed
// devices, Gemini Enterprise (GEiC) profiles, enterprise accounts, and
// signed-in primary accounts with unknown managed state (still subject to those
// feature flags and actor enterprise policies). Do not bundle this feature in
// the same field-trial study as `kActorExecuteJsTool` or
// `kActorInterceptJavaScriptDialogs` (even as disabled) when targeting
// non-enterprise populations, or querying it will activate that study on
// blocked enterprise clients.
BASE_DECLARE_FEATURE(kActorExecuteJsForEnterprise);
// When enabled, JavaScript dialogs (`alert`, `confirm`, `prompt`) triggered on
// the target WebContents during an `ExecuteJsTool` (`execute_js`) invocation
// (while controlled by an active actor task) are intercepted and auto-dismissed
// at the browser layer, and their type and message are recorded on the action
// result. Pre-existing active or pending tab-modal dialogs on the target
// WebContents are also dismissed (without being recorded) immediately before an
// `execute_js` invocation runs or when a task interrupted mid-`execute_js` is
// uninterrupted under actor control.
BASE_DECLARE_FEATURE(kActorInterceptJavaScriptDialogs);

// When enabled, the isolated world that `ExecuteJsTool` runs scripts in gets a
// restrictive Content Security Policy. Checked in the renderer.
BASE_DECLARE_FEATURE(kActorExecuteJsIsolatedWorldCsp);

// When enabled, the isolated world that `ExecuteJsTool` runs scripts in
// enforces Trusted Types (`require-trusted-types-for 'script';
// trusted-types 'none';`), blocking raw string assignments to HTML/script DOM
// sinks (such as `innerHTML` and `iframe.srcdoc`). Checked in the renderer.
// Independent of `kActorExecuteJsIsolatedWorldCsp` for separate rollout and
// rollback. Note: enabling `kActorExecuteJsIsolatedWorldCsp` without this flag
// registers an isolated-world CSP that omits `require-trusted-types-for`, so
// Blink bypasses host-page Trusted Types in the actor world instead of
// inheriting them (unlike when both flags are disabled).
BASE_DECLARE_FEATURE(kActorExecuteJsIsolatedWorldTrustedTypes);

// Guards the new Actor Task invocation source completion metrics.
BASE_DECLARE_FEATURE(kActorRecordInvocationSourceCompletionMetrics);

// Page stability parameters for Actor.
BASE_DECLARE_FEATURE(kActorPageStability);
extern const base::FeatureParam<base::TimeDelta> kActorPageStabilityTimeout;
extern const base::FeatureParam<base::TimeDelta> kActorPageStabilityMinWait;
extern const base::FeatureParam<base::TimeDelta>
    kActorPaintStabilityInitialPaintTimeout;
extern const base::FeatureParam<base::TimeDelta>
    kActorPaintStabilitySubsequentPaintTimeout;

// Observation delay parameters for Actor.
BASE_DECLARE_FEATURE(kActorObservationDelay);
extern const base::FeatureParam<base::TimeDelta> kActorObservationDelayTimeout;
extern const base::FeatureParam<base::TimeDelta> kActorObservationDelayLcp;

// When enabled, defers page stabilization across consecutive same-tab,
// same-local-root page actions in a bundle and waits once at the end of the
// bundle (or at a bundle boundary).
BASE_DECLARE_FEATURE(kActorStabilizeOncePerBundle);
extern const base::FeatureParam<bool>
    kActorBundleSameDocumentNavigationIsBoundary;
extern const base::FeatureParam<base::TimeDelta> kActorBundleInterActionDelay;

// Tool execution delay and timeout parameters for Actor.
BASE_DECLARE_FEATURE(kActorPageToolTimeout);
extern const base::FeatureParam<base::TimeDelta> kActorPageToolTimeoutParam;

BASE_DECLARE_FEATURE(kActorNavigateToolTimeout);
extern const base::FeatureParam<base::TimeDelta> kActorNavigateToolTimeoutParam;

BASE_DECLARE_FEATURE(kActorClickDelay);
extern const base::FeatureParam<base::TimeDelta> kActorClickDelayParam;

BASE_DECLARE_FEATURE(kActorTypeToolEnterDelay);
extern const base::FeatureParam<base::TimeDelta> kActorTypeToolEnterDelayParam;

// When enabled, TypeTool dispatches a renderer-local platform Select-All
// keyboard chord (Ctrl+A / Cmd+A) instead of ExecuteCommand("SelectAll") when
// clearing existing text in kDeleteExisting mode for eligible editable targets,
// allowing virtual-model editors with hidden proxy inputs to clear their model.
BASE_DECLARE_FEATURE(kActorTypeToolKeyboardSelectAll);

enum class ActorTypeToolKeyboardSelectAllScope {
  kProxyOrVirtual,
  kAllEditable,
};

extern const base::FeatureParam<ActorTypeToolKeyboardSelectAllScope>
    kActorTypeToolKeyboardSelectAllScope;

// Throttles frame delivery for offscreen-rendered pages on Android to
// `kActorOffscreenFrameInterval`.
BASE_DECLARE_FEATURE(kActorThrottleOffscreenFrameRate);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kActorOffscreenFrameInterval);

// Enables the chrome://actor-internals/tasks-viewer debug page for inspecting
// actor tasks. For developers only.
BASE_DECLARE_FEATURE(kActorTaskViewerDebugUI);

// Killswitch for yielding credential selection dialogs over actuation transport
// via encrypted TabContext storage (also requires `kSyncEncryptedTabContext`
// and `kActorTabContextUpload`).
BASE_DECLARE_FEATURE(kActorTransportCredentialSelectionYield);

// Controls yielding sensitive-site navigation user confirmation dialogs over
// actuation transport instead of failing the task closed.
BASE_DECLARE_FEATURE(kActorTransportUserConfirmationYield);

// Controls yielding novel cross-origin navigation confirmation requests as
// `AgentYield` over actuation transport instead of auto-approving.
BASE_DECLARE_FEATURE(kActorTransportNavigationConfirmationYield);

}  // namespace actor

#endif  // COMPONENTS_ACTOR_CORE_ACTOR_FEATURES_H_
