// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/browser/content_browser_client.h"

#include <memory>
#include <optional>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/memory/safe_ref.h"
#include "base/no_destructor.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/supports_user_data.h"
#include "base/task/responsiveness/responsiveness_calculator_delegate.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/uuid.h"
#include "base/values.h"
#include "build/build_config.h"
#include "build/buildflag.h"
#include "components/language_detection/content/browser/content_language_detection_driver.h"
#include "components/language_detection/content/common/language_detection.mojom.h"
#include "components/language_detection/core/browser/language_detection_model_provider.h"
#include "content/browser/ai/echo_ai_manager_impl.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/webauth/default_authenticator_request_client_delegate.h"
#include "content/public/browser/anchor_element_preconnect_delegate.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_main_parts.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/client_certificate_delegate.h"
#include "content/public/browser/devtools_manager_delegate.h"
#include "content/public/browser/digital_identity_provider.h"
#include "content/public/browser/legacy_tech_cookie_issue_details.h"
#include "content/public/browser/login_delegate.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_ui_data.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/overlay_window.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/prefetch_service_delegate.h"
#include "content/public/browser/prerender_web_contents_delegate.h"
#include "content/public/browser/process_selection_deferring_condition.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/shape_detection_service.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/sms_fetcher.h"
#include "content/public/browser/tracing_delegate.h"
#include "content/public/browser/url_loader_request_interceptor.h"
#include "content/public/browser/web_authentication_delegate.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_view_delegate.h"
#include "content/public/browser/webid/dialog_controller.h"
#include "content/public/browser/webid/native_idp_fetcher.h"
#include "content/public/common/alternative_error_page_override_info.mojom.h"
#include "content/public/common/content_features.h"
#include "content/public/common/url_constants.h"
#include "content/public/common/url_utils.h"
#include "media/audio/audio_manager.h"
#include "media/capture/content/screen_enumerator.h"
#include "media/mojo/mojom/media_service.mojom.h"
#include "media/mojo/mojom/speech_recognizer.mojom.h"
#include "mojo/public/cpp/bindings/message.h"
#include "net/base/isolation_info.h"
#include "net/cookies/cookie_setting_override.h"
#include "net/cookies/site_for_cookies.h"
#include "net/ssl/client_cert_identity.h"
#include "net/ssl/client_cert_store.h"
#include "sandbox/policy/features.h"
#include "sandbox/policy/mojom/sandbox.mojom.h"
#include "sandbox/policy/switches.h"
#include "services/cert_verifier/public/mojom/cert_verifier_service_factory.mojom.h"
#include "services/device/public/cpp/geolocation/location_provider.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/network_service.mojom.h"
#include "services/network/public/mojom/web_transport.mojom.h"
#include "services/shape_detection/public/mojom/shape_detection_service.mojom.h"
#include "services/shape_detection/public/mojom/textdetection.mojom.h"
#include "storage/browser/quota/quota_manager.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/common/loader/url_loader_throttle.h"
#include "third_party/blink/public/common/manifest/manifest.h"
#include "third_party/blink/public/common/renderer_preferences/renderer_preferences.h"
#include "third_party/blink/public/common/user_agent/user_agent_metadata.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_cloud_identifier.mojom.h"
#include "third_party/blink/public/mojom/file_system_access/file_system_access_error.mojom.h"
#include "third_party/blink/public/mojom/origin_trials/origin_trials_settings.mojom.h"
#include "third_party/blink/public/mojom/payments/secure_payment_confirmation_service.mojom.h"
#include "ui/base/clipboard/clipboard_metadata.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/gfx/image/image_skia.h"
#include "ui/shell_dialogs/select_file_policy.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "content/browser/renderer_host/navigation_transitions/navigation_transition_config.h"
#include "content/public/browser/tts_environment_android.h"
#else
#include "content/public/browser/authenticator_request_client_delegate.h"
#include "third_party/blink/public/mojom/installedapp/related_application.mojom.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "components/app_launch_prefetch/app_launch_prefetch.h"
#endif

