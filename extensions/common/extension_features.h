// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef EXTENSIONS_COMMON_EXTENSION_FEATURES_H_
#define EXTENSIONS_COMMON_EXTENSION_FEATURES_H_

#include <string>

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "extensions/buildflags/buildflags.h"

namespace extensions_features {

///////////////////////////////////////////////////////////////////////////////
// README!
// * Please keep these features alphabetized. One exception: API features go
//   at the top so that they are visibly grouped together.
// * Adding a new feature for an extension API? Great!
//   Please use the naming style `kApi<Namespace><Method>`, e.g.
//   `kApiTabsCreate`.
//   Note that if you are using the features.json files to restrict your
//   API with the feature (which is usually best practice if you are introducing
//   any new features), you will also have to add the feature entry to the list
//   in extensions/common/features/feature_flags.cc so the features system can
//   detect it.
// * Naming Tips: Even though this file is unique to extensions, base::Features
//   have to be globally unique. Thus, it's often best to give features very
//   specific names (often including "Extension", unlike many C++ class names)
//   since namespacing doesn't otherwise exist.
// * Example: --enable-features=Feature1,Feature2. Info: //base/feature_list.h.
///////////////////////////////////////////////////////////////////////////////

///////////////////////////////////////////////////////////////////////////////
// API Features
///////////////////////////////////////////////////////////////////////////////

// NOTE(devlin): If there are consistently enough of these in flux, it might
// make sense to have their own file.

// Controls the availability of SplitView Extension APIs.
BASE_DECLARE_FEATURE(kApiTabsSplitView);

// Controls the availability of contentSettings.clipboard.
BASE_DECLARE_FEATURE(kApiContentSettingsClipboard);

// Controls the availability of the enterprise.kioskInput API.
BASE_DECLARE_FEATURE(kApiEnterpriseKioskInput);

// Controls the availability of registering public MIME handlers via
// the mimeHandler manifest key.
BASE_DECLARE_FEATURE(kApiMimeHandler);

// Controls the availability of the runtime.actionData API.
// TODO(crbug.com/376354347): Remove this when the experiment is finished.
BASE_DECLARE_FEATURE(kApiRuntimeActionData);

// Controls the availability of the odfsConfigPrivate API.
BASE_DECLARE_FEATURE(kApiOdfsConfigPrivate);

// Controls the availability of the contextualTasksPrivate API.
BASE_DECLARE_FEATURE(kApiContextualTasksPrivate);

// Controls the availability of the
// `contextualTasksPrivate.registerAimThreadForPromo` API for ABA search
// journeys.
BASE_DECLARE_FEATURE(kApiContextualTasksPrivateAba);

// Controls the availability of the Annotated Page Content (apcPrivate) private
// debugging API for the allowlisted APC Debugging Extension.
BASE_DECLARE_FEATURE(kApiApcPrivateForTesting);

// Controls the availability of the glicPrivate API.
BASE_DECLARE_FEATURE(kApiGlicPrivate);

// Controls the availability of conversation management and tab sharing in the
// `glicPrivate` API.
// TODO(b/584328556): Complete Extensions API review and Security/Privacy
// sign-off before launching, enabling by default, or running any non-trivial
// Finch experiment (such as on the Stable channel).
BASE_DECLARE_FEATURE(kApiGlicPrivateTabSharing);

// Feature parameters configuring the tab-sharing upload endpoints for
// `kApiGlicPrivateTabSharing`. Consumers must validate any overridden URLs
// (HTTPS and Google domain) before attaching an OAuth2 token.
//
// ProcessFile gRPC endpoint URL for uploading tab context metadata.
extern const base::FeatureParam<std::string> kGlicTabSharingUploadGrpcUrlParam;
// Scotty blob upload endpoint URL for uploading page context payloads.
extern const base::FeatureParam<std::string>
    kGlicTabSharingUploadScottyUrlParam;
// Whether to skip the ProcessFile RPC after uploading encrypted tab payloads to
// Scotty, returning only the Scotty blob ID.
extern const base::FeatureParam<bool> kGlicTabSharingSkipProcessFileParam;
// Comma- or newline-separated URL substrings (with optional leading `*.`)
// blocked from tab sharing and context extraction.
extern const base::FeatureParam<std::string>
    kGlicTabSharingDisableContextSharingListParam;

// Controls the availability of the
// `enterprise.reportingPrivate.onDataMaskingRulesTriggered` API.
BASE_DECLARE_FEATURE(kApiEnterpriseReportingPrivateOnDataMaskingRulesTriggered);

// Controls the availability of the
// `enterprise.reportingPrivate.reportForceSaveToCloudEventHandled` API.
BASE_DECLARE_FEATURE(
    kApiEnterpriseReportingPrivateReportForceSaveToCloudEventHandled);

// Controls the availability of Glic access from Google webpages.
BASE_DECLARE_FEATURE(kApiGlicAccessFromGoogleWebpage);

// Controls the availability of Glic access from Chrome promotion pages.
BASE_DECLARE_FEATURE(kApiGlicAccessFromPromotionPage);

// Controls the availability of Glic access from Web Continuity.
BASE_DECLARE_FEATURE(kApiGlicAccessFromWebContinuity);

extern const base::FeatureParam<std::string> kProdPromptEndpointUrlParam;
extern const base::FeatureParam<std::string> kGlicInvokeApiOAuth2ScopeParam;
extern const base::FeatureParam<bool> kGlicRequireConsentForInvokeParam;

enum class GlicOpenNewTabDisposition {
  kForeground,                // Always open in foreground.
  kBackground,                // Always open in background.
  kForegroundIfNotConsented,  // Open in foreground if user has not consented,
                              // else in background.
};
extern const base::FeatureParam<GlicOpenNewTabDisposition>
    kGlicOpenNewTabDispositionParam;

// String constants for GlicOpenNewTabDisposition.
inline constexpr char kGlicOpenNewTabDispositionForeground[] = "foreground";
inline constexpr char kGlicOpenNewTabDispositionBackground[] = "background";
inline constexpr char kGlicOpenNewTabDispositionForegroundIfNotConsented[] =
    "foreground_if_not_consented";

// Controls the availability of the enterprise.webrtc API. Acts as a remote
// kill switch: with this disabled the API is not present in the extension
// context at all.
BASE_DECLARE_FEATURE(kApiEnterpriseWebrtc);

// Controls the availability of the new `proxyOverrideRulesPrivate` API.
BASE_DECLARE_FEATURE(kApiProxyOverrideRulesPrivate);

// Controls the availability of the deprecated nacl_arch in
// runtime.getPlatformInfo() API.
BASE_DECLARE_FEATURE(kApiRuntimeGetPlatformInfoNaClArch);

// Controls the availability of the runtime.getDocumentId() API.
BASE_DECLARE_FEATURE(kApiRuntimeGetDocumentId);

// Controls the availability of runtime.sendNativeMessage and
// runtime.connectNative on Desktop Android.
BASE_DECLARE_FEATURE(kApiDesktopAndroidNativeMessaging);

// If enabled, bypasses the allowlist check on Desktop Android for native
// messaging extension IDs.
BASE_DECLARE_FEATURE(kApiDesktopAndroidNativeMessagingBypassExtensionAllowlist);

// Controls the availability of the `sidebar` manifest key and the
// `chrome.sidebar` API.
BASE_DECLARE_FEATURE(kApiSidebar);

// Controls the availability of the `agent` manifest key and the `chrome.agent`
// API.
BASE_DECLARE_FEATURE(kApiAgent);

// Controls the availability of the experimental `chrome.agentProvider` API.
BASE_DECLARE_FEATURE(kApiAgentProvider);

///////////////////////////////////////////////////////////////////////////////
// Other Features
///////////////////////////////////////////////////////////////////////////////

// For historical reasons, this includes some APIs. Please don't add more APIs.

// When enabled, `ExtensionFunction::GetMutableArgs()` avoids cloning `args_`
// into `original_args_`.
BASE_DECLARE_FEATURE(kAvoidCloneMutableExtensionFunctionArgs);

// Controls whether opted-in component extension frames are permitted to
// enter BackForwardCache instead of being unconditionally disabled.
BASE_DECLARE_FEATURE(kBackForwardCacheForComponentExtensionFrames);

// If enabled, navigations and window.open calls to URLs outside a hosted app's
// web extent in background contents are blocked and not persisted to prefs.
// TODO(crbug.com/511824746): Clean up in M156.
BASE_DECLARE_FEATURE(kBlockBackgroundContentsOffExtentNavigation);

// When enabled, then bad_message::ReceivedBadMessage will be called when
// browser receives an IPC from a content script and the IPC that unexpectedly
// claims to act on behalf of a given extension id, (i.e. even if the browser
// process things that renderer process never run content scripts from the
// extension).
BASE_DECLARE_FEATURE(kCheckingNoExtensionIdInExtensionIpcs);

// Controls whether component extensions are allowed to use chrome://resources/
// URLs in worker scripts and subresources.
BASE_DECLARE_FEATURE(kComponentExtensionAllowWorkerChromeResources);

// When enabled (the default), `CrxInstaller::ReloadExtensionAfterInstall`
// verifies that the manifest reloaded from the final install directory matches
// the unpacked manifest validated in `OnUnpackSuccess`, failing the install
// on mismatch (or falling back to a local install on ChromeOS if a shared copy
// mismatched), and cleans up `version_dir` under `install_directory_` on
// post-install reload failures (`CANT_LOAD_EXTENSION` and
// `MANIFEST_MISMATCH_AFTER_INSTALL`).
BASE_DECLARE_FEATURE(kCrxInstallerVerifyReloadedManifest);

// Gates native UI affordances for leaving reviews on installed Chrome Web Store
// extensions.
BASE_DECLARE_FEATURE(kCWSReviewPromptingNativeUI);

// If enabled, declarative net request rules that match on the values of
// response headers (other than CORS-safelisted response headers and
// Content-Encoding) only match requests that the extension has host permissions
// for. If disabled (kill switch), rule matching conditions can match against
// requests the extension does not have host permissions for.
BASE_DECLARE_FEATURE(kDeclarativeNetRequestRestrictResponseHeaderValueMatching);

// Defers starting non-blocking extension service workers during initial
// browser startup while the embedder reports startup deferral is active.
BASE_DECLARE_FEATURE(kDeferExtensionServiceWorkerStartup);

// If enabled, <webview>s will be allowed to request permission from an
// embedding Chrome App to request access to Human Interface Devices.
BASE_DECLARE_FEATURE(kEnableWebHidInWebView);

// If enabled, extensions can opt in to asynchronous listener registration via
// the `background.async_listener_registration` manifest key to defer event
// dispatch on worker start until the extension signals that its listeners are
// registered.
BASE_DECLARE_FEATURE(kExtensionAsyncListenerRegistration);

// If enabled, JS content scripts injected at document start will be compiled
// in a background thread.
BASE_DECLARE_FEATURE(kExtensionsBackgroundCompilation);
BASE_DECLARE_FEATURE_PARAM(base::TimeDelta, kBackgroundCompilationTimeout);
BASE_DECLARE_FEATURE_PARAM(size_t, kMinScriptSizeForBackgroundCompilation);
BASE_DECLARE_FEATURE_PARAM(size_t, kMaxScriptSizeForBackgroundCompilation);

// If enabled, queries for external web page connections to extensions or apps
// in incognito mode are short-circuited and automatically rejected without
// prompting the user.
BASE_DECLARE_FEATURE(kExtensionAutoRejectIncognitoConnectability);

// If enabled, extensions calling chrome.debugger.attach are rejected upfront
// when enterprise policy configures runtime_blocked_hosts or disables/restricts
// screenshots. If disabled (the default), extension debugger attachment reverts
// to the pre-existing behavior prior to M155: falling back to per-URL
// IsPolicyBlockedHost checks and allowing attachment when screenshots are
// disabled. Note that disabling this feature has security implications.
// See
// https://developer.chrome.com/blog/debugger-enterprise-policy-restrictions.
BASE_DECLARE_FEATURE(kExtensionDebuggerStrictPolicyRestrictions);

// If enabled (the default), ExtensionDownloader decides whether to require Web
// Store publisher proof based on the update URLs of the tasks requesting a
// download. If disabled (kill switch), it reverts to checking the CRX download
// URL from the update manifest. Note that disabling this feature has security
// implications.
BASE_DECLARE_FEATURE(kExtensionDownloaderPublisherProofByUpdateUrl);

// If enabled, declarativeNetRequest.getDynamicRules() filters and serializes
// rules to JSON on the extension file task runner, instead of building and
// serializing a base::Value response on the UI thread.
BASE_DECLARE_FEATURE(kExtensionGetDynamicRulesOffThread);

// Allow e.g. .css files to use default_locale messages in WAR files via GUID.
// TODO(crbug.com/435609878): Remove after m142. It's for safe m141 back merge.
BASE_DECLARE_FEATURE(kExtensionLocalizationGuid);

// A replacement key for declaring icons, in addition to supporting dark mode.
BASE_DECLARE_FEATURE(kExtensionIconVariants);

// Enables the `IsolatedModeForceInstalledExtensionsSettings` and
// `IsolatedModeUserInstalledExtensionsSettings` policies in Enterprise Isolated
// Mode. When disabled, extensions default to off and can be toggled by the
// user, matching Incognito behavior.
BASE_DECLARE_FEATURE(kExtensionIsolatedModeSettings);

// Enables the "Allow site access" section in the extension install dialog which
// lets the user choose site permissions.
BASE_DECLARE_FEATURE(kExtensionInstallSiteAccessOptions);

// If enabled (the default), `OpenTabHelper::MaybeSetInitiatorOrigin()`
// populates `NavigateParams::initiator_origin` for extension-initiated
// `chrome.tabs.create()` and `chrome.windows.create()` navigations without an
// opener. If disabled (kill switch), `initiator_origin` is left unset.
BASE_DECLARE_FEATURE(kExtensionOpenTabSetInitiatorOrigin);

// If enabled, allows an extension to specify protocol_handlers keys in the
// Manifest, registering a group of custom handlers so that the browser can
// handle navigation requests to URLs with unknown schemes. This feature
// provides similar behavior and capabilities than the one implemented by
// the 'registerProtocolHandler' Web API, defined in the Custom Handlers
// section of the HTML specification.
BASE_DECLARE_FEATURE(kExtensionProtocolHandlers);

// If enabled, the response to a storage.get() call on an area backed by a
// ValueStore is built and serialized to JSON on the backend task runner,
// instead of being built and serialized as a base::Value on the UI thread.
BASE_DECLARE_FEATURE(kExtensionStorageGetOffThread);

// Enables extension support for the "tab" context menu, allowing extensions
// to add custom items when right-clicking a tab.
BASE_DECLARE_FEATURE(kExtensionTabContextMenu);

// Enables enhanced site control for extensions and allowing the user to control
// site permissions.
BASE_DECLARE_FEATURE(kExtensionsMenuAccessControl);

// If enabled, user permitted sites are granted access. This should only happen
// if kExtensionsMenuAccessControl is enabled, since it's the only entry point
// where user could set permitted sites.
BASE_DECLARE_FEATURE(kExtensionsMenuAccessControlWithPermittedSites);

// If enabled, guide users with zero extensions installed to explore the
// benefits of extensions.
// Displays an IPH anchored to the Extensions Toolbar Button, and replaces the
// extensions submenu with an alternative submenu to recommend extensions.
BASE_DECLARE_FEATURE(kExtensionsToolbarZeroState);

// Retries starting a service worker if it fails with a transient error.
BASE_DECLARE_FEATURE(kExtensionsServiceWorkerStartRetry);

// Forces requests to go through WebRequestProxyingURLLoaderFactory.
BASE_DECLARE_FEATURE(kForceWebRequestProxyForTest);

// If enabled, the initial WebUI will not interact with extensions. This feature
// intends to optimize performance by reducing extension related tasks.
// See crbug.com/450192387.
BASE_DECLARE_FEATURE(kInitialWebUIWithoutExtensions);

// Launches Native Host executables directly on Windows rather than using a
// cmd.exe process as a proxy.
BASE_DECLARE_FEATURE(kLaunchWindowsNativeHostsDirectly);

// Controls whether omnibox extensions can use the new capability to intercept
// input without needing keyword mode.
BASE_DECLARE_FEATURE(kExperimentalOmniboxLabs);

// Lets only the MIME handler extension, and extensions allowed to script
// every page, inject scripts into the host document that embeds the
// handler's viewer. Turning it off reports no owner for that document, so
// every extension may script it as before.
// TODO(crbug.com/587040704): Remove once the restriction has shipped.
BASE_DECLARE_FEATURE(kRestrictScriptInjectionInMimeHandlerHostDocument);

// Reports Extensions.WebRequest.KeepaliveRequestFinished when enabled.
// Automatically disable extensions not included in the Safe Browsing CRX
// allowlist if the user has turned on Enhanced Safe Browsing (ESB). The
// extensions can be disabled at ESB opt-in time or when an extension is moved
// out of the allowlist.
BASE_DECLARE_FEATURE(kSafeBrowsingCrxAllowlistAutoDisable);

// When enabled, `WebRequestProxyingURLLoaderFactory` moves `current_response_`
// instead of deep-cloning it when forwarding the final `OnReceiveResponse()` to
// `target_client_`.
BASE_DECLARE_FEATURE(kWebRequestProxyMoveResponse);

// When enabled, `WebRequestProxyingURLLoaderFactory` binds
// `TrustedHeaderClient` and cloned `URLLoaderFactory` receivers to
// `navigation_response_task_runner_`.
BASE_DECLARE_FEATURE(kWebRequestProxyNavigationResponseTaskRunner);

// Controls whether the component webstore hosted app is loaded.
BASE_DECLARE_FEATURE(kWebstoreHostedApp);

///////////////////////////////////////////////////////////////////////////////
// STOP!
// Please don't just add your new feature down here.
// See the guidance at the top of this file.
///////////////////////////////////////////////////////////////////////////////

// Enables declarative net request rules to specify response headers as a
// matching condition.
BASE_DECLARE_FEATURE(kDeclarativeNetRequestResponseHeaderMatching);

// Enables a relaxed rule count for "safe" dynamic or session scoped rules above
// the current limit. If disabled, all dynamic and session scoped rules are
// treated as "safe" but the rule limit's value will be the stricter "unsafe"
// limit.
BASE_DECLARE_FEATURE(kDeclarativeNetRequestSafeRuleLimits);

// If enabled, include JS call stack data in the extension API request
// sent to the browser process. This data is used for telemetry purpose
// only.
BASE_DECLARE_FEATURE(kIncludeJSCallStackInExtensionApiRequest);

// If enabled, use the new CWS itemSnippets API to fetch extension info.
BASE_DECLARE_FEATURE(kUseItemSnippetsAPI);

// If enabled, use the new simpler, more efficient service worker task queue.
BASE_DECLARE_FEATURE(kUseNewServiceWorkerTaskQueue);

// Enables declarative net request rules to specify a header substitution action
// type for modifying headers.
BASE_DECLARE_FEATURE(kDeclarativeNetRequestHeaderSubstitution);

// Disables loading extensions via the `--disable-extensions-except` command
// line switch.
BASE_DECLARE_FEATURE(kDisableDisableExtensionsExceptCommandLineSwitch);

// Disables the `--extensions-on-chrome-urls` flag's functionality on
// `chrome://` URLs. Extension can still run on extension URLs using the new
// flag `--extensions-on-extension-urls` flag.
BASE_DECLARE_FEATURE(kDisableExtensionsOnChromeUrlsSwitch);

// If enabled, high-risk extension DOM activity is collected and reported
// for enterprise auditing.
BASE_DECLARE_FEATURE(kEnterpriseExtensionDOMActivityTelemetry);

// Forces the debugger API/feature to always be restricted by developer mode.
// This ensures we're always testing the developer mode API/feature restriction
// capability, even when no other API/feature might be restricted by it.
BASE_DECLARE_FEATURE(kDebuggerAPIRestrictedToDevMode);

// When enabled, the `browser` namespace is made available on web pages
// even if they are not externally connectable.
BASE_DECLARE_FEATURE(kExtensionBrowserNamespaceOnWebPages);

// If enabled, the ContentVerifier cache key will include the extension root
// path. This prevents collisions when an extension is updated or reloaded
// to a new directory while keeping the same version ID.
// This also controls content verifier behavior when starting new
// ContentVerifyJobs: it will ensure that only jobs matching the currently
// loaded extension's root directory are allowed to start. This helps avoid
// memory leaks from stale cache entries and false-positive corruption reports.
BASE_DECLARE_FEATURE(kExtensionContentVerificationUsesExtensionRoot);

// If enabled, content verification reports a dedicated failure reason
// (ContentVerifyJob::MISSING_EXTENSION_MANIFEST) when an extension with
// unsigned hashes has neither computed_hashes.json nor manifest.json on disk
// (e.g. after a browser rollback restored a user data snapshot without the
// Extensions directory), instead of the generic MISSING_ALL_HASHES. This lets
// the embedder repair such extensions without touching the handling of
// extensions that merely lack computed_hashes.json.
BASE_DECLARE_FEATURE(kExtensionContentVerificationReportsMissingManifest);

// Enables the shouldShowPromotion API to determine which promotion to show for
// Chrome Enterprise on CWS.
BASE_DECLARE_FEATURE(kEnableShouldShowPromotion);

// When enabled, web searches with a newly-installed search engine-changing
// extension will be blocked behind a new explicit-choice dialog. The dialog
// must be used to confirm the choice of using the new search engine, or
// returning to the previous provider.
BASE_DECLARE_FEATURE(kSearchEngineExplicitChoiceDialog);
BASE_DECLARE_FEATURE_PARAM(bool, kSearchEngineExplicitChoiceDialogEscapable);

// When enabled, all search extensions will unconditionally get the search
// engine override dialog.
BASE_DECLARE_FEATURE(kSearchEngineUnconditionalDialog);

// When enabled, Event argument ref-counting is used to share arguments across
// dispatched events instead of deep-cloning. Behind a feature to assess impact
// (go/chrome-performance-work-should-be-finched).
// TODO(crbug.com/424432184): Clean up when experiment is complete.
BASE_DECLARE_FEATURE(kShareEventArgsOnDispatch);

// Enables the securityInfo in chrome.webRequest API for extensions.
// Allowing them to retrieve certificate information from web requests.
BASE_DECLARE_FEATURE(kWebRequestSecurityInfo);

// When enabled, optimizes WebRequest proxying by strictly limiting it to
// requests that are subject to interception. This ensures that the 'webview'
// permission only triggers proxying for its own guest frames (e.g., <webview>
// or Controlled Frame), rather than globally proxying all requests. This
// avoids unnecessary performance overhead and restores navigation
// optimizations like preconnect.
BASE_DECLARE_FEATURE(kOptimizeWebRequestProxy);

// If enabled, `HashedExtensionId` uses SHA-256 hashes instead of SHA-1.
BASE_DECLARE_FEATURE(kUseSha256ForExtensionHashes);

// When enabled, generated paths (e.g. _favicon and the generated background
// page) are excluded from wildcard web_accessible_resources entries. _favicon
// must be explicitly listed to be web accessible, and the generated background
// page is never web accessible.
BASE_DECLARE_FEATURE(kRestrictGeneratedPathsInWebAccessibleResources);

// If enabled (the default), `ExtensionMessagePort` only registers a frame as a
// message receiver for an extension if the frame's process may act for that
// extension: a process in `ProcessMap` for the extension, or a process that has
// run a content script or user script from the extension. The extension's own
// pages shown in its `<webview>` (e.g. a Chrome App's webview-accessible
// resources) are also registered, as long as the browser confirms that their
// process committed the extension's origin. If disabled, every live frame is
// registered. Disabling this has security implications.
// TODO(crbug.com/578977501): Remove this flag once the change has shipped to
// stable without issues.
BASE_DECLARE_FEATURE(kRestrictMessagingReceiverFramesToExtensionProcesses);

}  // namespace extensions_features

#endif  // EXTENSIONS_COMMON_EXTENSION_FEATURES_H_
