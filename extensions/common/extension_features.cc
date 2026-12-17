// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/common/extension_features.h"

#include "base/feature_list.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"

namespace extensions_features {

///////////////////////////////////////////////////////////////////////////////
// API Features
///////////////////////////////////////////////////////////////////////////////

BASE_FEATURE(kApiTabsSplitView, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kApiContentSettingsClipboard, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kApiEnterpriseKioskInput, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kApiMimeHandler, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kApiRuntimeActionData, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kApiOdfsConfigPrivate, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kApiContextualTasksPrivate, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kApiContextualTasksPrivateAba, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kApiApcPrivateForTesting, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kApiGlicPrivate, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kApiGlicPrivateTabSharing, base::FEATURE_DISABLED_BY_DEFAULT);

const base::FeatureParam<std::string> kGlicTabSharingUploadGrpcUrlParam(
    &kApiGlicPrivateTabSharing,
    /*name=*/"upload_grpc_url",
    /*default_value=*/
    "https://geminiweb-pa.googleapis.com/$rpc/"
    "assistant.lamda.bard.GeminiWebService/ProcessFile");

const base::FeatureParam<std::string> kGlicTabSharingUploadScottyUrlParam(
    &kApiGlicPrivateTabSharing,
    /*name=*/"upload_scotty_url",
    /*default_value=*/"https://push.clients6.google.com/upload/");

const base::FeatureParam<bool> kGlicTabSharingSkipProcessFileParam(
    &kApiGlicPrivateTabSharing,
    /*name=*/"skip_process_file",
    /*default_value=*/false);

const base::FeatureParam<std::string>
    kGlicTabSharingDisableContextSharingListParam(
        &kApiGlicPrivateTabSharing,
        /*name=*/"disable_context_sharing_list",
        /*default_value=*/"");

BASE_FEATURE(kApiEnterpriseReportingPrivateOnDataMaskingRulesTriggered,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kApiEnterpriseReportingPrivateReportForceSaveToCloudEventHandled,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kApiGlicAccessFromGoogleWebpage,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kApiGlicAccessFromPromotionPage, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kApiGlicAccessFromWebContinuity, base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<std::string> kProdPromptEndpointUrlParam(
    &kApiGlicAccessFromGoogleWebpage,
    /*name=*/"prod_prompt_endpoint_url",
    /*default_value=*/
    "https://confection.pa.googleapis.com/v1:GetPromptForWebProperty");

const base::FeatureParam<std::string> kGlicInvokeApiOAuth2ScopeParam(
    &kApiGlicAccessFromGoogleWebpage,
    /*name=*/"glic_invoke_api_oauth2_scope",
    /*default_value=*/
    "https://www.googleapis.com/auth/chrome.autobrowse.readprompts");

const base::FeatureParam<bool> kGlicRequireConsentForInvokeParam(
    &kApiGlicAccessFromGoogleWebpage,
    "glic_require_consent_for_invoke",
    false);

const base::FeatureParam<GlicOpenNewTabDisposition>::Option
    kGlicOpenNewTabDispositionOptions[] = {
        {GlicOpenNewTabDisposition::kForeground,
         kGlicOpenNewTabDispositionForeground},
        {GlicOpenNewTabDisposition::kBackground,
         kGlicOpenNewTabDispositionBackground},
        {GlicOpenNewTabDisposition::kForegroundIfNotConsented,
         kGlicOpenNewTabDispositionForegroundIfNotConsented}};

const base::FeatureParam<GlicOpenNewTabDisposition>
    kGlicOpenNewTabDispositionParam{
        &kApiGlicAccessFromGoogleWebpage, "glic_open_new_tab_disposition",
        GlicOpenNewTabDisposition::kForegroundIfNotConsented,
        &kGlicOpenNewTabDispositionOptions};

BASE_FEATURE(kApiEnterpriseWebrtc, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kApiProxyOverrideRulesPrivate, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kApiRuntimeGetPlatformInfoNaClArch,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kApiRuntimeGetDocumentId, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kWebRequestSecurityInfo, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kApiDesktopAndroidNativeMessaging,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kApiDesktopAndroidNativeMessagingBypassExtensionAllowlist,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kApiSidebar, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kApiAgent, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kApiAgentProvider, base::FEATURE_DISABLED_BY_DEFAULT);

///////////////////////////////////////////////////////////////////////////////
// Other Features
///////////////////////////////////////////////////////////////////////////////

// For historical reasons, this includes some APIs. Please don't add more.

BASE_FEATURE(kAvoidCloneMutableExtensionFunctionArgs,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionInstallSiteAccessOptions,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kBackForwardCacheForComponentExtensionFrames,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kBlockBackgroundContentsOffExtentNavigation,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCheckingNoExtensionIdInExtensionIpcs,
             "EMF_NO_EXTENSION_ID_FOR_EXTENSION_SOURCE",
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kComponentExtensionAllowWorkerChromeResources,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCrxInstallerVerifyReloadedManifest,
             base::FEATURE_ENABLED_BY_DEFAULT);

// Not launched on desktop Android.
BASE_FEATURE(kCWSReviewPromptingNativeUI,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kDeclarativeNetRequestRestrictResponseHeaderValueMatching,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDeferExtensionServiceWorkerStartup,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kEnableWebHidInWebView, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionAutoRejectIncognitoConnectability,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionAsyncListenerRegistration,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionDebuggerStrictPolicyRestrictions,
             base::FEATURE_DISABLED_BY_DEFAULT);

// TODO(crbug.com/578677350): Remove this kill switch in M161.
BASE_FEATURE(kExtensionDownloaderPublisherProofByUpdateUrl,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionGetDynamicRulesOffThread,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionLocalizationGuid, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionIconVariants, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionIsolatedModeSettings, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionsBackgroundCompilation,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(base::TimeDelta,
                   kBackgroundCompilationTimeout,
                   &kExtensionsBackgroundCompilation,
                   "timeout",
                   base::Milliseconds(0));

// Default to the same value v8 uses to code cache scripts.
BASE_FEATURE_PARAM(size_t,
                   kMinScriptSizeForBackgroundCompilation,
                   &kExtensionsBackgroundCompilation,
                   "min_script_size",
                   1024);
BASE_FEATURE_PARAM(size_t,
                   kMaxScriptSizeForBackgroundCompilation,
                   &kExtensionsBackgroundCompilation,
                   "max_script_size",
                   0);

BASE_FEATURE(kExtensionOpenTabSetInitiatorOrigin,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionProtocolHandlers, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionStorageGetOffThread, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionTabContextMenu, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionsMenuAccessControl,
#if BUILDFLAG(IS_ANDROID)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kExtensionsMenuAccessControlWithPermittedSites,
             "ExtensionsMenuAccessControlWithPermittedSitesName",
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionsServiceWorkerStartRetry,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionsToolbarZeroState, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kForceWebRequestProxyForTest, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kInitialWebUIWithoutExtensions, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kLaunchWindowsNativeHostsDirectly,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kRestrictScriptInjectionInMimeHandlerHostDocument,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSafeBrowsingCrxAllowlistAutoDisable,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kWebRequestProxyMoveResponse, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kWebRequestProxyNavigationResponseTaskRunner,
             base::FEATURE_DISABLED_BY_DEFAULT);

// TODO(https://crbug.com/328494022): Disable this on ChromeOS, too, and then
// eventually remove it.
BASE_FEATURE(kWebstoreHostedApp,
#if BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif  // BUILDFLAG(IS_CHROMEOS)
);

BASE_FEATURE(kDeclarativeNetRequestSafeRuleLimits,
             "DeclarativeNetRequestSafeDynamicRules",
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kExperimentalOmniboxLabs, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kDeclarativeNetRequestResponseHeaderMatching,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kIncludeJSCallStackInExtensionApiRequest,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kUseNewServiceWorkerTaskQueue, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kDeclarativeNetRequestHeaderSubstitution,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kDisableDisableExtensionsExceptCommandLineSwitch,
#if BUILDFLAG(GOOGLE_CHROME_BRANDING) && !BUILDFLAG(IS_CHROMEOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif  // BUILDFLAG(GOOGLE_CHROME_BRANDING)
);

BASE_FEATURE(kDisableExtensionsOnChromeUrlsSwitch,
// TODO (crbug.com/426554244): Determine if this switch should be
// removed for desktop-android builds as well.
#if BUILDFLAG(GOOGLE_CHROME_BRANDING) && !BUILDFLAG(IS_CHROMEOS) && \
    !BUILDFLAG(ENABLE_DESKTOP_ANDROID_EXTENSIONS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kEnterpriseExtensionDOMActivityTelemetry,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kDebuggerAPIRestrictedToDevMode,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionBrowserNamespaceOnWebPages,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionContentVerificationUsesExtensionRoot,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kExtensionContentVerificationReportsMissingManifest,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kEnableShouldShowPromotion, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSearchEngineExplicitChoiceDialog,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE_PARAM(bool,
                   kSearchEngineExplicitChoiceDialogEscapable,
                   &kSearchEngineExplicitChoiceDialog,
                   "escapable",
                   false);

BASE_FEATURE(kSearchEngineUnconditionalDialog,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kShareEventArgsOnDispatch, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kOptimizeWebRequestProxy, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kUseSha256ForExtensionHashes, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kRestrictGeneratedPathsInWebAccessibleResources,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kRestrictMessagingReceiverFramesToExtensionProcesses,
             base::FEATURE_ENABLED_BY_DEFAULT);

}  // namespace extensions_features