namespace content {

std::unique_ptr<BrowserMainParts> ContentBrowserClient::CreateBrowserMainParts(
    bool /* is_integration_test */) {
  return nullptr;
}

void ContentBrowserClient::PostAfterStartupTask(
    const base::Location& from_here,
    const scoped_refptr<base::SequencedTaskRunner>& task_runner,
    base::OnceClosure task) {
  task_runner->PostTask(from_here, std::move(task));
}

bool ContentBrowserClient::IsBrowserStartupComplete() {
  return true;
}

void ContentBrowserClient::OnUiTaskRunnerReady(
    base::OnceClosure enable_native_ui_task_execution_callback) {
  std::move(enable_native_ui_task_execution_callback).Run();
}

void ContentBrowserClient::SetBrowserStartupIsCompleteForTesting() {}

std::unique_ptr<WebContentsViewDelegate>
ContentBrowserClient::GetWebContentsViewDelegate(WebContents* web_contents) {
  return nullptr;
}

bool ContentBrowserClient::IsShuttingDown() {
  return false;
}

void ContentBrowserClient::ThreadPoolWillTerminate() {}

bool ContentBrowserClient::AllowGpuLaunchRetryOnIOThread() {
  return true;
}

bool ContentBrowserClient::CanShutdownGpuProcessNowOnIOThread() {
  return false;
}

std::optional<GURL> ContentBrowserClient::GetEffectiveURL(
    BrowserContext* browser_context,
    const GURL& url) {
  DCHECK(browser_context);
  return std::nullopt;
}

bool ContentBrowserClient::ShouldCompareEffectiveURLsForSiteInstanceSelection(
    BrowserContext* browser_context,
    content::SiteInstance* candidate_site_instance,
    bool is_outermost_main_frame,
    const GURL& candidate_url,
    const GURL& destination_url) {
  DCHECK(browser_context);
  return true;
}

void ContentBrowserClient::OnRendererProcessLockedStateUpdated(
    RenderProcessHost* host,
    const GURL& site_url) {}

bool ContentBrowserClient::IsExplicitNavigation(ui::PageTransition transition) {
  return transition & ui::PAGE_TRANSITION_FROM_ADDRESS_BAR;
}

bool ContentBrowserClient::ShouldUseProcessPerSite(
    BrowserContext* browser_context,
    const SecurityPrincipal& security_principal) {
  DCHECK(browser_context);
  return false;
}

bool ContentBrowserClient::
    ShouldReuseAnyExistingProcessForNewMainFrameSiteInstance(
        BrowserContext* browser_context,
        const GURL& site_instance_original_url) {
  DCHECK(browser_context);
  return false;
}

bool ContentBrowserClient::ShouldAllowProcessPerSiteForMultipleMainFrames(
    BrowserContext* context) {
  return true;
}

bool ContentBrowserClient::ShouldUseSpareRenderProcessHost(
    BrowserContext* browser_context,
    const GURL& site_url,
    std::optional<SpareProcessRefusedByEmbedderReason>& refused_reason) {
  refused_reason = std::nullopt;
  return true;
}

bool ContentBrowserClient::CanBrowserContextUseSpareRenderProcessHost(
    BrowserContext* browser_context) {
  return true;
}

bool ContentBrowserClient::DoesSiteRequireDedicatedProcess(
    BrowserContext* browser_context,
    const GURL& effective_site_url) {
  DCHECK(browser_context);
  return false;
}

bool ContentBrowserClient::ShouldAllowCrossProcessSandboxedFrameForPrecursor(
    BrowserContext* browser_context,
    const GURL& precursor,
    const GURL& url) {
  DCHECK(browser_context);
  return true;
}

bool ContentBrowserClient::ShouldLockProcessToSite(
    BrowserContext* browser_context,
    const GURL& effective_url) {
  DCHECK(browser_context);
  return true;
}

bool ContentBrowserClient::DoesWebUIUrlRequireProcessLock(const GURL& url) {
  return true;
}

bool ContentBrowserClient::ShouldTreatAsFirstPartyWhenTopLevel(
    const url::Origin& top_frame_origin,
    bool is_embedded_origin_secure) {
  return false;
}

bool ContentBrowserClient::ShouldIgnoreSameSiteCookieRestrictionsWhenTopLevel(
    const url::Origin& top_frame_origin,
    const GURL& current_url_chain_entry) {
  return false;
}

std::string ContentBrowserClient::GetSiteDisplayNameForCdmProcess(
    BrowserContext* browser_context,
    const GURL& site_url) {
  return site_url.spec();
}

void ContentBrowserClient::OverrideURLLoaderFactoryParams(
    BrowserContext* browser_context,
    const url::Origin& origin,
    bool is_for_isolated_world,
    bool is_for_service_worker,
    network::mojom::URLLoaderFactoryParams* factory_params) {}

void ContentBrowserClient::GetAdditionalViewSourceSchemes(
    std::vector<std::string>* additional_schemes) {
  GetAdditionalWebUISchemes(additional_schemes);
}

bool ContentBrowserClient::IsInternalScheme(const GURL& url) {
  return false;
}

network::mojom::IPAddressSpace
ContentBrowserClient::DetermineAddressSpaceFromURL(const GURL& url) {
  return network::mojom::IPAddressSpace::kUnknown;
}

void ContentBrowserClient::LogWebUIUsage(const GURL& web_ui_url,
                                         WebUI* web_ui) {
  return;
}

bool ContentBrowserClient::IsWebUIAllowedToMakeNetworkRequests(
    const url::Origin& origin) {
  return false;
}

bool ContentBrowserClient::IsHandledURL(const GURL& url) {
  return false;
}

bool ContentBrowserClient::HasCustomSchemeHandler(
    content::BrowserContext* browser_context,
    const std::string& scheme) {
  return false;
}

bool ContentBrowserClient::HasWebRequestAPIProxy(
    BrowserContext* browser_context) {
  return false;
}

bool ContentBrowserClient::CanCommitURL(RenderProcessHost* process_host,
                                        const GURL& site_url) {
  return true;
}

bool ContentBrowserClient::ShouldStayInParentProcessForNTP(
    const GURL& url,
    const GURL& parent_site_url) {
  return false;
}

bool ContentBrowserClient::IsSuitableHost(
    RenderProcessHost* process_host,
    const SecurityPrincipal& security_principal) {
  return true;
}

bool ContentBrowserClient::MayReuseHost(RenderProcessHost* process_host) {
  return true;
}

size_t ContentBrowserClient::GetProcessCountToIgnoreForLimit() {
  return 0;
}

bool ContentBrowserClient::SupportsBaselinePermissionsPolicyForIsolatedApp() {
  return false;
}

std::vector<blink::mojom::IsolatedAppPermissionPolicyEntryPtr>
ContentBrowserClient::GetBaselinePermissionsPolicyForIsolatedApp(
    BrowserContext* browser_context,
    const url::Origin& app_origin) {
  return {};
}

void ContentBrowserClient::EnsureRequiredHeadersForIsolatedApp(
    BrowserContext* browser_context,
    const GURL& url,
    network::mojom::URLResponseHead* response_head,
    const std::optional<FrameTreeNodeId>& frame_tree_node) {}

bool ContentBrowserClient::ShouldEmbeddedFramesTryToReuseExistingProcess(
    RenderFrameHost* outermost_main_frame) {
  return true;
}

bool ContentBrowserClient::ShouldAllowNoLongerUsedProcessToExit() {
  return true;
}

bool ContentBrowserClient::ShouldSwapBrowsingInstancesForNavigation(
    SiteInstance* site_instance,
    const GURL& current_effective_url,
    const GURL& destination_effective_url) {
  return false;
}

bool ContentBrowserClient::ShouldIsolateErrorPage(bool in_main_frame) {
  return in_main_frame ||
         base::FeatureList::IsEnabled(features::kIsolateSubframeErrorPages);
}

std::unique_ptr<media::AudioManager> ContentBrowserClient::CreateAudioManager(
    media::AudioLogFactory* audio_log_factory) {
  return nullptr;
}

std::unique_ptr<media::ScreenEnumerator>
ContentBrowserClient::CreateScreenEnumerator() const {
  return nullptr;
}

bool ContentBrowserClient::OverridesAudioManager() {
  return false;
}

std::vector<url::Origin>
ContentBrowserClient::GetOriginsRequiringDedicatedProcess() {
  return std::vector<url::Origin>();
}

bool ContentBrowserClient::ShouldEnableStrictSiteIsolation() {
#if BUILDFLAG(IS_ANDROID)
  return false;
#else
  return true;
#endif
}

std::optional<bool>
ContentBrowserClient::GetOverrideValueForOriginKeyedProcesses() {
  return std::nullopt;
}

bool ContentBrowserClient::ShouldDisableSiteIsolation(
    SiteIsolationMode site_isolation_mode) {
  return false;
}

bool ContentBrowserClient::ShouldDisableOriginIsolation() {
  return false;
}

std::vector<std::string> ContentBrowserClient::GetAdditionalSiteIsolationModes(
    BrowserContext* browser_context) {
  return std::vector<std::string>();
}

bool ContentBrowserClient::ShouldUrlUseApplicationIsolationLevel(
    BrowserContext* browser_context,
    const GURL& url) {
  return false;
}

bool ContentBrowserClient::ShouldUseTopChromeWebUIProcess(
    const GURL& site_url) {
  return false;
}

bool ContentBrowserClient::ShouldAllowMojoJsBindingsForFrame(
    RenderFrameHost& render_frame_host) {
  return false;
}

bool ContentBrowserClient::IsMultiCaptureAllowed(
    content::RenderFrameHost* render_frame_host) {
  return false;
}

bool ContentBrowserClient::IsVideoCaptureAllowedWhileScreenLocked(
    const url::Origin& origin) {
  return false;
}

content::WebContents*
ContentBrowserClient::GetWebContentsFromWindowIfCaptureHandleAllowed(
    gfx::NativeWindow window) {
  return nullptr;
}

size_t ContentBrowserClient::GetMaxRendererProcessCountOverride() {
  return 0u;
}

size_t ContentBrowserClient::GetMaxRendererProcessCountPerShardOverride(
    BrowserContext* browser_context) {
  return 0u;
}

bool ContentBrowserClient::IsFileAccessAllowed(
    const base::FilePath& path,
    const base::FilePath& absolute_path,
    const base::FilePath& profile_path) {
  return true;
}

bool ContentBrowserClient::ForceSniffingFileUrlsForHtml() {
  return false;
}

std::string ContentBrowserClient::GetApplicationClientGUIDForQuarantineCheck() {
  return std::string();
}

download::QuarantineConnectionCallback
ContentBrowserClient::GetQuarantineConnectionCallback() {
  return base::NullCallback();
}

base::i18n::LanguageTag ContentBrowserClient::GetApplicationLocale() {
  return base::i18n::GetKnownLanguageTag("en-US");
}

std::string ContentBrowserClient::GetAcceptLangs(BrowserContext* context) {
  DCHECK(context);
  return std::string();
}

gfx::ImageSkia ContentBrowserClient::GetDefaultFavicon() {
  return gfx::ImageSkia();
}

base::FilePath ContentBrowserClient::GetLoggingFileName(
    const base::CommandLine& command_line) {
  return base::FilePath();
}

AllowServiceWorkerResult ContentBrowserClient::AllowServiceWorker(
    const GURL& scope,
    const net::SiteForCookies& site_for_cookies,
    const std::optional<url::Origin>& top_frame_origin,
    const blink::StorageKey& storage_key,
    const GURL& script_url,
    BrowserContext* context) {
  return AllowServiceWorkerResult::Yes();
}

bool ContentBrowserClient::MayDeleteServiceWorkerRegistration(
    const GURL& scope,
    BrowserContext* browser_context) {
  return true;
}

bool ContentBrowserClient::ShouldTryToUpdateServiceWorkerRegistration(
    const GURL& scope,
    BrowserContext* browser_context) {
  return true;
}

bool ContentBrowserClient::AllowSharedWorker(
    const GURL& worker_url,
    const net::SiteForCookies& site_for_cookies,
    const std::optional<url::Origin>& top_frame_origin,
    const std::string& name,
    const blink::StorageKey& storage_key,
    const blink::mojom::SharedWorkerSameSiteCookies same_site_cookies,
    BrowserContext* context,
    int render_process_id,
    int render_frame_id) {
  DCHECK(context);
  return true;
}

bool ContentBrowserClient::DoesSchemeAllowCrossOriginSharedWorker(
    const std::string& scheme) {
  return false;
}

bool ContentBrowserClient::AllowSignedExchange(BrowserContext* context) {
  return true;
}

bool ContentBrowserClient::AllowCompressionDictionaryTransport(
    BrowserContext* context) {
  return true;
}

bool ContentBrowserClient::AllowServiceWorkerToControlSrcdocIframe(
    BrowserContext* context) {
  return true;
}

bool ContentBrowserClient::IsServiceWorkerAutoPreloadAllowed(
    BrowserContext* context) {
  return true;
}

bool ContentBrowserClient::AllowSharedWorkerBlobURLFix(
    BrowserContext* context) {
  return true;
}

bool ContentBrowserClient::IsDataUrlInWebWorkerOpaqueOriginEnabled(
    BrowserContext* context) {
  return base::FeatureList::IsEnabled(
      blink::features::kDataUrlWorkerOpaqueOrigin);
}

bool ContentBrowserClient::AllowSharedWorkerExtendedLifetime(
    BrowserContext* context) {
  return true;
}

bool ContentBrowserClient::OverrideWebPreferencesAfterNavigation(
    WebContents* web_contents,
    SiteInstance& main_frame_site,
    blink::web_pref::WebPreferences* prefs) {
  return false;
}

bool ContentBrowserClient::WebPreferencesNeedUpdateForColorRelatedStateChanges(
    WebContents& web_contents,
    const SiteInstance& main_frame_site) const {
  return false;
}

ui::ColorProviderKey::ForcedColors
ContentBrowserClient::GetForcedColorsForWebContents(
    WebContents& web_contents) const {
  return ui::ColorProviderKey::ForcedColors::kNone;
}

bool ContentBrowserClient::
    ShouldUpdateFontRendererPreferencesFromSystemSettings() const {
  return true;
}

bool ContentBrowserClient::IsDataSaverEnabled(BrowserContext* context) {
  DCHECK(context);
  return false;
}

bool ContentBrowserClient::IsPinchToZoomAllowed(BrowserContext* context) {
  DCHECK(context);
  return true;
}

void ContentBrowserClient::UpdateRendererPreferencesForWorker(
    BrowserContext* browser_context,
    blink::RendererPreferences* out_prefs) {
  // |browser_context| may be null (e.g. during shutdown of a service worker).
}

void ContentBrowserClient::RequestFilesAccess(
    const std::vector<base::FilePath>& files,
    const GURL& destination_url,
    base::OnceCallback<void(file_access::ScopedFileAccess)>
        continuation_callback) {
  std::move(continuation_callback)
      .Run(file_access::ScopedFileAccess::Allowed());
}

void ContentBrowserClient::RequestPlatformLocalNetworkPermission(
    WebContents& web_contents,
    base::OnceCallback<void(bool)> callback) {
  std::move(callback).Run(/*granted=*/false);
}

void ContentBrowserClient::AllowWorkerFileSystem(
    const GURL& url,
    BrowserContext* browser_context,
    const std::vector<GlobalRenderFrameHostId>& render_frames,
    const blink::StorageKey& storage_key,
    base::OnceCallback<void(bool)> callback) {
  std::move(callback).Run(true);
}

bool ContentBrowserClient::AllowWorkerIndexedDB(
    const GURL& url,
    BrowserContext* browser_context,
    const std::vector<GlobalRenderFrameHostId>& render_frames,
    const blink::StorageKey& storage_key) {
  return true;
}

bool ContentBrowserClient::AllowWorkerCacheStorage(
    const GURL& url,
    BrowserContext* browser_context,
    const std::vector<GlobalRenderFrameHostId>& render_frames,
    const blink::StorageKey& storage_key) {
  return true;
}

bool ContentBrowserClient::AllowWorkerWebLocks(
    const GURL& url,
    BrowserContext* browser_context,
    const std::vector<GlobalRenderFrameHostId>& render_frames,
    const blink::StorageKey& storage_key) {
  return true;
}

bool ContentBrowserClient::AllowWorkerWriteToClipboard(
    const url::Origin& origin,
    BrowserContext* browser_context) {
  return false;
}

bool ContentBrowserClient::IsPrivacySandboxReportingDestinationAttested(
    content::BrowserContext* browser_context,
    const url::Origin& destination_origin) {
  return false;
}

bool ContentBrowserClient::IsFullCookieAccessAllowed(
    content::BrowserContext* browser_context,
    content::WebContents* web_contents,
    const GURL& url,
    const blink::StorageKey& storage_key,
    net::CookieSettingOverrides overrides) {
  return !storage_key.ForbidsUnpartitionedStorageAccess();
}

bool ContentBrowserClient::IsPrefetchWithServiceWorkerAllowed(
    content::BrowserContext* browser_context) {
  return true;
}

bool ContentBrowserClient::IsServiceWorkerSyntheticResponseAllowed(
    content::BrowserContext* browser_context,
    const GURL& url) {
  return false;
}

bool ContentBrowserClient::AreThirdPartyCookiesGenerallyAllowed(
    content::BrowserContext* browser_context,
    content::WebContents* web_contents) {
  return true;
}

void ContentBrowserClient::PrewarmServiceWorkerRegistrationForDSE(
    BrowserContext* browser_context,
    ServiceWorkerContext& service_worker_context) {}

blink::mojom::ScriptInjectionPolicy
ContentBrowserClient::GetScriptInjectionPolicy(BrowserContext* browser_context,
                                               const GURL& url) {
  return blink::mojom::ScriptInjectionPolicy::kNone;
}

bool ContentBrowserClient::CanSendSCTAuditingReport(
    BrowserContext* browser_context) {
  return false;
}

GeneratedCodeCacheSettings ContentBrowserClient::GetGeneratedCodeCacheSettings(
    BrowserContext* context) {
  // By default, code cache is disabled, embedders should override.
  return GeneratedCodeCacheSettings(false, 0, base::FilePath());
}

std::string ContentBrowserClient::GetWebUIHostnameForCodeCacheMetrics(
    const GURL& webui_url) const {
  return std::string();
}

void ContentBrowserClient::AllowCertificateError(
    WebContents* web_contents,
    int cert_error,
    const net::SSLInfo& ssl_info,
    const GURL& request_url,
    bool is_primary_main_frame_request,
    bool strict_enforcement,
    base::OnceCallback<void(CertificateRequestResultType)> callback) {
  std::move(callback).Run(CERTIFICATE_REQUEST_RESULT_TYPE_DENY);
}

bool ContentBrowserClient::ShouldDenyRequestOnCertificateError(
    const GURL main_frame_url) {
  // Generally we shouldn't deny all certificate errors, but individual
  // subclasses may override this for special cases.
  return false;
}

base::OnceClosure ContentBrowserClient::SelectClientCertificate(
    BrowserContext* browser_context,
    ChildProcessId process_id,
    WebContents* web_contents,
    net::SSLCertRequestInfo* cert_request_info,
    net::ClientCertIdentityList client_certs,
    std::unique_ptr<ClientCertificateDelegate> delegate) {
  return base::OnceClosure();
}

std::unique_ptr<device::LocationProvider>
ContentBrowserClient::OverrideSystemLocationProvider() {
  return nullptr;
}

scoped_refptr<network::SharedURLLoaderFactory>
ContentBrowserClient::GetSystemSharedURLLoaderFactory() {
  return nullptr;
}

network::mojom::NetworkContext*
ContentBrowserClient::GetSystemNetworkContext() {
  return nullptr;
}

std::string ContentBrowserClient::GetGeolocationApiKey() {
  return std::string();
}

device::GeolocationSystemPermissionManager*
ContentBrowserClient::GetGeolocationSystemPermissionManager() {
  return nullptr;
}

#if BUILDFLAG(IS_WIN)
bool ContentBrowserClient::SystemMayPromptForVideoCapture() {
  return false;
}
#endif

#if BUILDFLAG(IS_ANDROID)
bool ContentBrowserClient::ShouldUseGmsCoreGeolocationProvider() {
  return false;
}
#endif

StoragePartitionConfig ContentBrowserClient::GetStoragePartitionConfigForSite(
    BrowserContext* browser_context,
    const GURL& site) {
  DCHECK(browser_context);

  return StoragePartitionConfig::CreateDefault(browser_context);
}

MediaObserver* ContentBrowserClient::GetMediaObserver() {
  return nullptr;
}

FeatureObserverClient* ContentBrowserClient::GetFeatureObserverClient() {
  return nullptr;
}

bool ContentBrowserClient::IsPopupBypassAllowed(
    RenderFrameHost* render_frame_host) {
  return false;
}

bool ContentBrowserClient::IsUnboundedElementAllowed(
    RenderFrameHost* render_frame_host) {
  return false;
}

bool ContentBrowserClient::IsUnboundedElementEscapingAllowed(
    RenderFrameHost* subframe,
    RenderFrameHost* outermost_main_frame) {
  return false;
}

bool ContentBrowserClient::IsUnboundedElementAllowedForSubframesOf(
    const url::Origin& origin) {
  // TODO(crbug.com/571879162): Remove this temporary allowlist.
  return false;
}

bool ContentBrowserClient::CanCreateWindow(
    RenderFrameHost* opener,
    const GURL& opener_url,
    const GURL& opener_top_level_frame_url,
    const url::Origin& source_origin,
    content::mojom::WindowContainerType container_type,
    const GURL& target_url,
    const Referrer& referrer,
    const std::string& frame_name,
    ui::mojom::WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& features,
    bool user_gesture,
    bool opener_suppressed,
    bool* no_javascript_access) {
  *no_javascript_access = false;
  return true;
}

SpeechRecognitionManagerDelegate*
ContentBrowserClient::CreateSpeechRecognitionManagerDelegate() {
  return nullptr;
}

std::unique_ptr<optimization_guide::ModelBrokerClient>
ContentBrowserClient::CreateModelBrokerClient(BrowserContext* browser_context) {
  return nullptr;
}

media::mojom::AvailabilityStatus
ContentBrowserClient::GetOnDeviceSpeechRecognitionAvailabilityStatus(
    BrowserContext* context,
    const std::string& language,
    media::mojom::SpeechRecognitionQuality quality) {
  return media::mojom::AvailabilityStatus::kUnavailable;
}

#if BUILDFLAG(IS_CHROMEOS)
TtsControllerDelegate* ContentBrowserClient::GetTtsControllerDelegate() {
  return nullptr;
}
#endif

std::optional<blink::Manifest> ContentBrowserClient::MaybeOverrideManifest(
    RenderFrameHost* render_frame_host,
    const blink::Manifest& manifest) {
  return std::nullopt;
}

TtsPlatform* ContentBrowserClient::GetTtsPlatform() {
  return nullptr;
}

#if !BUILDFLAG(IS_ANDROID)
DirectSocketsDelegate* ContentBrowserClient::GetDirectSocketsDelegate() {
  return nullptr;
}
#endif

base::FilePath ContentBrowserClient::GetDefaultDownloadDirectory() {
  return base::FilePath();
}

std::string ContentBrowserClient::GetDefaultDownloadName() {
  return std::string();
}

base::FilePath ContentBrowserClient::GetShaderDiskCacheDirectory() {
  return base::FilePath();
}

base::FilePath ContentBrowserClient::GetGrShaderDiskCacheDirectory() {
  return base::FilePath();
}

base::FilePath ContentBrowserClient::GetGraphiteDawnDiskCacheDirectory() {
  return base::FilePath();
}

base::FilePath ContentBrowserClient::GetGPUPersistentCacheDirectory() {
  return base::FilePath();
}

base::FilePath ContentBrowserClient::GetNetLogDefaultDirectory() {
  return base::FilePath();
}

base::FilePath ContentBrowserClient::GetFirstPartySetsDirectory() {
  return base::FilePath();
}

std::optional<base::FilePath> ContentBrowserClient::GetLocalTracesDirectory() {
  return std::nullopt;
}

std::unique_ptr<ui::SelectFilePolicy>
ContentBrowserClient::CreateSelectFilePolicy(WebContents* web_contents) {
  return nullptr;
}

std::unique_ptr<content::DevToolsManagerDelegate>
ContentBrowserClient::CreateDevToolsManagerDelegate() {
  return nullptr;
}

void ContentBrowserClient::UpdateDevToolsBackgroundServiceExpiration(
    BrowserContext* browser_context,
    int service,
    base::Time expiration_time) {}

base::flat_map<int, base::Time>
ContentBrowserClient::GetDevToolsBackgroundServiceExpirations(
    BrowserContext* browser_context) {
  return {};
}

std::unique_ptr<TracingDelegate> ContentBrowserClient::CreateTracingDelegate() {
  return std::make_unique<TracingDelegate>();
}

bool ContentBrowserClient::IsSystemWideTracingEnabled() {
  return false;
}

mojo::Remote<media::mojom::MediaService>
ContentBrowserClient::RunSecondaryMediaService() {
  return mojo::Remote<media::mojom::MediaService>();
}

void ContentBrowserClient::RegisterAssociatedInterfaceBindersForRenderFrameHost(
    RenderFrameHost& render_frame_host,
    blink::AssociatedInterfaceRegistry& associated_registry) {}

ControllerPresentationServiceDelegate*
ContentBrowserClient::GetControllerPresentationServiceDelegate(
    WebContents* web_contents) {
  return nullptr;
}

ReceiverPresentationServiceDelegate*
ContentBrowserClient::GetReceiverPresentationServiceDelegate(
    WebContents* web_contents) {
  return nullptr;
}

void ContentBrowserClient::AddPresentationObserver(
    PresentationObserver* observer,
    WebContents* web_contents) {}

void ContentBrowserClient::RemovePresentationObserver(
    PresentationObserver* observer,
    WebContents* web_contents) {}

void ContentBrowserClient::OpenURL(
    content::SiteInstance* site_instance,
    const content::OpenURLParams& params,
    base::OnceCallback<void(content::WebContents*)> callback) {
  DCHECK(site_instance);
  std::move(callback).Run(nullptr);
}

void ContentBrowserClient::CreateThrottlesForNavigation(
    NavigationThrottleRegistry& registry) {}

void ContentBrowserClient::CreateThrottlesForCommitWithoutUrlLoader(
    NavigationThrottleRegistry& registry) {}

std::vector<std::unique_ptr<CommitDeferringCondition>>
ContentBrowserClient::CreateCommitDeferringConditionsForNavigation(
    NavigationHandle* navigation_handle,
    content::CommitDeferringCondition::NavigationType navigation_type) {
  DCHECK(navigation_handle);
  return std::vector<std::unique_ptr<CommitDeferringCondition>>();
}

std::vector<std::unique_ptr<ProcessSelectionDeferringCondition>>
ContentBrowserClient::CreateProcessSelectionDeferringConditionsForNavigation(
    NavigationHandle& navigation_handle) {
  return std::vector<std::unique_ptr<ProcessSelectionDeferringCondition>>();
}

std::unique_ptr<NavigationUIData> ContentBrowserClient::GetNavigationUIData(
    NavigationHandle* navigation_handle) {
  return nullptr;
}

#if BUILDFLAG(IS_WIN)

bool ContentBrowserClient::PreSpawnChild(sandbox::TargetConfig* config,
                                         sandbox::mojom::Sandbox sandbox_type,
                                         ChildSpawnFlags flags) {
  return true;
}

std::optional<ContentBrowserClient::RendererSandboxPolicyExtension>
ContentBrowserClient::GetRendererSandboxPolicyExtension(
    ChildProcessId render_process_id) {
  return std::nullopt;
}

app_launch_prefetch::SubprocessType
ContentBrowserClient::GetRendererSubprocessType(
    const base::CommandLine& command_line) {
  return app_launch_prefetch::SubprocessType::kRenderer;
}

bool ContentBrowserClient::IsUtilityCetCompatible(
    const std::string& utility_sub_type) {
  return true;
}

std::wstring ContentBrowserClient::GetAppContainerSidForSandboxType(
    sandbox::mojom::Sandbox sandbox_type,
    AppContainerFlags flags) {
  // Embedders should override this method and return different SIDs for each
  // sandbox type. Note: All content level tests will run child processes in the
  // same AppContainer.
  return std::wstring(
      L"S-1-15-2-3251537155-1984446955-2931258699-841473695-1938553385-"
      L"924012148-129201922");
}

bool ContentBrowserClient::IsAppContainerDisabled(
    sandbox::mojom::Sandbox sandbox_type) {
  return false;
}

std::wstring ContentBrowserClient::GetLPACCapabilityNameForNetworkService() {
  // Embedders should override this method and return different LPAC capability
  // name. This will be used to secure the user data files required for the
  // network service.
  return std::wstring(L"lpacContentNetworkService");
}

bool ContentBrowserClient::ShouldEnableAudioProcessHighPriority() {
  // TODO(crbug.com/40242320): Delete this method when the
  // kAudioProcessHighPriorityEnabled enterprise policy is deprecated.
  return false;
}

bool ContentBrowserClient::ShouldRestrictCoreSharingOnRenderer() {
  return false;
}

std::optional<std::wstring>
ContentBrowserClient::GetWindowsSecurityAttributeName() const {
  // Embedders should override this method and return the name of the security
  // attribute previously assigned to the browser's process token.
  return std::nullopt;
}

#endif  // BUILDFLAG(IS_WIN)

std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
ContentBrowserClient::CreateURLLoaderThrottles(
    const network::ResourceRequest& request,
    BrowserContext* browser_context,
    const base::RepeatingCallback<WebContents*()>& wc_getter,
    NavigationUIData* navigation_ui_data,
    FrameTreeNodeId frame_tree_node_id,
    std::optional<int64_t> navigation_id) {
  return std::vector<std::unique_ptr<blink::URLLoaderThrottle>>();
}

std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
ContentBrowserClient::CreateURLLoaderThrottlesForKeepAlive(
    BrowserContext* browser_context,
    FrameTreeNodeId frame_tree_node_id) {
  return std::vector<std::unique_ptr<blink::URLLoaderThrottle>>();
}

ContentBrowserClient::FetchLaterURLLoaderThrottleFactory
ContentBrowserClient::CreateFetchLaterURLLoaderThrottleFactory(
    WebContents* web_contents) {
  return base::NullCallback();
}

mojo::PendingRemote<network::mojom::URLLoaderFactory>
ContentBrowserClient::CreateNonNetworkNavigationURLLoaderFactory(
    const std::string& scheme,
    FrameTreeNodeId frame_tree_node_id) {
  return {};
}

void ContentBrowserClient::
    RegisterNonNetworkWorkerMainResourceURLLoaderFactories(
        BrowserContext* browser_context,
        const std::optional<url::Origin>& request_initiator,
        network::mojom::RequestDestination request_destination,
        NonNetworkURLLoaderFactoryMap* factories) {}

void ContentBrowserClient::
    RegisterNonNetworkServiceWorkerUpdateURLLoaderFactories(
        BrowserContext* browser_context,
        NonNetworkURLLoaderFactoryMap* factories) {}

void ContentBrowserClient::RegisterNonNetworkSubresourceURLLoaderFactories(
    int render_process_id,
    int render_frame_id,
    const std::optional<url::Origin>& request_initiator_origin,
    NonNetworkURLLoaderFactoryMap* factories) {}

void ContentBrowserClient::WillCreateURLLoaderFactory(
    BrowserContext* browser_context,
    RenderFrameHost* frame,
    int render_process_id,
    URLLoaderFactoryType type,
    const url::Origin& request_initiator,
    const net::IsolationInfo& isolation_info,
    std::optional<int64_t> navigation_id,
    ukm::SourceIdObj ukm_source_id,
    network::URLLoaderFactoryBuilder& factory_builder,
    mojo::PendingRemote<network::mojom::TrustedURLLoaderHeaderClient>*
        header_client,
    bool* bypass_redirect_checks,
    bool* disable_secure_dns,
    network::mojom::URLLoaderFactoryOverridePtr* factory_override,
    scoped_refptr<base::SequencedTaskRunner> navigation_response_task_runner,
    bool is_for_network_service) {
  DCHECK(browser_context);
}

bool ContentBrowserClient::WillInterceptWebSocket(RenderFrameHost*,
                                                  BrowserContext*) {
  return false;
}

ContentBrowserClient::WebSocketOptions::WebSocketOptions() = default;
ContentBrowserClient::WebSocketOptions::~WebSocketOptions() = default;
ContentBrowserClient::WebSocketOptions::WebSocketOptions(WebSocketOptions&&) =
    default;

ContentBrowserClient::WebSocketOptions
ContentBrowserClient::GetWebSocketOptions(RenderFrameHost* frame) {
  ContentBrowserClient::WebSocketOptions options;
  options.options = network::mojom::kWebSocketOptionNone;
  return options;
}

void ContentBrowserClient::CreateWebSocket(
    RenderFrameHost* frame,
    WebSocketFactory factory,
    const GURL& url,
    const net::SiteForCookies& site_for_cookies,
    const std::optional<std::string>& user_agent,
    mojo::PendingRemote<network::mojom::WebSocketHandshakeClient>
        handshake_client,
    ContentBrowserClient::WebSocketOptions options) {
  // NOTREACHED because WillInterceptWebSocket returns false.
  NOTREACHED();
}

void ContentBrowserClient::WillCreateWebTransport(
    int process_id,
    int frame_routing_id,
    const GURL& url,
    const url::Origin& initiator_origin,
    mojo::PendingRemote<network::mojom::WebTransportHandshakeClient>
        handshake_client,
    WillCreateWebTransportCallback callback) {
  std::move(callback).Run(std::move(handshake_client), std::nullopt);
}

bool ContentBrowserClient::WillCreateRestrictedCookieManager(
    network::mojom::RestrictedCookieManagerRole role,
    BrowserContext* browser_context,
    const url::Origin& origin,
    const net::IsolationInfo& isolation_info,
    bool is_service_worker,
    int process_id,
    int frame_id,
    bool prefer_bound_cookie_context,
    mojo::PendingReceiver<network::mojom::RestrictedCookieManager>* receiver) {
  return false;
}

std::vector<std::unique_ptr<URLLoaderRequestInterceptor>>
ContentBrowserClient::WillCreateURLLoaderRequestInterceptors(
    content::NavigationUIData* navigation_ui_data,
    FrameTreeNodeId frame_tree_node_id,
    int64_t navigation_id,
    bool force_no_https_upgrade,
    scoped_refptr<base::SequencedTaskRunner> navigation_response_task_runner) {
  return std::vector<std::unique_ptr<URLLoaderRequestInterceptor>>();
}

ContentBrowserClient::URLLoaderRequestHandler ContentBrowserClient::
    CreateURLLoaderHandlerForServiceWorkerInitiatedNavigationRequest(
        FrameTreeNodeId frame_tree_node_id,
        const network::ResourceRequest& resource_request,
        int64_t navigation_id,
        scoped_refptr<base::SequencedTaskRunner>
            navigation_response_task_runner) {
  return ContentBrowserClient::URLLoaderRequestHandler();
}

void ContentBrowserClient::OnNetworkServiceCreated(
    network::mojom::NetworkService* network_service) {}

void ContentBrowserClient::ConfigureNetworkContextParams(
    BrowserContext* context,
    bool in_memory,
    const base::FilePath& relative_partition_path,
    network::mojom::NetworkContextParams* network_context_params,
    cert_verifier::mojom::CertVerifierCreationParams*
        cert_verifier_creation_params) {
  network_context_params->user_agent = GetUserAgent();
  network_context_params->accept_language = "en-us,en";
}

std::vector<base::FilePath>
ContentBrowserClient::GetNetworkContextsParentDirectory() {
  return {};
}

std::optional<base::FilePath>
ContentBrowserClient::GetNetworkContextsDataDirectory() {
  return std::nullopt;
}

std::optional<base::FilePath>
ContentBrowserClient::GetNetworkContextsCacheDirectory() {
  return std::nullopt;
}

base::DictValue ContentBrowserClient::GetNetLogConstants() {
  return base::DictValue();
}

#if BUILDFLAG(IS_ANDROID)
bool ContentBrowserClient::ShouldOverrideUrlLoading(
    FrameTreeNodeId frame_tree_node_id,
    bool browser_initiated,
    const GURL& gurl,
    const std::string& request_method,
    bool has_user_gesture,
    bool is_redirect,
    bool is_outermost_main_frame,
    bool is_prerendering,
    ui::PageTransition transition,
    bool* ignore_navigation) {
  return true;
}
#endif

bool ContentBrowserClient::SupportsAvoidUnnecessaryBeforeUnloadCheckSync() {
  return true;
}

ContentBrowserClient::ShouldAllowSameSiteRenderFrameHostChangeResult
ContentBrowserClient::ShouldAllowSameSiteRenderFrameHostChange(
    const RenderFrameHost& rfh) {
  return ShouldAllowSameSiteRenderFrameHostChangeResult::kAllowed;
}

bool ContentBrowserClient::AllowRenderingMhtmlOverHttp(
    NavigationUIData* navigation_ui_data) {
  return false;
}

bool ContentBrowserClient::ShouldForceDownloadResource(
    content::BrowserContext* browser_context,
    const GURL& url,
    const std::string& mime_type) {
  return false;
}

void ContentBrowserClient::CreateDeviceInfoService(
    RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<blink::mojom::DeviceAPIService> receiver) {}

void ContentBrowserClient::CreateManagedConfigurationService(
    RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<blink::mojom::ManagedConfigurationService> receiver) {
}

void ContentBrowserClient::CreateSecurePaymentConfirmationService(
    RenderFrameHost* render_frame_host,
    mojo::PendingReceiver<payments::mojom::SecurePaymentConfirmationService>
        receiver) {}

SerialDelegate* ContentBrowserClient::GetSerialDelegate() {
  return nullptr;
}

HidDelegate* ContentBrowserClient::GetHidDelegate() {
  return nullptr;
}

BluetoothDelegate* ContentBrowserClient::GetBluetoothDelegate() {
  return nullptr;
}

UsbDelegate* ContentBrowserClient::GetUsbDelegate() {
  return nullptr;
}

SensorDelegate* ContentBrowserClient::GetSensorDelegate() {
  return nullptr;
}

FontAccessDelegate* ContentBrowserClient::GetFontAccessDelegate() {
  return nullptr;
}

#if BUILDFLAG(ENABLE_SMART_CARD)
SmartCardDelegate* ContentBrowserClient::GetSmartCardDelegate() {
  return nullptr;
}
#endif

bool ContentBrowserClient::ShowPaymentHandlerWindow(
    content::BrowserContext* browser_context,
    const GURL& url,
    const std::optional<gfx::Size>& preferred_web_contents_size,
    base::OnceCallback<void(bool, int, int)> callback) {
  DCHECK(browser_context);
  return false;
}

bool ContentBrowserClient::IsSecurityLevelAcceptableForWebAuthn(
    content::RenderFrameHost* rfh,
    const url::Origin& caller_origin) {
  return true;
}

WebAuthenticationDelegate*
ContentBrowserClient::GetWebAuthenticationDelegate() {
  static base::NoDestructor<WebAuthenticationDelegate> delegate;
  return delegate.get();
}

#if !BUILDFLAG(IS_ANDROID)
std::unique_ptr<AuthenticatorRequestClientDelegate>
ContentBrowserClient::GetWebAuthenticationRequestDelegate(
    RenderFrameHost* render_frame_host) {
  return std::make_unique<DefaultAuthenticatorRequestClientDelegate>();
}
#endif

std::unique_ptr<net::ClientCertStore>
ContentBrowserClient::CreateClientCertStore(BrowserContext* browser_context) {
  return nullptr;
}

std::unique_ptr<LoginDelegate> ContentBrowserClient::CreateLoginDelegate(
    const net::AuthChallengeInfo& auth_info,
    WebContents* web_contents,
    BrowserContext* browser_context,
    const GlobalRequestID& request_id,
    bool is_request_for_primary_main_frame_navigation,
    bool is_request_for_navigation,
    const GURL& url,
    scoped_refptr<net::HttpResponseHeaders> response_headers,
    bool first_auth_attempt,
    bool do_not_prompt_for_login,
    GuestPageHolder* guest,
    LoginDelegate::LoginAuthRequiredCallback auth_required_callback) {
  return nullptr;
}

bool ContentBrowserClient::HandleExternalProtocol(
    const GURL& url,
    WebContents::Getter web_contents_getter,
    FrameTreeNodeId frame_tree_node_id,
    NavigationUIData* navigation_data,
    bool is_primary_main_frame,
    bool is_in_fenced_frame_tree,
    network::mojom::WebSandboxFlags sandbox_flags,
    ui::PageTransition page_transition,
    bool has_user_gesture,
    const std::optional<url::Origin>& initiating_origin,
    RenderFrameHost* initiator_document,
    const net::IsolationInfo& isolation_info,
    mojo::PendingRemote<network::mojom::URLLoaderFactory>* out_factory) {
  return true;
}

std::unique_ptr<VideoOverlayWindow>
ContentBrowserClient::CreateWindowForVideoPictureInPicture(
    VideoPictureInPictureWindowController* controller) {
  return nullptr;
}

base::ScopedClosureRunner
ContentBrowserClient::MaybeGetScopedPictureInPictureTucker(
    WebContents* web_contents) {
  return base::ScopedClosureRunner();
}

media::PictureInPictureEventsInfo::AutoPipInfo
ContentBrowserClient::GetAutoPipInfo(const WebContents& web_contents) const {
  return media::PictureInPictureEventsInfo::AutoPipInfo();
}

void ContentBrowserClient::RegisterRendererPreferenceWatcher(
    BrowserContext* browser_context,
    mojo::PendingRemote<blink::mojom::RendererPreferenceWatcher> watcher) {
  // |browser_context| may be null (e.g. during shutdown of a service worker).
}

bool ContentBrowserClient::CanAcceptUntrustedExchangesIfNeeded() {
  return false;
}

void ContentBrowserClient::OnNetworkServiceDataUseUpdate(
    GlobalRenderFrameHostId render_frame_host_id,
    int32_t network_traffic_annotation_id_hash,
    base::ByteSize recv_bytes,
    base::ByteSize sent_bytes) {}

base::FilePath ContentBrowserClient::GetSandboxedStorageServiceDataDirectory() {
  return base::FilePath();
}

bool ContentBrowserClient::ShouldSandboxAudioService() {
  return base::FeatureList::IsEnabled(features::kAudioServiceSandbox);
}

bool ContentBrowserClient::ShouldSandboxNetworkService() {
  return sandbox::policy::features::IsNetworkSandboxEnabled();
}

bool ContentBrowserClient::ShouldSandboxWebNNCompilerService() {
  return !base::CommandLine::ForCurrentProcess()->HasSwitch(
      sandbox::policy::switches::kDisableWebNNCompilerSandbox);
}

bool ContentBrowserClient::ShouldRunOutOfProcessSystemDnsResolution() {
// This is only useful on Linux desktop and Android where system DNS
// resolution cannot always run in a sandboxed network process. The Mac and
// Windows sandboxing systems allow us to specify system DNS resolution as an
// allowed action, and ChromeOS uses a simple, known system DNS configuration
// that can be adequately sandboxed.
// Currently Android's network service will not run out of process or sandboxed,
// so OutOfProcessSystemDnsResolution is not currently enabled on Android.
#if BUILDFLAG(IS_LINUX)
  return true;
#else
  return false;
#endif
}

net::InsecureDnsMode ContentBrowserClient::GetInitialInsecureDnsMode() {
  return net::InsecureDnsMode::kDisabled;
}

std::string ContentBrowserClient::GetProduct() {
  return std::string();
}

std::string ContentBrowserClient::GetUserAgent() {
  return std::string();
}

blink::UserAgentMetadata ContentBrowserClient::GetUserAgentMetadata() {
  return blink::UserAgentMetadata();
}

std::optional<gfx::ImageSkia> ContentBrowserClient::GetProductLogo() {
  return std::nullopt;
}

bool ContentBrowserClient::IsBuiltinComponent(BrowserContext* browser_context,
                                              const url::Origin& origin) {
  return false;
}

void ContentBrowserClient::StartRtcDiagnosticLogging(
    RenderFrameHost& frame_host,
    const base::Uuid& session_id,
    bool should_upload_on_stop,
    const base::flat_map<std::string, std::string>& metadata,
    base::OnceClosure callback) {
  std::move(callback).Run();
}

void ContentBrowserClient::FinishRtcDiagnosticLogging(
    RenderFrameHost& frame_host,
    const base::flat_map<std::string, std::string>& metadata,
    base::OnceClosure callback) {
  std::move(callback).Run();
}

void ContentBrowserClient::CancelRtcDiagnosticLogging(
    RenderFrameHost& frame_host,
    base::OnceClosure callback) {
  std::move(callback).Run();
}

bool ContentBrowserClient::ShouldBlockRendererDebugURL(
    const GURL& url,
    BrowserContext* context,
    RenderFrameHost* render_frame_host) {
  return false;
}

std::optional<base::TimeDelta>
ContentBrowserClient::GetSpareRendererDelayForSiteURL(const GURL& site_url) {
  return std::nullopt;
}

#if BUILDFLAG(IS_ANDROID)
ContentBrowserClient::WideColorGamutHeuristic
ContentBrowserClient::GetWideColorGamutHeuristic() {
  return WideColorGamutHeuristic::kNone;
}

std::unique_ptr<TtsEnvironmentAndroid>
ContentBrowserClient::CreateTtsEnvironmentAndroid() {
  return nullptr;
}

bool ContentBrowserClient::
    ShouldObserveContainerViewLocationForDialogOverlays() {
  return false;
}
#endif

base::flat_set<std::string>
ContentBrowserClient::GetPluginMimeTypesWithExternalHandlers(
    BrowserContext* browser_context) {
  return base::flat_set<std::string>();
}

void ContentBrowserClient::AugmentNavigationDownloadPolicy(
    RenderFrameHost* frame_host,
    bool user_gesture,
    blink::NavigationDownloadPolicy* download_policy) {}

void ContentBrowserClient::GetMediaDeviceIDSalt(
    content::RenderFrameHost* rfh,
    const net::SiteForCookies& site_for_cookies,
    const blink::StorageKey& storage_key,
    base::OnceCallback<void(bool, const std::string&)> callback) {
  std::move(callback).Run(false, rfh->GetBrowserContext()->UniqueId());
}

base::OnceClosure ContentBrowserClient::FetchRemoteSms(
    content::WebContents* web_contents,
    const std::vector<url::Origin>& origin_list,
    base::OnceCallback<void(std::optional<std::vector<url::Origin>>,
                            std::optional<std::string>,
                            std::optional<content::SmsFetchFailureType>)>
        callback) {
  return base::NullCallback();
}

void ContentBrowserClient::ReportLegacyTechEvent(
    content::RenderFrameHost* render_frame_host,
    const std::string& type,
    const GURL& url,
    const GURL& frame_url,
    const std::string& filename,
    uint64_t line,
    uint64_t column,
    std::optional<LegacyTechCookieIssueDetails> cookie_issue_details) {}

std::optional<GURL>
ContentBrowserClient::MaybeOverrideSourceURLForClipboardAccess(
    RenderFrameHost* render_frame_host,
    const GURL& original_url) {
  DCHECK(render_frame_host);
  return std::nullopt;
}

BrowserContext* ContentBrowserClient::GetUserBrowserContext(
    WebContents& web_contents) {
  return web_contents.GetBrowserContext();
}

bool ContentBrowserClient::IsClipboardPasteAllowed(
    content::RenderFrameHost* render_frame_host) {
  return true;
}

bool ContentBrowserClient::IsClipboardAllowedForServiceWorker(
    const url::Origin& origin) {
  return false;
}

#if BUILDFLAG(IS_CHROMEOS)
bool ContentBrowserClient::CanUseFileSystemCustomData(
    const url::Origin& origin) const {
  return false;
}
#endif

void ContentBrowserClient::IsClipboardPasteAllowedByPolicy(
    const ClipboardEndpoint& source,
    const ClipboardEndpoint& destination,
    const ui::ClipboardMetadata& metadata,
    ClipboardPasteData clipboard_paste_data,
    IsClipboardPasteAllowedCallback callback) {
  std::move(callback).Run(std::move(clipboard_paste_data));
}

void ContentBrowserClient::IsClipboardCopyAllowedByPolicy(
    const ClipboardEndpoint& source,
    const ui::ClipboardMetadata& metadata,
    const ClipboardPasteData& data,
    IsClipboardCopyAllowedCallback callback) {
  std::move(callback).Run(metadata.format_type, data, std::nullopt);
}

bool ContentBrowserClient::IsDragAllowedByPolicy(
    const ClipboardEndpoint& source,
    const DropData& drop_data) {
  return true;
}

void ContentBrowserClient::CheckFileChooserFilesAllowedByPolicy(
    RenderFrameHost* render_frame_host,
    std::vector<blink::mojom::FileChooserFileInfoPtr> files,
    blink::mojom::FileChooserParams_Mode mode,
    CheckFileChooserFilesAllowedCallback callback) {
  std::move(callback).Run(std::move(files));
}

#if BUILDFLAG(ENABLE_VR)
XrIntegrationClient* ContentBrowserClient::GetXrIntegrationClient() {
  return nullptr;
}
#endif

void ContentBrowserClient::BindBrowserControlInterface(
    mojo::ScopedMessagePipeHandle pipe) {}

bool ContentBrowserClient::ShouldInheritCrossOriginEmbedderPolicyImplicitly(
    const GURL& url) {
  return false;
}

bool ContentBrowserClient::ShouldServiceWorkerInheritPolicyContainerFromCreator(
    const GURL& url) {
  return url.SchemeIsLocal();
}

bool ContentBrowserClient::
    ShouldServiceWorkerRequireForegroundPriorityDuringStartup(
        const GURL& script_url) {
  return false;
}

void ContentBrowserClient::GrantAdditionalRequestPrivilegesToWorkerProcess(
    int child_id,
    const GURL& script_url) {}

ContentBrowserClient::LocalNetworkAccessRequestPolicyOverride
ContentBrowserClient::ShouldOverrideLocalNetworkAccessRequestPolicy(
    BrowserContext* browser_context,
    const url::Origin& origin) {
  return LocalNetworkAccessRequestPolicyOverride::kDefault;
}

bool ContentBrowserClient::IsJitDisabledForSite(BrowserContext* browser_context,
                                                const GURL& site_url) {
  return false;
}

bool ContentBrowserClient::AreV8OptimizationsEnabledForSite(
    BrowserContext* browser_context,
    const std::optional<base::SafeRef<ProcessSelectionUserData>>&
        process_selection_user_data,
    const GURL& site_url) {
  return true;
}

bool ContentBrowserClient::DisallowV8FeatureFlagOverridesForSite(
    const GURL& site_url) {
  return false;
}

bool ContentBrowserClient::IsAndroidAdvancedProtectionEnabled() {
  return false;
}

ukm::UkmService* ContentBrowserClient::GetUkmService() {
  return nullptr;
}

blink::mojom::OriginTrialsSettingsPtr
ContentBrowserClient::GetOriginTrialsSettings() {
  return nullptr;
}

void ContentBrowserClient::OnKeepaliveRequestStarted(BrowserContext*) {}

void ContentBrowserClient::OnKeepaliveRequestFinished() {}

base::ScopedClosureRunner
ContentBrowserClient::AcquireFetchKeepAliveRequestHold(BrowserContext&) {
  return base::ScopedClosureRunner();
}

void ContentBrowserClient::SuppressXSLTDeprecationBanner(RenderFrameHost*) {}

#if BUILDFLAG(IS_MAC)
bool ContentBrowserClient::SetupEmbedderSandboxParameters(
    sandbox::mojom::Sandbox sandbox_type,
    sandbox::SandboxSerializer* serializer) {
  return false;
}
#endif  // BUILDFLAG(IS_MAC)

void ContentBrowserClient::GetHyphenationDictionary(
    base::OnceCallback<void(const base::FilePath&)>) {}

bool ContentBrowserClient::HasErrorPage(int http_status_code) {
  return false;
}

std::unique_ptr<webid::DialogController>
ContentBrowserClient::CreateIdentityRequestDialogController(
    WebContents* web_contents) {
  return std::make_unique<webid::DialogController>();
}

std::unique_ptr<DigitalIdentityProvider>
ContentBrowserClient::CreateDigitalIdentityProvider() {
  return nullptr;
}

std::unique_ptr<NativeIdpFetcher> ContentBrowserClient::CreateNativeIdpFetcher(
    const url::Origin& idp_origin) {
  return nullptr;
}

bool ContentBrowserClient::SuppressDifferentOriginSubframeJSDialogs(
    BrowserContext* browser_context) {
  return base::FeatureList::IsEnabled(
      features::kSuppressDifferentOriginSubframeJSDialogs);
}

std::unique_ptr<AnchorElementPreconnectDelegate>
ContentBrowserClient::CreateAnchorElementPreconnectDelegate(
    RenderFrameHost& render_frame_host) {
  return nullptr;
}

std::unique_ptr<PrefetchServiceDelegate>
ContentBrowserClient::CreatePrefetchServiceDelegate(
    BrowserContext* browser_context) {
  return nullptr;
}

std::unique_ptr<PrerenderWebContentsDelegate>
ContentBrowserClient::CreatePrerenderWebContentsDelegate() {
  return std::make_unique<PrerenderWebContentsDelegate>();
}

bool ContentBrowserClient::IsFindInPageDisabledForOrigin(
    const url::Origin& origin) {
  return false;
}

void ContentBrowserClient::OnWebContentsCreated(WebContents* web_contents) {}

bool ContentBrowserClient::ShouldDisableOriginAgentClusterDefault(
    BrowserContext* browser_context) {
  return false;
}

bool ContentBrowserClient::ShouldPreconnectNavigation(
    RenderFrameHost* render_frame_host) {
  return false;
}

mojom::AlternativeErrorPageOverrideInfoPtr
ContentBrowserClient::GetAlternativeErrorPageOverrideInfo(
    content::NavigationHandle& navigation_handle,
    content::RenderFrameHost* render_frame_host,
    content::BrowserContext* browser_context,
    int32_t error_code) {
  return nullptr;
}

bool ContentBrowserClient::ShouldSendOutermostOriginToRenderer(
    const url::Origin& outermost_origin) {
  return false;
}

bool ContentBrowserClient::IsFileSystemURLNavigationAllowed(
    content::BrowserContext* browser_context,
    const GURL& url) {
  return false;
}

#if BUILDFLAG(IS_ANDROID)
bool ContentBrowserClient::IsContentSchemeURLNavigationAllowed(
    const GURL& url) {
  return !base::FeatureList::IsEnabled(
      features::kBlockContentUriNavigationByDefault);
}
#endif

base::FilePath ContentBrowserClient::GetChildProcessPath(
    int flags,
    ChildProcessId child_process_id) {
  return base::FilePath();
}

bool ContentBrowserClient::AreIsolatedWebAppsEnabled(
    BrowserContext* browser_context) {
  // The whole logic of the IWAs lives in //chrome. So IWAs should be
  // enabled at that layer.
  return false;
}

bool ContentBrowserClient::AreDeprecatedAutomaticBeaconCredentialsAllowed(
    content::BrowserContext* browser_context,
    const GURL& destination_url,
    const url::Origin& top_frame_origin) {
  return false;
}

bool ContentBrowserClient::
    IsTransientActivationRequiredForShowFileOrDirectoryPicker(
        WebContents* web_contents) {
  return true;
}

bool ContentBrowserClient::IsFileSystemAccessApiFilePickerAllowed(
    WebContents* web_contents) {
  return true;
}

bool ContentBrowserClient::ShouldUseFirstPartyStorageKey(
    const url::Origin& origin) {
  return false;
}

RenderFrameHost* ContentBrowserClient::GetEffectiveTopFrameForPartitioning(
    RenderFrameHost* render_frame_host) {
  return nullptr;
}

RenderFrameHost* ContentBrowserClient::GetPostMessageTargetOverride(
    RenderFrameHost* target_rfh,
    const std::optional<blink::LocalFrameToken>& source_frame_token,
    const url::Origin& source_origin,
    const std::optional<url::Origin>& target_origin) {
  return nullptr;
}

bool ContentBrowserClient::IsSecureContextRoot(
    RenderFrameHost* parent_frame,
    FrameTreeNodeId frame_tree_node_id,
    const GURL& url) {
  return false;
}

std::optional<url::Origin>
ContentBrowserClient::GetOwnerOriginForGeneratedDocument(
    NavigationHandle& navigation_handle) {
  return std::nullopt;
}

bool ContentBrowserClient::IsCrossOriginSubframeAllowedToShowFilePicker(
    RenderFrameHost* render_frame_host,
    const url::Origin& requesting_origin) {
  return false;
}

std::optional<network::ParsedPermissionsPolicy>
ContentBrowserClient::GetContainerPolicyOverrideForCommit(
    NavigationHandle& navigation_handle) {
  return std::nullopt;
}

bool ContentBrowserClient::ShouldSkipBeforeUnloadDialog(
    content::RenderFrameHost* rfh) {
  return false;
}

std::unique_ptr<base::ResponsivenessCalculatorDelegate>
ContentBrowserClient::CreateResponsivenessCalculatorDelegate() {
  return nullptr;
}

void ContentBrowserClient::GetCloudIdentifiers(
    const storage::FileSystemURL& url,
    FileSystemAccessPermissionContext::HandleType handle_type,
    GetCloudIdentifiersCallback callback) {
  mojo::ReportBadMessage("Cloud identifiers not supported on this platform");
  std::move(callback).Run(
      blink::mojom::FileSystemAccessError::New(
          blink::mojom::FileSystemAccessStatus::kNotSupportedError,
          base::File::Error::FILE_ERROR_FAILED,
          "Cloud identifiers are not supported on this platform"),
      {});
  return;
}

bool ContentBrowserClient::
    ShouldAllowBackForwardCacheForCacheControlNoStorePage(
        content::BrowserContext* browser_context) {
  return true;
}

bool ContentBrowserClient::IsUrlAllowedForBackForwardCache(
    content::BrowserContext* browser_context,
    const GURL& url) {
  return true;
}

bool ContentBrowserClient::IsBlobUrlPartitioningEnabled(
    content::BrowserContext* browser_context) {
  return true;
}

bool ContentBrowserClient::IsClearWindowNameForNewBrowsingContextGroupAllowed(
    content::BrowserContext* browser_context) {
  return true;
}

bool ContentBrowserClient::UseOutermostMainFrameOrEmbedderForSubCaptureTargets()
    const {
  return false;
}

void ContentBrowserClient::PreferenceRankAudioDeviceInfos(
    BrowserContext* browser_context,
    blink::WebMediaDeviceInfoArray& infos) {}
void ContentBrowserClient::PreferenceRankVideoDeviceInfos(
    BrowserContext* browser_context,
    blink::WebMediaDeviceInfoArray& infos) {}

void ContentBrowserClient::MaybePrewarmHttpDiskCache(
    BrowserContext& browser_context,
    const std::optional<url::Origin>& initiator_origin,
    const GURL& navigation_url) {}

void ContentBrowserClient::NotifyMultiCaptureStateChanged(
    GlobalRenderFrameHostId capturer_rfh_id,
    const std::string& label,
    MultiCaptureChanged state,
    base::OnceClosure stop_callback) {}

bool ContentBrowserClient::ShouldEnableBtm(BrowserContext* browser_context) {
  return true;
}

uint64_t ContentBrowserClient::GetBtmRemoveMask() {
  return kDefaultBtmRemoveMask;
}

bool ContentBrowserClient::ShouldBtmDeleteInteractionRecords(
    uint64_t remove_mask) {
  return remove_mask & BrowsingDataRemover::DATA_TYPE_COOKIES;
}

bool ContentBrowserClient::ShouldSuppressAXLoadComplete(RenderFrameHost* rfh) {
  return false;
}

void ContentBrowserClient::ShowCaptionSettings(RenderFrameHost* rfh) {}

void ContentBrowserClient::BindAIManager(
    BrowserContext* browser_context,
    base::SupportsUserData* context_user_data,
    RenderFrameHost* rfh,
    mojo::PendingReceiver<blink::mojom::AIManager> receiver) {
  EchoAIManagerImpl::Create(std::move(receiver));
}

void ContentBrowserClient::BindTranslationManager(
    RenderProcessHost* process_host,
    BrowserContext* browser_context,
    base::SupportsUserData* context_user_data,
    const url::Origin& origin,
    mojo::PendingReceiver<blink::mojom::TranslationManager> receiver) {}

namespace {
// TODO(https://crbug.com/383035345): Use BASE_FEATURE_PARAM.
const base::FeatureParam<std::string> kLanguageDetectionLocalFileModelPath{
    &blink::features::kLanguageDetectionAPI,
    "language_detection_local_file_model_path", ""};

// We need to initialize the provider after it is created. This should not be
// inside `GetContentLanguageDetectionDriver` or it will be performed on every
// call.
language_detection::LanguageDetectionModelProvider*
CreateLanguageDetectionModelProvider() {
  auto* provider = new language_detection::LanguageDetectionModelProvider(
      base::ThreadPool::CreateSequencedTaskRunner(
          {base::MayBlock(), base::TaskPriority::BEST_EFFORT}));
  const std::string model_file_path =
      kLanguageDetectionLocalFileModelPath.Get();
  if (model_file_path.length()) {
    provider->ReplaceModelFile(base::FilePath::FromASCII(model_file_path));
  } else {
    // There is no model and there's not going to be one. If we don't call this
    // the provider will queue requests, expecting that some time in the future
    // a model will become available.
    provider->UnloadModelFile();
  }
  return provider;
}

// Returns a singleton of `ContentLanguageDetectionDriver`. This will provide
// the model from a flag-param path.
language_detection::ContentLanguageDetectionDriver&
GetContentLanguageDetectionDriver() {
  static base::NoDestructor<language_detection::ContentLanguageDetectionDriver>
      driver(CreateLanguageDetectionModelProvider());
  return *driver.get();
}
}  // namespace

void ContentBrowserClient::BindLanguageDetectionDriver(
    content::BrowserContext* browser_context,
    base::SupportsUserData* context_user_data,
    mojo::PendingReceiver<
        language_detection::mojom::ContentLanguageDetectionDriver> receiver) {
  if (base::FeatureList::IsEnabled(blink::features::kLanguageDetectionAPI)) {
    GetContentLanguageDetectionDriver().AddReceiver(std::move(receiver));
  }
}

void ContentBrowserClient::BindTextDetection(
    BrowserContext* browser_context,
    ExecutionContextData& context_data,
    mojo::PendingReceiver<shape_detection::mojom::TextDetection> receiver) {
  GetShapeDetectionService()->BindTextDetection(std::move(receiver));
}

#if !BUILDFLAG(IS_ANDROID)
void ContentBrowserClient::QueryInstalledWebAppsByManifestId(
    const GURL& frame_url,
    const GURL& manifest_id,
    content::BrowserContext* browser_context,
    base::OnceCallback<void(std::optional<blink::mojom::RelatedApplication>)>
        callback) {
  std::move(callback).Run(std::nullopt);
}
#endif  // !BUILDFLAG(IS_ANDROID)

bool ContentBrowserClient::AllowNonActivatedCrossOriginPaintHolding() {
  return false;
}

std::optional<network::CrossOriginEmbedderPolicy>
ContentBrowserClient::MaybeOverrideLocalURLCrossOriginEmbedderPolicy(
    content::NavigationHandle* navigation_handle) {
  return std::nullopt;
}

bool ContentBrowserClient::ShouldEnableSubframeZoom() {
  return false;
}

bool ContentBrowserClient::ShouldPrioritizeForBackForwardCache(
    BrowserContext* browser_context,
    const GURL& url) {
  return false;
}

bool ContentBrowserClient::IsRendererProcessPriorityEnabled() {
  return true;
}

std::vector<std::unique_ptr<KeepAliveRequestTracker>>
ContentBrowserClient::MaybeCreateKeepAliveRequestTracker(
    const network::ResourceRequest& request,
    std::optional<ukm::SourceId> ukm_source_id,
    content::BrowserContext* browser_context,
    KeepAliveRequestTracker::IsContextDetachedCallback
        is_context_detached_callback) {
  return {};
}

std::optional<std::vector<std::u16string>>
ContentBrowserClient::GetClipboardTypesIfPolicyApplied(
    const ui::ClipboardSequenceNumberToken& seqno) {
  return std::nullopt;
}

#if !BUILDFLAG(IS_ANDROID)
bool ContentBrowserClient::ShouldDisallowCredentialRequest(
    WebContents* web_contents) {
  return false;
}
#endif  // !BUILDFLAG(IS_ANDROID)

bool ContentBrowserClient::ShouldAnimateBackForwardTransitions() {
#if BUILDFLAG(IS_ANDROID)
  return NavigationTransitionConfig::SupportsBackForwardTransitions({});
#else
  return false;
#endif
}

std::optional<int> ContentBrowserClient::GetCpuPerformanceTierOverride(
    BrowserContext* browser_context) {
  return std::nullopt;
}

void ContentBrowserClient::RecordAssistedLogin(AssistedLoginType login_type) {}

std::optional<bool> ContentBrowserClient::GetOverrideValueForStaticStorageQuota(
    BrowserContext* browser_context) {
  return std::nullopt;
}
std::string ContentBrowserClient::GetDnsTxtResolverUrlPrefix() {
  return std::string();
}

bool ContentBrowserClient::ShouldAllowPrefetchRedirection(
    content::BrowserContext& browser_context,
    const GURL& url,
    const std::string& embedder_histogram_suffix) {
  return true;
}

void ContentBrowserClient::ModifyRequestHeadersForPrefetch(
    const GURL& url,
    std::vector<std::string>& removed_headers,
    net::HttpRequestHeaders& modified_headers,
    net::HttpRequestHeaders& modified_cors_exempt_headers) {}

void ContentBrowserClient::UpdateCorsExemptHeaderForPrefetch(
    network::mojom::NetworkContextParams* params) {}

bool ContentBrowserClient::OriginSupportsConcreteCrossOriginIsolation(
    content::BrowserContext* browser_context,
    const url::Origin& origin) {
  return true;
}

bool ContentBrowserClient::IsFullscreenAllowedForUnfocusedWebContents(
    content::WebContents* unfocused_web_contents) {
  return false;
}

#if BUILDFLAG(IS_ANDROID)
bool ContentBrowserClient::ShouldAllowSystemUiPopups(
    content::WebContents* web_contents) {
  return true;
}
#endif

bool ContentBrowserClient::IsExemptFromWindowSizeCheck(const GURL& url) {
  return url.SchemeIs(kChromeUIScheme) || url.SchemeIs(kChromeDevToolsScheme);
}

bool ContentBrowserClient::IsNoStatePrefetch(WebContents* web_contents) {
  return false;
}

}  // namespace content
