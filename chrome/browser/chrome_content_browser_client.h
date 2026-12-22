// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CHROME_CONTENT_BROWSER_CLIENT_H_
#define CHROME_BROWSER_CHROME_CONTENT_BROWSER_CLIENT_H_

#include <stddef.h>

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/gtest_prod_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/supports_user_data.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/startup_data.h"
#include "chrome/common/renderer_configuration.mojom.h"
#include "components/file_access/scoped_file_access.h"
#include "components/guest_view/buildflags/buildflags.h"
#include "components/on_device_translation/buildflags/buildflags.h"
#include "components/safe_browsing/buildflags.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/digital_identity_provider.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/legacy_tech_cookie_issue_details.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/alternative_error_page_override_info.mojom-forward.h"
#include "content/public/common/child_process_id.h"
#include "media/base/picture_in_picture_events_info.h"
#include "media/media_buildflags.h"
#include "media/mojo/mojom/speech_recognizer.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "net/base/network_handle.h"
#include "net/cookies/cookie_setting_override.h"
#include "pdf/buildflags.h"
#include "services/device/public/cpp/geolocation/buildflags.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy_declaration.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/screen_ai/buildflags/buildflags.h"
#include "services/shape_detection/public/mojom/textdetection.mojom-forward.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom-forward.h"
#include "third_party/blink/public/mojom/on_device_translation/translation_manager.mojom-forward.h"
#include "third_party/blink/public/mojom/worker/shared_worker_info.mojom.h"
#include "third_party/blink/public/public_buildflags.h"
#include "ui/base/clipboard/clipboard_metadata.h"
#include "ui/base/mojom/window_open_disposition.mojom-forward.h"

#if BUILDFLAG(IS_WIN)
#include "base/callback_list.h"
#endif

class ChromeContentBrowserClientParts;
#if !BUILDFLAG(IS_ANDROID)
class FetchKeepAliveProcessManager;
#endif
class PrefRegistrySimple;
class ScopedKeepAlive;

namespace base {
class CommandLine;
class ResponsivenessCalculatorDelegate;
class ScopedClosureRunner;
}  // namespace base

#if BUILDFLAG(IS_WIN)
namespace features {
BASE_DECLARE_FEATURE(kSeparateRendererAlpfBucket);
}  // namespace features
#endif

namespace blink {
namespace mojom {
class WindowFeatures;
}  // namespace mojom
namespace web_pref {
struct WebPreferences;
}  // namespace web_pref
class Manifest;
class StorageKey;
class URLLoaderThrottle;
}  // namespace blink

namespace blocked_content {
class PopupNavigationDelegate;
}  // namespace blocked_content

namespace extensions {
class Extension;
}  // namespace extensions

namespace content {
class BrowserContext;
class BtmService;
class ExecutionContextData;
class NavigationHandle;
class RenderFrameHost;
enum class SmsFetchFailureType;
struct ServiceWorkerVersionBaseInfo;
}  // namespace content

namespace gfx {
class Size;
}  // namespace gfx

namespace net {
class IsolationInfo;
class SiteForCookies;
}  // namespace net

namespace optimization_guide {
class ModelBrokerClient;
}  // namespace optimization_guide

namespace safe_browsing {
class AsyncCheckTracker;
class RealTimeUrlLookupServiceBase;
class UrlCheckerDelegate;

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
class SafeBrowsingService;
#endif

namespace hash_realtime_utils {
enum class HashRealTimeSelection;
}
}  // namespace safe_browsing

namespace url {
class Origin;
}  // namespace url

namespace user_prefs {
class PrefRegistrySyncable;
}  // namespace user_prefs

namespace version_info {
enum class Channel;
}  // namespace version_info

class ChromeDirectSocketsDelegate;
class ChromeHidDelegate;
class ChromeSensorDelegate;
class ChromeSerialDelegate;
class ChromeBluetoothDelegate;
class ChromeUsbDelegate;
class ChromeWebAuthenticationDelegateBase;
class HttpAuthCoordinator;
class MainThreadStackSamplingProfiler;
class WindowsSystemTracingClient;
struct NavigateParams;

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
class Profile;
#endif

#if BUILDFLAG(ENABLE_VR)
namespace vr {
class ChromeXrIntegrationClient;
}
#endif

class ChromeContentBrowserClient : public content::ContentBrowserClient {
 public:
  using PopupNavigationDelegateFactory =
      std::unique_ptr<blocked_content::PopupNavigationDelegate> (*)(
          NavigateParams);
  using ClipboardPasteData = content::ClipboardPasteData;

  static PopupNavigationDelegateFactory&
  GetPopupNavigationDelegateFactoryForTesting();

  ChromeContentBrowserClient();
#if BUILDFLAG(IS_WIN)
  // `launched_from_main_dll_loader` is true when the process was launched via
  // `MainDllLoader` (`ChromeMain()` in `chrome.dll`), where `chrome.dll`,
  // `chrome_elf.dll`, and optionally `chrome_renderer.dll` exist as separate
  // DLLs rather than a monolithic test/fuzzer binary.
  explicit ChromeContentBrowserClient(bool launched_from_main_dll_loader);
#endif

  ChromeContentBrowserClient(const ChromeContentBrowserClient&) = delete;
  ChromeContentBrowserClient& operator=(const ChromeContentBrowserClient&) =
      delete;

  ~ChromeContentBrowserClient() override;

  // TODO(crbug.com/41356866): This file is about calls from content/ out
  // to chrome/ to get values or notify about events, but both of these
  // functions are from chrome/ to chrome/ and don't involve content/ at all.
  // That suggests they belong somewhere else at the chrome/ layer.
  static void RegisterLocalStatePrefs(PrefRegistrySimple* registry);
  static void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);

  // Notification that the application locale has changed. This allows us to
  // update our I/O thread cache of this value.
  static void SetApplicationLocale(const std::string& locale);

  // Disables caching of the advanced-protection state in
  // ShouldEnableStrictSiteIsolation().
  static void DisableAdvancedProtectionCachingForTests();

  // content::ContentBrowserClient:
  std::unique_ptr<content::BrowserMainParts> CreateBrowserMainParts(
      bool is_integration_test) override;
  void PostAfterStartupTask(
      const base::Location& from_here,
      const scoped_refptr<base::SequencedTaskRunner>& task_runner,
      base::OnceClosure task) override;
  bool IsBrowserStartupComplete() override;
  void SetBrowserStartupIsCompleteForTesting() override;
  bool IsShuttingDown() override;
  void ThreadPoolWillTerminate() override;
  content::StoragePartitionConfig GetStoragePartitionConfigForSite(
      content::BrowserContext* browser_context,
      const GURL& site) override;
  std::unique_ptr<content::WebContentsViewDelegate> GetWebContentsViewDelegate(
      content::WebContents* web_contents) override;
  void RenderProcessWillLaunch(content::RenderProcessHost* host) override;
  bool AllowGpuLaunchRetryOnIOThread() override;
  std::optional<GURL> GetEffectiveURL(content::BrowserContext* browser_context,
                                      const GURL& url) override;
  void OnRendererProcessLockedStateUpdated(content::RenderProcessHost* host,
                                           const GURL& site_url) override;
  bool ShouldCompareEffectiveURLsForSiteInstanceSelection(
      content::BrowserContext* browser_context,
      content::SiteInstance* candidate_site_instance,
      bool is_outermost_main_frame,
      const GURL& candidate_url,
      const GURL& destination_url) override;
  bool ShouldUseProcessPerSite(
      content::BrowserContext* browser_context,
      const content::SecurityPrincipal& security_principal) override;
  bool ShouldReuseAnyExistingProcessForNewMainFrameSiteInstance(
      content::BrowserContext* browser_context,
      const GURL& site_instance_original_url) override;
  bool ShouldAllowProcessPerSiteForMultipleMainFrames(
      content::BrowserContext* context) override;
  bool ShouldUseSpareRenderProcessHost(
      content::BrowserContext* browser_context,
      const GURL& site_url,
      std::optional<SpareProcessRefusedByEmbedderReason>& refused_reason)
      override;
  bool CanBrowserContextUseSpareRenderProcessHost(
      content::BrowserContext* browser_context) override;
  bool DoesSiteRequireDedicatedProcess(content::BrowserContext* browser_context,
                                       const GURL& effective_site_url) override;
  bool ShouldAllowCrossProcessSandboxedFrameForPrecursor(
      content::BrowserContext* browser_context,
      const GURL& precursor,
      const GURL& url) override;
  bool DoesWebUIUrlRequireProcessLock(const GURL& url) override;
  bool ShouldTreatAsFirstPartyWhenTopLevel(
      const url::Origin& top_frame_origin,
      bool is_embedded_origin_secure) override;
  bool ShouldIgnoreSameSiteCookieRestrictionsWhenTopLevel(
      const url::Origin& top_frame_origin,
      const GURL& current_url_chain_entry) override;
  std::string GetSiteDisplayNameForCdmProcess(
      content::BrowserContext* browser_context,
      const GURL& site_url) override;
  void OverrideURLLoaderFactoryParams(
      content::BrowserContext* browser_context,
      const url::Origin& origin,
      bool is_for_isolated_world,
      bool is_for_service_worker,
      network::mojom::URLLoaderFactoryParams* factory_params) override;
  void GetAdditionalWebUISchemes(
      std::vector<std::string>* additional_schemes) override;
  bool IsInternalScheme(const GURL& url) override;
  void GetAdditionalViewSourceSchemes(
      std::vector<std::string>* additional_schemes) override;
  network::mojom::IPAddressSpace DetermineAddressSpaceFromURL(
      const GURL& url) override;
  void LogWebUIUsage(const GURL& web_ui_url, content::WebUI* web_ui) override;
  bool IsWebUIAllowedToMakeNetworkRequests(const url::Origin& origin) override;
  bool ShouldAllowMojoJsBindingsForFrame(
      content::RenderFrameHost& render_frame_host) override;
  bool IsHandledURL(const GURL& url) override;
  bool HasCustomSchemeHandler(content::BrowserContext* browser_context,
                              const std::string& scheme) override;
  bool HasWebRequestAPIProxy(content::BrowserContext* browser_context) override;
  bool CanCommitURL(content::RenderProcessHost* process_host,
                    const GURL& url) override;
  void OverrideNavigationParams(
      std::optional<GURL> source_process_site_url,
      ui::PageTransition* transition,
      bool* is_renderer_initiated,
      content::Referrer* referrer,
      std::optional<url::Origin>* initiator_origin) override;
  void CrossProcessSubframeRenderProcessGone(
      content::RenderFrameHost* render_frame_host) override;
  bool ShouldStayInParentProcessForNTP(const GURL& url,
                                       const GURL& parent_site_url) override;
  bool IsSuitableHost(
      content::RenderProcessHost* process_host,
      const content::SecurityPrincipal& security_principal) override;
  bool MayReuseHost(content::RenderProcessHost* process_host) override;
  size_t GetProcessCountToIgnoreForLimit() override;
  bool SupportsBaselinePermissionsPolicyForIsolatedApp() override;
  std::vector<blink::mojom::IsolatedAppPermissionPolicyEntryPtr>
  GetBaselinePermissionsPolicyForIsolatedApp(
      content::BrowserContext* browser_context,
      const url::Origin& app_origin) override;
  void EnsureRequiredHeadersForIsolatedApp(
      content::BrowserContext* browser_context,
      const GURL& url,
      network::mojom::URLResponseHead* response_head,
      const std::optional<content::FrameTreeNodeId>& frame_tree_node) override;
  bool ShouldEmbeddedFramesTryToReuseExistingProcess(
      content::RenderFrameHost* outermost_main_frame) override;
  void SiteInstanceGotProcessAndSite(
      content::SiteInstance* site_instance) override;
  bool ShouldSwapBrowsingInstancesForNavigation(
      content::SiteInstance* site_instance,
      const GURL& current_effective_url,
      const GURL& destination_effective_url) override;
  std::vector<url::Origin> GetOriginsRequiringDedicatedProcess() override;
  void WillComputeSiteForNavigation(content::BrowserContext* browser_context,
                                    const GURL& url) override;
  bool IsAndroidAdvancedProtectionEnabled() override;
  bool IsFullscreenAllowedForUnfocusedWebContents(
      content::WebContents* unfocused_web_contents) override;
  bool ShouldEnableStrictSiteIsolation() override;
  std::optional<bool> GetOverrideValueForOriginKeyedProcesses() override;
  bool ShouldDisableSiteIsolation(
      content::SiteIsolationMode site_isolation_mode) override;
  bool ShouldDisableOriginIsolation() override;
  std::vector<std::string> GetAdditionalSiteIsolationModes(
      content::BrowserContext* browser_context) override;
  void PersistIsolatedOrigin(
      content::BrowserContext* context,
      const url::Origin& origin,
      content::ChildProcessSecurityPolicy::IsolatedOriginSource source)
      override;
  bool ShouldUrlUseApplicationIsolationLevel(
      content::BrowserContext* browser_context,
      const GURL& url) override;
  bool ShouldUseTopChromeWebUIProcess(const GURL& site_url) override;
  bool IsMultiCaptureAllowed(
      content::RenderFrameHost* render_frame_host) override;
  bool IsVideoCaptureAllowedWhileScreenLocked(
      const url::Origin& origin) override;
  content::WebContents* GetWebContentsFromWindowIfCaptureHandleAllowed(
      gfx::NativeWindow window) override;
  bool IsFileAccessAllowed(const base::FilePath& path,
                           const base::FilePath& absolute_path,
                           const base::FilePath& profile_path) override;
  void AppendExtraCommandLineSwitches(base::CommandLine* command_line,
                                      int child_process_id) override;
  std::string GetApplicationClientGUIDForQuarantineCheck() override;
  download::QuarantineConnectionCallback GetQuarantineConnectionCallback()
      override;
  base::i18n::LanguageTag GetApplicationLocale() override;
  std::string GetAcceptLangs(content::BrowserContext* context) override;
  gfx::ImageSkia GetDefaultFavicon() override;
  bool IsDataSaverEnabled(content::BrowserContext* context) override;
  bool IsPinchToZoomAllowed(content::BrowserContext* context) override;
  void UpdateRendererPreferencesForWorker(
      content::BrowserContext* browser_context,
      blink::RendererPreferences* out_prefs) override;
  content::AllowServiceWorkerResult AllowServiceWorker(
      const GURL& scope,
      const net::SiteForCookies& site_for_cookies,
      const std::optional<url::Origin>& top_frame_origin,
      const blink::StorageKey& storage_key,
      const GURL& script_url,
      content::BrowserContext* context) override;
  bool MayDeleteServiceWorkerRegistration(
      const GURL& scope,
      content::BrowserContext* browser_context) override;
  bool ShouldTryToUpdateServiceWorkerRegistration(
      const GURL& scope,
      content::BrowserContext* browser_context) override;
  bool AllowServiceWorkerToControlSrcdocIframe(
      content::BrowserContext* context) override;
  bool AllowSharedWorker(
      const GURL& worker_url,
      const net::SiteForCookies& site_for_cookies,
      const std::optional<url::Origin>& top_frame_origin,
      const std::string& name,
      const blink::StorageKey& storage_key,
      const blink::mojom::SharedWorkerSameSiteCookies same_site_cookies,
      content::BrowserContext* context,
      int render_process_id,
      int render_frame_id) override;
  bool DoesSchemeAllowCrossOriginSharedWorker(
      const std::string& scheme) override;
  bool AllowSignedExchange(content::BrowserContext* browser_context) override;
  bool AllowCompressionDictionaryTransport(
      content::BrowserContext* context) override;
  bool AllowSharedWorkerBlobURLFix(content::BrowserContext* context) override;
  bool IsDataUrlInWebWorkerOpaqueOriginEnabled(
      content::BrowserContext* context) override;
  bool AllowSharedWorkerExtendedLifetime(
      content::BrowserContext* context) override;
  void RequestFilesAccess(
      const std::vector<base::FilePath>& files,
      const GURL& destination_url,
      base::OnceCallback<void(file_access::ScopedFileAccess)>
          continuation_callback) override;
  void RequestPlatformLocalNetworkPermission(
      content::WebContents& web_contents,
      base::OnceCallback<void(bool)> callback) override;
  void AllowWorkerFileSystem(
      const GURL& url,
      content::BrowserContext* browser_context,
      const std::vector<content::GlobalRenderFrameHostId>& render_frames,
      const blink::StorageKey& storage_key,
      base::OnceCallback<void(bool)> callback) override;
  bool AllowWorkerIndexedDB(
      const GURL& url,
      content::BrowserContext* browser_context,
      const std::vector<content::GlobalRenderFrameHostId>& render_frames,
      const blink::StorageKey& storage_key) override;
  bool AllowWorkerCacheStorage(
      const GURL& url,
      content::BrowserContext* browser_context,
      const std::vector<content::GlobalRenderFrameHostId>& render_frames,
      const blink::StorageKey& storage_key) override;
  bool AllowWorkerWebLocks(
      const GURL& url,
      content::BrowserContext* browser_context,
      const std::vector<content::GlobalRenderFrameHostId>& render_frames,
      const blink::StorageKey& storage_key) override;

  bool AllowWorkerWriteToClipboard(
      const url::Origin& origin,
      content::BrowserContext* browser_context) override;

  bool IsPrivacySandboxReportingDestinationAttested(
      content::BrowserContext* browser_context,
      const url::Origin& destination_origin) override;
  bool IsFullCookieAccessAllowed(
      content::BrowserContext* browser_context,
      content::WebContents* web_contents,
      const GURL& url,
      const blink::StorageKey& storage_key,
      net::CookieSettingOverrides overrides) override;
  bool IsPrefetchWithServiceWorkerAllowed(
      content::BrowserContext* browser_context) override;
  bool IsServiceWorkerAutoPreloadAllowed(
      content::BrowserContext* browser_context) override;
  bool IsServiceWorkerSyntheticResponseAllowed(
      content::BrowserContext* browser_context,
      const GURL& url) override;
  bool AreThirdPartyCookiesGenerallyAllowed(
      content::BrowserContext* browser_context,
      content::WebContents* web_contents) override;
  static GURL GetPrewarmUrl();
  void PrewarmServiceWorkerRegistrationForDSE(
      content::BrowserContext* browser_context,
      content::ServiceWorkerContext& service_worker_context) override;
  blink::mojom::ScriptInjectionPolicy GetScriptInjectionPolicy(
      content::BrowserContext* browser_context,
      const GURL& url) override;
  bool CanSendSCTAuditingReport(
      content::BrowserContext* browser_context) override;
  void OnNewSCTAuditingReportSent(
      content::BrowserContext* browser_context) override;
  scoped_refptr<network::SharedURLLoaderFactory>
  GetSystemSharedURLLoaderFactory() override;
  network::mojom::NetworkContext* GetSystemNetworkContext() override;
  std::string GetGeolocationApiKey() override;

#if BUILDFLAG(OS_LEVEL_GEOLOCATION_PERMISSION_SUPPORTED)
  device::GeolocationSystemPermissionManager*
  GetGeolocationSystemPermissionManager() override;
#endif

#if BUILDFLAG(IS_WIN)
  bool SystemMayPromptForVideoCapture() override;
#endif

#if BUILDFLAG(IS_ANDROID)
  bool ShouldUseGmsCoreGeolocationProvider() override;
#endif
  content::GeneratedCodeCacheSettings GetGeneratedCodeCacheSettings(
      content::BrowserContext* context) override;
  std::string GetWebUIHostnameForCodeCacheMetrics(
      const GURL& webui_url) const override;
  void AllowCertificateError(
      content::WebContents* web_contents,
      int cert_error,
      const net::SSLInfo& ssl_info,
      const GURL& request_url,
      bool is_primary_main_frame_request,
      bool strict_enforcement,
      base::OnceCallback<void(content::CertificateRequestResultType)> callback)
      override;
#if !BUILDFLAG(IS_ANDROID)
  bool ShouldDenyRequestOnCertificateError(const GURL main_page_url) override;
#endif
  base::OnceClosure SelectClientCertificate(
      content::BrowserContext* browser_context,
      content::ChildProcessId process_id,
      content::WebContents* web_contents,
      net::SSLCertRequestInfo* cert_request_info,
      net::ClientCertIdentityList client_certs,
      std::unique_ptr<content::ClientCertificateDelegate> delegate) override;
  content::MediaObserver* GetMediaObserver() override;
  content::FeatureObserverClient* GetFeatureObserverClient() override;
  bool IsPopupBypassAllowed(
      content::RenderFrameHost* render_frame_host) override;
  bool IsUnboundedElementAllowed(
      content::RenderFrameHost* render_frame_host) override;
  // Returns true if `subframe` is an allowlisted extension allowed to use the
  // Unbounded Element API and `outermost_main_frame` has a trusted origin,
  // permitting the element to escape the root view's bounds.
  bool IsUnboundedElementEscapingAllowed(
      content::RenderFrameHost* subframe,
      content::RenderFrameHost* outermost_main_frame) override;
  // TODO(crbug.com/571879162): Remove this temporary allowlist.
  bool IsUnboundedElementAllowedForSubframesOf(
      const url::Origin& origin) override;
  bool CanCreateWindow(content::RenderFrameHost* opener,
                       const GURL& opener_url,
                       const GURL& opener_top_level_frame_url,
                       const url::Origin& source_origin,
                       content::mojom::WindowContainerType container_type,
                       const GURL& target_url,
                       const content::Referrer& referrer,
                       const std::string& frame_name,
                       ui::mojom::WindowOpenDisposition disposition,
                       const blink::mojom::WindowFeatures& features,
                       bool user_gesture,
                       bool opener_suppressed,
                       bool* no_javascript_access) override;
  content::SpeechRecognitionManagerDelegate*
  CreateSpeechRecognitionManagerDelegate() override;
  std::unique_ptr<optimization_guide::ModelBrokerClient>
  CreateModelBrokerClient(content::BrowserContext* browser_context) override;
  media::mojom::AvailabilityStatus
  GetOnDeviceSpeechRecognitionAvailabilityStatus(
      content::BrowserContext* context,
      const std::string& language,
      media::mojom::SpeechRecognitionQuality quality) override;
#if BUILDFLAG(IS_CHROMEOS)
  content::TtsControllerDelegate* GetTtsControllerDelegate() override;
#endif
  std::optional<blink::Manifest> MaybeOverrideManifest(
      content::RenderFrameHost* render_frame_host,
      const blink::Manifest& manifest) override;
  content::TtsPlatform* GetTtsPlatform() override;
  void OverrideWebPreferences(content::WebContents* web_contents,
                              content::SiteInstance& main_frame_site,
                              blink::web_pref::WebPreferences* prefs) override;
  bool OverrideWebPreferencesAfterNavigation(
      content::WebContents* web_contents,
      content::SiteInstance& main_frame_site,
      blink::web_pref::WebPreferences* prefs) override;
  bool WebPreferencesNeedUpdateForColorRelatedStateChanges(
      content::WebContents& web_contents,
      const content::SiteInstance& main_frame_site) const override;
  ui::ColorProviderKey::ForcedColors GetForcedColorsForWebContents(
      content::WebContents& web_contents) const override;
  void BrowserURLHandlerCreated(content::BrowserURLHandler* handler) override;
  base::FilePath GetDefaultDownloadDirectory() override;
  std::string GetDefaultDownloadName() override;
  base::FilePath GetShaderDiskCacheDirectory() override;
  base::FilePath GetGrShaderDiskCacheDirectory() override;
  base::FilePath GetGraphiteDawnDiskCacheDirectory() override;
  base::FilePath GetGPUPersistentCacheDirectory() override;
  base::FilePath GetNetLogDefaultDirectory() override;
  base::FilePath GetFirstPartySetsDirectory() override;
  std::optional<base::FilePath> GetLocalTracesDirectory() override;
  std::unique_ptr<ui::SelectFilePolicy> CreateSelectFilePolicy(
      content::WebContents* web_contents) override;
  void GetAdditionalAllowedSchemesForFileSystem(
      std::vector<std::string>* additional_schemes) override;
  void GetSchemesBypassingSecureContextCheckAllowlist(
      std::set<std::string>* schemes) override;
  void GetURLRequestAutoMountHandlers(
      std::vector<storage::URLRequestAutoMountHandler>* handlers) override;
  void GetAdditionalFileSystemBackends(
      content::BrowserContext* browser_context,
      const base::FilePath& storage_partition_path,
      std::vector<std::unique_ptr<storage::FileSystemBackend>>*
          additional_backends) override;
  std::unique_ptr<content::DevToolsManagerDelegate>
  CreateDevToolsManagerDelegate() override;
  void UpdateDevToolsBackgroundServiceExpiration(
      content::BrowserContext* browser_context,
      int service,
      base::Time expiration_time) override;
  base::flat_map<int, base::Time> GetDevToolsBackgroundServiceExpirations(
      content::BrowserContext* browser_context) override;
  std::optional<base::TimeDelta> GetSpareRendererDelayForSiteURL(
      const GURL& site_url) override;
  std::unique_ptr<content::TracingDelegate> CreateTracingDelegate() override;
  bool IsSystemWideTracingEnabled() override;
#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC)
  void GetAdditionalMappedFilesForChildProcess(
      const base::CommandLine& command_line,
      int child_process_id,
      content::PosixFileDescriptorInfo* mappings) override;
#endif  // BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC)
#if BUILDFLAG(IS_WIN)
  bool PreSpawnChild(sandbox::TargetConfig* config,
                     sandbox::mojom::Sandbox sandbox_type,
                     ChildSpawnFlags flags) override;
  std::optional<content::ContentBrowserClient::RendererSandboxPolicyExtension>
  GetRendererSandboxPolicyExtension(
      content::ChildProcessId render_process_id) override;
  app_launch_prefetch::SubprocessType GetRendererSubprocessType(
      const base::CommandLine& command_line) override;
  std::wstring GetAppContainerSidForSandboxType(
      sandbox::mojom::Sandbox sandbox_type,
      AppContainerFlags flags) override;
  bool IsAppContainerDisabled(sandbox::mojom::Sandbox sandbox_type) override;
  std::wstring GetLPACCapabilityNameForNetworkService() override;
  bool IsUtilityCetCompatible(const std::string& utility_sub_type) override;
  void SessionEnding(std::optional<DWORD> control_type) override;
  bool ShouldEnableAudioProcessHighPriority() override;
  bool ShouldRestrictCoreSharingOnRenderer() override;
  std::optional<std::wstring> GetWindowsSecurityAttributeName() const override;
#endif
  void ExposeInterfacesToRenderer(
      service_manager::BinderRegistry* registry,
      blink::AssociatedInterfaceRegistry* associated_registry,
      content::RenderProcessHost* render_process_host) override;
  void ExposeInterfacesToChild(
      mojo::BinderMapWithContext<content::BrowserChildProcessHost*>* map)
      override;
  void BindMediaServiceReceiver(content::RenderFrameHost* render_frame_host,
                                mojo::GenericPendingReceiver receiver) override;
  void RegisterBrowserInterfaceBindersForFrame(
      content::RenderFrameHost* render_frame_host,
      mojo::BinderMapWithContext<content::RenderFrameHost*>* map) override;
  void RegisterTrustedWebUIInterfaceBrokers(
      content::WebUIBrowserInterfaceBrokerRegistry& registry) override;
  void RegisterUntrustedWebUIInterfaceBrokers(
      content::WebUIBrowserInterfaceBrokerRegistry& registry) override;
  void RegisterMojoBinderPoliciesForSameOriginPrerendering(
      content::MojoBinderPolicyMap& policy_map) override;

  void RegisterBrowserInterfaceBindersForServiceWorker(
      content::BrowserContext* browser_context,
      const content::ServiceWorkerVersionBaseInfo& service_worker_version_info,
      mojo::BinderMapWithContext<const content::ServiceWorkerVersionBaseInfo&>*
          map) override;
  void RegisterAssociatedInterfaceBindersForServiceWorker(
      const content::ServiceWorkerVersionBaseInfo& service_worker_version_info,
      blink::AssociatedInterfaceRegistry& associated_registry) override;
  void RegisterAssociatedInterfaceBindersForRenderFrameHost(
      content::RenderFrameHost& render_frame_host,
      blink::AssociatedInterfaceRegistry& associated_registry) override;
  void BindGpuHostReceiver(mojo::GenericPendingReceiver receiver) override;
  void BindUtilityHostReceiver(const std::string& service_name,
                               mojo::GenericPendingReceiver receiver) override;
  void BindHostReceiverForRenderer(
      content::RenderProcessHost* render_process_host,
      mojo::GenericPendingReceiver receiver) override;
  void OpenURL(
      content::SiteInstance* site_instance,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::WebContents*)> callback) override;
  content::ControllerPresentationServiceDelegate*
  GetControllerPresentationServiceDelegate(
      content::WebContents* web_contents) override;
  content::ReceiverPresentationServiceDelegate*
  GetReceiverPresentationServiceDelegate(
      content::WebContents* web_contents) override;
  void AddPresentationObserver(content::PresentationObserver* observer,
                               content::WebContents* web_contents) override;
  void RemovePresentationObserver(content::PresentationObserver* observer,
                                  content::WebContents* web_contents) override;
  void CreateThrottlesForNavigation(
      content::NavigationThrottleRegistry& registry) override;
  void CreateThrottlesForCommitWithoutUrlLoader(
      content::NavigationThrottleRegistry& registry) override;
  std::vector<std::unique_ptr<content::CommitDeferringCondition>>
  CreateCommitDeferringConditionsForNavigation(
      content::NavigationHandle* navigation_handle,
      content::CommitDeferringCondition::NavigationType type) override;
  std::vector<std::unique_ptr<content::ProcessSelectionDeferringCondition>>
  CreateProcessSelectionDeferringConditionsForNavigation(
      content::NavigationHandle& navigation_handle) override;
  std::unique_ptr<content::NavigationUIData> GetNavigationUIData(
      content::NavigationHandle* navigation_handle) override;
  std::unique_ptr<media::ScreenEnumerator> CreateScreenEnumerator()
      const override;
#if BUILDFLAG(ENABLE_MEDIA_REMOTING)
  void CreateMediaRemoter(
      content::RenderFrameHost* render_frame_host,
      mojo::PendingRemote<media::mojom::RemotingSource> source,
      mojo::PendingReceiver<media::mojom::Remoter> receiver) final;
#endif  // BUILDFLAG(ENABLE_MEDIA_REMOTING)
  base::FilePath GetLoggingFileName(
      const base::CommandLine& command_line) override;
  std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottles(
      const network::ResourceRequest& request,
      content::BrowserContext* browser_context,
      const base::RepeatingCallback<content::WebContents*()>& wc_getter,
      content::NavigationUIData* navigation_ui_data,
      content::FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id) override;
  std::vector<std::unique_ptr<blink::URLLoaderThrottle>>
  CreateURLLoaderThrottlesForKeepAlive(
      content::BrowserContext* browser_context,
      content::FrameTreeNodeId frame_tree_node_id) override;
  mojo::PendingRemote<network::mojom::URLLoaderFactory>
  CreateNonNetworkNavigationURLLoaderFactory(
      const std::string& scheme,
      content::FrameTreeNodeId frame_tree_node_id) override;
  void RegisterNonNetworkWorkerMainResourceURLLoaderFactories(
      content::BrowserContext* browser_context,
      const std::optional<url::Origin>& request_initiator,
      network::mojom::RequestDestination request_destination,
      NonNetworkURLLoaderFactoryMap* factories) override;
  void RegisterNonNetworkServiceWorkerUpdateURLLoaderFactories(
      content::BrowserContext* browser_context,
      NonNetworkURLLoaderFactoryMap* factories) override;
  void RegisterNonNetworkSubresourceURLLoaderFactories(
      int render_process_id,
      int render_frame_id,
      const std::optional<url::Origin>& request_initiator_origin,
      NonNetworkURLLoaderFactoryMap* factories) override;
  void WillCreateURLLoaderFactory(
      content::BrowserContext* browser_context,
      content::RenderFrameHost* frame,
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
      bool is_for_network_service) override;
  std::vector<std::unique_ptr<content::URLLoaderRequestInterceptor>>
  WillCreateURLLoaderRequestInterceptors(
      content::NavigationUIData* navigation_ui_data,
      content::FrameTreeNodeId frame_tree_node_id,
      int64_t navigation_id,
      bool force_no_https_upgrade,
      scoped_refptr<base::SequencedTaskRunner> navigation_response_task_runner)
      override;
  content::ContentBrowserClient::URLLoaderRequestHandler
  CreateURLLoaderHandlerForServiceWorkerInitiatedNavigationRequest(
      content::FrameTreeNodeId frame_tree_node_id,
      const network::ResourceRequest& resource_request,
      int64_t navigation_id,
      scoped_refptr<base::SequencedTaskRunner> navigation_response_task_runner)
      override;
  bool WillInterceptWebSocket(
      content::RenderFrameHost* frame,
      content::BrowserContext* browser_context) override;
  content::ContentBrowserClient::WebSocketOptions GetWebSocketOptions(
      content::RenderFrameHost* frame) override;
  void CreateWebSocket(
      content::RenderFrameHost* frame,
      WebSocketFactory factory,
      const GURL& url,
      const net::SiteForCookies& site_for_cookies,
      const std::optional<std::string>& user_agent,
      mojo::PendingRemote<network::mojom::WebSocketHandshakeClient>
          handshake_client,
      content::ContentBrowserClient::WebSocketOptions options) override;
  void WillCreateWebTransport(
      int process_id,
      int frame_routing_id,
      const GURL& url,
      const url::Origin& initiator_origin,
      mojo::PendingRemote<network::mojom::WebTransportHandshakeClient>
          handshake_client,
      WillCreateWebTransportCallback callback) override;

  bool WillCreateRestrictedCookieManager(
      network::mojom::RestrictedCookieManagerRole role,
      content::BrowserContext* browser_context,
      const url::Origin& origin,
      const net::IsolationInfo& isolation_info,
      bool is_service_worker,
      int process_id,
      int routing_id,
      bool prefer_bound_cookie_context,
      mojo::PendingReceiver<network::mojom::RestrictedCookieManager>* receiver)
      override;
  void OnNetworkServiceCreated(
      network::mojom::NetworkService* network_service) override;
  void ConfigureNetworkContextParams(
      content::BrowserContext* context,
      bool in_memory,
      const base::FilePath& relative_partition_path,
      network::mojom::NetworkContextParams* network_context_params,
      cert_verifier::mojom::CertVerifierCreationParams*
          cert_verifier_creation_params) override;
  std::vector<base::FilePath> GetNetworkContextsParentDirectory() override;
  std::optional<base::FilePath> GetNetworkContextsDataDirectory() override;
  std::optional<base::FilePath> GetNetworkContextsCacheDirectory() override;
  base::DictValue GetNetLogConstants() override;
  bool AllowRenderingMhtmlOverHttp(
      content::NavigationUIData* navigation_ui_data) override;
  bool ShouldForceDownloadResource(content::BrowserContext* browser_context,
                                   const GURL& url,
                                   const std::string& mime_type) override;
  content::BluetoothDelegate* GetBluetoothDelegate() override;
  content::UsbDelegate* GetUsbDelegate() override;
  content::SerialDelegate* GetSerialDelegate() override;
  bool IsSecurityLevelAcceptableForWebAuthn(
      content::RenderFrameHost* rfh,
      const url::Origin& caller_origin) override;
  content::WebAuthenticationDelegate* GetWebAuthenticationDelegate() override;
  content::HidDelegate* GetHidDelegate() override;
#if !BUILDFLAG(IS_ANDROID)
  void CreateDeviceInfoService(
      content::RenderFrameHost* render_frame_host,
      mojo::PendingReceiver<blink::mojom::DeviceAPIService> receiver) override;
  void CreateManagedConfigurationService(
      content::RenderFrameHost* render_frame_host,
      mojo::PendingReceiver<blink::mojom::ManagedConfigurationService> receiver)
      override;
  content::DirectSocketsDelegate* GetDirectSocketsDelegate() override;
  content::SensorDelegate* GetSensorDelegate() override;
  std::unique_ptr<content::AuthenticatorRequestClientDelegate>
  GetWebAuthenticationRequestDelegate(
      content::RenderFrameHost* render_frame_host) override;
#endif
  void CreateSecurePaymentConfirmationService(
      content::RenderFrameHost* render_frame_host,
      mojo::PendingReceiver<payments::mojom::SecurePaymentConfirmationService>
          receiver) override;
#if BUILDFLAG(ENABLE_SMART_CARD)
  content::SmartCardDelegate* GetSmartCardDelegate() override;
#endif
  bool ShowPaymentHandlerWindow(
      content::BrowserContext* browser_context,
      const GURL& url,
      const std::optional<gfx::Size>& preferred_web_contents_size,
      base::OnceCallback<void(bool, int, int)> callback) override;
  std::unique_ptr<net::ClientCertStore> CreateClientCertStore(
      content::BrowserContext* browser_context) override;
  std::unique_ptr<content::LoginDelegate> CreateLoginDelegate(
      const net::AuthChallengeInfo& auth_info,
      content::WebContents* web_contents,
      content::BrowserContext* browser_context,
      const content::GlobalRequestID& request_id,
      bool is_request_for_primary_main_frame_navigation,
      bool is_request_for_navigation,
      const GURL& url,
      scoped_refptr<net::HttpResponseHeaders> response_headers,
      bool first_auth_attempt,
      bool do_not_prompt_for_login,
      content::GuestPageHolder* guest,
      content::LoginDelegate::LoginAuthRequiredCallback auth_required_callback)
      override;
  bool HandleExternalProtocol(
      const GURL& url,
      content::WebContents::Getter web_contents_getter,
      content::FrameTreeNodeId frame_tree_node_id,
      content::NavigationUIData* navigation_data,
      bool is_primary_main_frame,
      bool is_in_fenced_frame_tree,
      network::mojom::WebSandboxFlags sandbox_flags,
      ui::PageTransition page_transition,
      bool has_user_gesture,
      const std::optional<url::Origin>& initiating_origin,
      content::RenderFrameHost* initiator_document,
      const net::IsolationInfo& isolation_info,
      mojo::PendingRemote<network::mojom::URLLoaderFactory>* out_factory)
      override;
  std::unique_ptr<content::VideoOverlayWindow>
  CreateWindowForVideoPictureInPicture(
      content::VideoPictureInPictureWindowController* controller) override;
  base::ScopedClosureRunner MaybeGetScopedPictureInPictureTucker(
      content::WebContents* web_contents) override;
  media::PictureInPictureEventsInfo::AutoPipInfo GetAutoPipInfo(
      const content::WebContents& web_contents) const override;
  void RegisterRendererPreferenceWatcher(
      content::BrowserContext* browser_context,
      mojo::PendingRemote<blink::mojom::RendererPreferenceWatcher> watcher)
      override;
  bool CanAcceptUntrustedExchangesIfNeeded() override;
  void OnNetworkServiceDataUseUpdate(
      content::GlobalRenderFrameHostId render_frame_host_id,
      int32_t network_traffic_annotation_id_hash,
      base::ByteSize recv_bytes,
      base::ByteSize sent_bytes) override;
  base::FilePath GetSandboxedStorageServiceDataDirectory() override;
  bool ShouldSandboxAudioService() override;
  bool ShouldSandboxNetworkService() override;
  bool ShouldRunOutOfProcessSystemDnsResolution() override;

  void LogWebFeatureForCurrentPage(content::RenderFrameHost* render_frame_host,
                                   blink::mojom::WebFeature feature) override;
  void LogWebDXFeatureForCurrentPage(
      content::RenderFrameHost* render_frame_host,
      blink::mojom::WebDXFeature feature) override;

  std::string GetProduct() override;
  std::string GetUserAgent() override;
  blink::UserAgentMetadata GetUserAgentMetadata() override;

  std::optional<gfx::ImageSkia> GetProductLogo() override;

  bool IsBuiltinComponent(content::BrowserContext* browser_context,
                          const url::Origin& origin) override;

  void StartRtcDiagnosticLogging(
      content::RenderFrameHost& frame_host,
      const base::Uuid& session_id,
      bool should_upload_on_stop,
      const base::flat_map<std::string, std::string>& metadata,
      base::OnceClosure callback) override;

  void FinishRtcDiagnosticLogging(
      content::RenderFrameHost& frame_host,
      const base::flat_map<std::string, std::string>& metadata,
      base::OnceClosure callback) override;

  void CancelRtcDiagnosticLogging(content::RenderFrameHost& frame_host,
                                  base::OnceClosure callback) override;

  bool ShouldBlockRendererDebugURL(
      const GURL& url,
      content::BrowserContext* context,
      content::RenderFrameHost* render_frame_host) override;

#if BUILDFLAG(IS_ANDROID)
  ContentBrowserClient::WideColorGamutHeuristic GetWideColorGamutHeuristic()
      override;
#endif

  base::flat_set<std::string> GetPluginMimeTypesWithExternalHandlers(
      content::BrowserContext* browser_context) override;

  void AugmentNavigationDownloadPolicy(
      content::RenderFrameHost* frame_host,
      bool user_gesture,
      blink::NavigationDownloadPolicy* download_policy) override;

  void GetMediaDeviceIDSalt(
      content::RenderFrameHost* rfh,
      const net::SiteForCookies& site_for_cookies,
      const blink::StorageKey& storage_key,
      base::OnceCallback<void(bool, const std::string&)> callback) override;

#if !BUILDFLAG(IS_ANDROID)
  base::OnceClosure FetchRemoteSms(
      content::WebContents* web_contents,
      const std::vector<url::Origin>& origin_list,
      base::OnceCallback<void(std::optional<std::vector<url::Origin>>,
                              std::optional<std::string>,
                              std::optional<content::SmsFetchFailureType>)>
          callback) override;
#endif

  bool IsClipboardPasteAllowed(
      content::RenderFrameHost* render_frame_host) override;

  bool IsClipboardAllowedForServiceWorker(const url::Origin& origin) override;

#if BUILDFLAG(IS_CHROMEOS)
  bool CanUseFileSystemCustomData(const url::Origin& origin) const override;
#endif

  std::optional<GURL> MaybeOverrideSourceURLForClipboardAccess(
      content::RenderFrameHost* render_frame_host,
      const GURL& original_url) override;

  content::BrowserContext* GetUserBrowserContext(
      content::WebContents& web_contents) override;

  void IsClipboardPasteAllowedByPolicy(
      const content::ClipboardEndpoint& source,
      const content::ClipboardEndpoint& destination,
      const ui::ClipboardMetadata& metadata,
      ClipboardPasteData clipboard_paste_data,
      IsClipboardPasteAllowedCallback callback) override;

  void IsClipboardCopyAllowedByPolicy(
      const content::ClipboardEndpoint& source,
      const ui::ClipboardMetadata& metadata,
      const ClipboardPasteData& data,
      IsClipboardCopyAllowedCallback callback) override;

  bool IsDragAllowedByPolicy(const content::ClipboardEndpoint& source,
                             const content::DropData& drop_data) override;

  void CheckFileChooserFilesAllowedByPolicy(
      content::RenderFrameHost* render_frame_host,
      std::vector<blink::mojom::FileChooserFileInfoPtr> files,
      blink::mojom::FileChooserParams_Mode mode,
      CheckFileChooserFilesAllowedCallback callback) override;

#if BUILDFLAG(ENABLE_VR)
  content::XrIntegrationClient* GetXrIntegrationClient() override;
#endif

  bool ShouldInheritCrossOriginEmbedderPolicyImplicitly(
      const GURL& url) override;
  bool ShouldServiceWorkerInheritPolicyContainerFromCreator(
      const GURL& url) override;
  bool ShouldServiceWorkerRequireForegroundPriorityDuringStartup(
      const GURL& script_url) override;
  void GrantAdditionalRequestPrivilegesToWorkerProcess(
      int child_id,
      const GURL& script_url) override;
  LocalNetworkAccessRequestPolicyOverride
  ShouldOverrideLocalNetworkAccessRequestPolicy(
      content::BrowserContext* browser_context,
      const url::Origin& origin) override;
  bool IsJitDisabledForSite(content::BrowserContext* browser_context,
                            const GURL& site_url) override;
  bool AreV8OptimizationsEnabledForSite(
      content::BrowserContext* browser_context,
      const std::optional<base::SafeRef<content::ProcessSelectionUserData>>&
          process_selection_user_data,
      const GURL& site_url) override;
  bool DisallowV8FeatureFlagOverridesForSite(const GURL& site_url) override;
  ukm::UkmService* GetUkmService() override;

  blink::mojom::OriginTrialsSettingsPtr GetOriginTrialsSettings() override;

  void OnKeepaliveRequestStarted(
      content::BrowserContext* browser_context) override;
  void OnKeepaliveRequestFinished() override;
  base::ScopedClosureRunner AcquireFetchKeepAliveRequestHold(
      content::BrowserContext& browser_context) override;

  void SuppressXSLTDeprecationBanner(
      content::RenderFrameHost* render_frame_host) override;

#if BUILDFLAG(IS_MAC)
  bool SetupEmbedderSandboxParameters(
      sandbox::mojom::Sandbox sandbox_type,
      sandbox::SandboxSerializer* serializer) override;
#endif  // BUILDFLAG(IS_MAC)

  void GetHyphenationDictionary(
      base::OnceCallback<void(const base::FilePath&)>) override;
  bool HasErrorPage(int http_status_code) override;

  StartupData* startup_data() { return &startup_data_; }

  std::unique_ptr<content::webid::DialogController>
  CreateIdentityRequestDialogController(
      content::WebContents* web_contents) override;

  std::unique_ptr<content::DigitalIdentityProvider>
  CreateDigitalIdentityProvider() override;

#if BUILDFLAG(IS_ANDROID)
  std::unique_ptr<content::NativeIdpFetcher> CreateNativeIdpFetcher(
      const url::Origin& idp_origin) override;
#endif

#if !BUILDFLAG(IS_ANDROID)
  static base::TimeDelta GetKeepaliveTimerTimeout(
      content::BrowserContext* context);
  bool IsKeepaliveTimerRunningForTesting() const {
    return keepalive_timer_.IsRunning();
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  bool SuppressDifferentOriginSubframeJSDialogs(
      content::BrowserContext* browser_context) override;

  std::unique_ptr<content::AnchorElementPreconnectDelegate>
  CreateAnchorElementPreconnectDelegate(
      content::RenderFrameHost& render_frame_host) override;

  std::unique_ptr<content::PrefetchServiceDelegate>
  CreatePrefetchServiceDelegate(
      content::BrowserContext* browser_context) override;

  std::unique_ptr<content::PrerenderWebContentsDelegate>
  CreatePrerenderWebContentsDelegate() override;

  void OnWebContentsCreated(content::WebContents* web_contents) override;

  bool IsFindInPageDisabledForOrigin(const url::Origin& origin) override;

  bool ShouldPreconnectNavigation(
      content::RenderFrameHost* render_frame_host) override;

  bool ShouldDisableOriginAgentClusterDefault(
      content::BrowserContext* browser_context) override;

  content::mojom::AlternativeErrorPageOverrideInfoPtr
  GetAlternativeErrorPageOverrideInfo(
      content::NavigationHandle& navigation_handle,
      content::RenderFrameHost* render_frame_host,
      content::BrowserContext* browser_context,
      int32_t error_code) override;

  bool ShouldSendOutermostOriginToRenderer(
      const url::Origin& outermost_origin) override;

  bool IsFileSystemURLNavigationAllowed(
      content::BrowserContext* browser_context,
      const GURL& url) override;

#if BUILDFLAG(IS_ANDROID)
  bool IsContentSchemeURLNavigationAllowed(const GURL& url) override;
#endif

  base::FilePath GetChildProcessPath(
      int flags,
      content::ChildProcessId child_process_id) override;

  bool AreIsolatedWebAppsEnabled(
      content::BrowserContext* browser_context) override;

  bool AreDeprecatedAutomaticBeaconCredentialsAllowed(
      content::BrowserContext* browser_context,
      const GURL& destination_url,
      const url::Origin& top_frame_origin) override;

  bool IsTransientActivationRequiredForShowFileOrDirectoryPicker(
      content::WebContents* web_contents) override;
  bool IsFileSystemAccessApiFilePickerAllowed(
      content::WebContents* web_contents) override;

  bool ShouldUseFirstPartyStorageKey(const url::Origin& origin) override;
  content::RenderFrameHost* GetEffectiveTopFrameForPartitioning(
      content::RenderFrameHost* render_frame_host) override;
  content::RenderFrameHost* GetPostMessageTargetOverride(
      content::RenderFrameHost* target_rfh,
      const std::optional<blink::LocalFrameToken>& source_frame_token,
      const url::Origin& source_origin,
      const std::optional<url::Origin>& target_origin) override;
  bool IsSecureContextRoot(content::RenderFrameHost* parent_frame,
                           content::FrameTreeNodeId frame_tree_node_id,
                           const GURL& url) override;
  bool IsCrossOriginSubframeAllowedToShowFilePicker(
      content::RenderFrameHost* render_frame_host,
      const url::Origin& requesting_origin) override;
  std::optional<network::ParsedPermissionsPolicy>
  GetContainerPolicyOverrideForCommit(
      content::NavigationHandle& navigation_handle) override;

  bool ShouldSkipBeforeUnloadDialog(content::RenderFrameHost* rfh) override;

  std::unique_ptr<base::ResponsivenessCalculatorDelegate>
  CreateResponsivenessCalculatorDelegate() override;

  void GetCloudIdentifiers(
      const storage::FileSystemURL& url,
      content::FileSystemAccessPermissionContext::HandleType handle_type,
      GetCloudIdentifiersCallback callback) override;

  bool ShouldAllowBackForwardCacheForCacheControlNoStorePage(
      content::BrowserContext* browser_context) override;

  bool IsUrlAllowedForBackForwardCache(content::BrowserContext* browser_context,
                                       const GURL& url) override;

  bool IsBlobUrlPartitioningEnabled(
      content::BrowserContext* browser_context) override;

  bool IsClearWindowNameForNewBrowsingContextGroupAllowed(
      content::BrowserContext* browser_context) override;

  bool UseOutermostMainFrameOrEmbedderForSubCaptureTargets() const override;

  void PreferenceRankAudioDeviceInfos(
      content::BrowserContext* browser_context,
      blink::WebMediaDeviceInfoArray& infos) override;
  void PreferenceRankVideoDeviceInfos(
      content::BrowserContext* browser_context,
      blink::WebMediaDeviceInfoArray& infos) override;
  void MaybePrewarmHttpDiskCache(
      content::BrowserContext& browser_context,
      const std::optional<url::Origin>& initiator_origin,
      const GURL& navigation_url) override;
#if BUILDFLAG(IS_CHROMEOS)
  void NotifyMultiCaptureStateChanged(
      content::GlobalRenderFrameHostId capturer_rfh_id,
      const std::string& label,
      MultiCaptureChanged state,
      base::OnceClosure stop_callback) override;
#endif  // BUILDFLAG(IS_CHROMEOS)

  bool ShouldEnableBtm(content::BrowserContext* browser_context) override;
  void OnBtmServiceCreated(content::BrowserContext* browser_context,
                           content::BtmService* btm_service) override;
  uint64_t GetBtmRemoveMask() override;
  bool ShouldBtmDeleteInteractionRecords(uint64_t remove_mask) override;

  bool ShouldSuppressAXLoadComplete(content::RenderFrameHost* rfh) override;

  void ShowCaptionSettings(content::RenderFrameHost* rfh) override;

  void BindAIManager(
      content::BrowserContext* browser_context,
      base::SupportsUserData* context_user_data,
      content::RenderFrameHost* rfh,
      mojo::PendingReceiver<blink::mojom::AIManager> receiver) override;

#if BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION)
  void BindTranslationManager(
      content::RenderProcessHost* host,
      content::BrowserContext* browser_context,
      base::SupportsUserData* context_user_data,
      const url::Origin& origin,
      mojo::PendingReceiver<blink::mojom::TranslationManager> receiver)
      override;
#endif  // BUILDFLAG(ENABLE_ON_DEVICE_TRANSLATION)

  // Binds to an existing or new instance of
  // `language_detection::ContentLanguageDetectionDriver` which receives the
  // model from Optimization Guide. The instance is owned by
  // `context_user_data` to ensure it does not outlive the execution context for
  // which it was created.
  void BindLanguageDetectionDriver(
      content::BrowserContext* browser_context,
      base::SupportsUserData* context_user_data,
      mojo::PendingReceiver<
          language_detection::mojom::ContentLanguageDetectionDriver> receiver)
      override;

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  // On desktop platforms (Linux, ChromeOS, macOS, Windows), binds
  // `text_detection::TextDetectionImpl` (backed by the browser ScreenAI OCR
  // engine) for `Window`, `DedicatedWorker`, `SharedWorker`, and
  // `ServiceWorker` contexts. Platforms without `ENABLE_SCREEN_AI_SERVICE`
  // (such as Android) inherit `ContentBrowserClient::BindTextDetection()`,
  // which forwards to `ShapeDetectionService`.
  void BindTextDetection(
      content::BrowserContext* browser_context,
      content::ExecutionContextData& context_data,
      mojo::PendingReceiver<shape_detection::mojom::TextDetection> receiver)
      override;
#endif  // BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)

#if !BUILDFLAG(IS_ANDROID)
  void QueryInstalledWebAppsByManifestId(
      const GURL& frame_url,
      const GURL& manifest_id,
      content::BrowserContext* browser_context,
      base::OnceCallback<void(std::optional<blink::mojom::RelatedApplication>)>
          callback) override;
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN)
  void OnTracingServiceStarted() override;
  void OnTracingServiceStopped() override;
#endif

#if BUILDFLAG(ENABLE_PDF)
  std::optional<network::CrossOriginEmbedderPolicy>
  MaybeOverrideLocalURLCrossOriginEmbedderPolicy(
      content::NavigationHandle* navigation_handle) override;
#endif  // BUILDFLAG(ENABLE_PDF)

  void SetSamplingProfiler(
      std::unique_ptr<MainThreadStackSamplingProfiler> sampling_profiler);

  void AddExtraPartForTesting(
      std::unique_ptr<ChromeContentBrowserClientParts> part);

  bool ShouldEnableSubframeZoom() override;

  // Returns true if the given `url` is the search results page from the current
  // default search engine for `browser_context`.
  bool ShouldPrioritizeForBackForwardCache(
      content::BrowserContext* browser_context,
      const GURL& url) override;

  std::vector<std::unique_ptr<content::KeepAliveRequestTracker>>
  MaybeCreateKeepAliveRequestTracker(
      const network::ResourceRequest& request,
      std::optional<ukm::SourceId> ukm_source_id,
      content::BrowserContext* browser_context,
      content::KeepAliveRequestTracker::IsContextDetachedCallback
          is_context_detached_callback) override;

  std::optional<std::vector<std::u16string>> GetClipboardTypesIfPolicyApplied(
      const ui::ClipboardSequenceNumberToken& seqno) override;

#if !BUILDFLAG(IS_ANDROID)
  bool ShouldDisallowCredentialRequest(
      content::WebContents* web_contents) override;
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_ANDROID)
  bool ShouldAllowSystemUiPopups(content::WebContents* web_contents) override;
#endif

  void ModifyRequestHeadersForPrefetch(
      const GURL& url,
      std::vector<std::string>& removed_headers,
      net::HttpRequestHeaders& modified_headers,
      net::HttpRequestHeaders& modified_cors_exempt_headers) override;
  void UpdateCorsExemptHeaderForPrefetch(
      network::mojom::NetworkContextParams* params) override;

  std::optional<int> GetCpuPerformanceTierOverride(
      content::BrowserContext* browser_context) override;

  void RecordAssistedLogin(
      content::ContentBrowserClient::AssistedLoginType login_type) override;

  std::optional<bool> GetOverrideValueForStaticStorageQuota(
      content::BrowserContext* browser_context) override;

  std::string GetDnsTxtResolverUrlPrefix() override;

  bool ShouldAllowPrefetchRedirection(
      content::BrowserContext& browser_context,
      const GURL& url,
      const std::string& embedder_histogram_suffix) override;

  bool IsExemptFromWindowSizeCheck(const GURL& url) override;

  bool IsNoStatePrefetch(content::WebContents* web_contents) override;

 protected:
  static bool HandleWebUI(GURL* url, content::BrowserContext* browser_context);
  static bool HandleWebUIReverse(GURL* url,
                                 content::BrowserContext* browser_context);

  // Used by subclasses (e.g. implemented by downstream embedders) to add
  // their own extra part objects.
  void AddExtraPart(std::unique_ptr<ChromeContentBrowserClientParts> part);

  static void AddChromeSchemeFactories(
      int render_process_id,
      content::RenderFrameHost* frame_host,
      content::WebContents* web_contents,
      const extensions::Extension* extension,
      NonNetworkURLLoaderFactoryMap* factories);

  // Exposed for tests to perform dependency injection.
  virtual std::unique_ptr<HttpAuthCoordinator> CreateHttpAuthCoordinator();

 private:
  friend class ChromeContentBrowserClientDiskCacheDirTest;
  friend class DisableWebRtcEncryptionFlagTest;
  friend class InProcessBrowserTest;

  FRIEND_TEST_ALL_PREFIXES(ChromeSiteIsolationPolicyTest,
                           IsolatedOriginsContainChromeOrigins);

  // Initializes `network_contexts_parent_directory_` and
  // `safe_browsing_service_` on the UI thread.
  void InitOnUIThread();

  // Copies disable WebRTC encryption switch depending on the channel.
  static void MaybeCopyDisableWebRtcEncryptionSwitch(
      base::CommandLine* to_command_line,
      const base::CommandLine& from_command_line,
      version_info::Channel channel);

  void FileSystemAccessed(
      const GURL& url,
      const std::vector<content::GlobalRenderFrameHostId>& render_frames,
      base::OnceCallback<void(bool)> callback,
      bool allow);

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE) && BUILDFLAG(ENABLE_GUEST_VIEW)
  void GuestPermissionRequestHelper(
      const GURL& url,
      const std::vector<content::GlobalRenderFrameHostId>& render_frames,
      base::OnceCallback<void(bool)> callback,
      bool allow);
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE) && BUILDFLAG(ENABLE_GUEST_VIEW)

  // Returns the existing UrlCheckerDelegate object if it is already created.
  // Otherwise, creates a new one and returns it. Updates the
  // |allowlist_domains| in the UrlCheckerDelegate object before returning. It
  // returns nullptr if |safe_browsing_enabled_for_profile| is false, because it
  // should bypass safe browsing check when safe browsing is disabled. Set
  // |should_check_on_sb_disabled| to true if you still want to perform safe
  // browsing check when safe browsing is disabled(e.g. for enterprise real time
  // URL check).
  scoped_refptr<safe_browsing::UrlCheckerDelegate>
  GetSafeBrowsingUrlCheckerDelegate(
      bool safe_browsing_enabled_for_profile,
      bool should_check_on_sb_disabled,
      const std::vector<std::string>& allowlist_domains);

  // Returns a RealTimeUrlLookupServiceBase object used for real time URL check.
  // Returns an enterprise version if |is_enterprise_lookup_enabled| is true.
  // Returns a consumer version if |is_enterprise_lookup_enabled| is false and
  // |is_consumer_lookup_enabled| is true. Returns nullptr if both are false.
  safe_browsing::RealTimeUrlLookupServiceBase* GetUrlLookupService(
      content::BrowserContext* browser_context,
      bool is_enterprise_lookup_enabled,
      bool is_consumer_lookup_enabled);

  // Returns an AsyncCheckTracker object used for holding URL checkers for async
  // Safe Browsing check. It may return nullptr if the WebContents is null,
  // the ui_manager is null, the real-time check is not enabled, or the loader
  // is for no-state prefetch or frame prerender.
  safe_browsing::AsyncCheckTracker* GetAsyncCheckTracker(
      const base::RepeatingCallback<content::WebContents*()>& wc_getter,
      bool is_enterprise_lookup_enabled,
      bool is_consumer_lookup_enabled,
      safe_browsing::hash_realtime_utils::HashRealTimeSelection
          hash_realtime_selection,
      content::FrameTreeNodeId frame_tree_node_id);

  // Try to upload an enterprise legacy tech event to the enterprise management
  // server for admins.
  void ReportLegacyTechEvent(
      content::RenderFrameHost* render_frame_host,
      const std::string& type,
      const GURL& url,
      const GURL& frame_url,
      const std::string& filename,
      uint64_t line,
      uint64_t column,
      std::optional<content::LegacyTechCookieIssueDetails> cookie_issue_details)
      override;

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  std::unique_ptr<blink::URLLoaderThrottle>
  MaybeCreateSafeBrowsingURLLoaderThrottle(
      const network::ResourceRequest& request,
      content::BrowserContext* browser_context,
      const base::RepeatingCallback<content::WebContents*()>& wc_getter,
      content::FrameTreeNodeId frame_tree_node_id,
      std::optional<int64_t> navigation_id,
      Profile* profile);
#endif

#if !BUILDFLAG(IS_ANDROID)
  void OnKeepaliveTimerFired(
      std::unique_ptr<ScopedKeepAlive> keep_alive_handle);
#endif

  // If `factory_builder` will be backed by the network service
  // (`is_for_network_service` == true), and
  // `bound_network` != net::handles::kInvalidNetworkHandle, this makes sure
  // that the chain of URLLoaderFactories will end up with a network factory
  // that knows how to target `bound_network` (see
  // network.mojom.URLLoaderFactoryParams::target_network).
  void MaybeSetTargetNetwork(net::handles::NetworkHandle bound_network,
                             network::URLLoaderFactoryBuilder& factory_builder,
                             bool is_for_network_service);

  // True if the Gaia origin should be isolated in a dedicated process.
  static bool DoesGaiaOriginRequireDedicatedProcess();

  // Vector of additional ChromeContentBrowserClientParts.
  // Parts are deleted in the reverse order they are added.
  std::vector<std::unique_ptr<ChromeContentBrowserClientParts>> extra_parts_;

#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  scoped_refptr<safe_browsing::SafeBrowsingService> safe_browsing_service_;
#endif
  scoped_refptr<safe_browsing::UrlCheckerDelegate>
      safe_browsing_url_checker_delegate_;

  StartupData startup_data_;

  std::unique_ptr<ChromeWebAuthenticationDelegateBase>
      web_authentication_delegate_;
  std::unique_ptr<ChromeHidDelegate> hid_delegate_;
#if !BUILDFLAG(IS_ANDROID)
  std::unique_ptr<ChromeDirectSocketsDelegate> direct_sockets_delegate_;
  std::unique_ptr<ChromeSensorDelegate> sensor_delegate_;
#endif
  std::unique_ptr<ChromeBluetoothDelegate> bluetooth_delegate_;
  std::unique_ptr<ChromeUsbDelegate> usb_delegate_;
  std::unique_ptr<ChromeSerialDelegate> serial_delegate_;

#if BUILDFLAG(ENABLE_SMART_CARD)
  std::unique_ptr<content::SmartCardDelegate> smart_card_delegate_;
#endif  // BUILDFLAG(ENABLE_SMART_CARD)

#if BUILDFLAG(ENABLE_VR)
  std::unique_ptr<vr::ChromeXrIntegrationClient> xr_integration_client_;
#endif

  // Returned from GetNetworkContextsParentDirectory(),
  // GetNetworkContextsDataDirectory(), and GetNetworkContextsCacheDirectory()
  // but created on the UI thread because it needs to access Local State prefs.
  base::FilePath network_contexts_data_directory_;
  base::FilePath network_contexts_cache_directory_;
  std::vector<base::FilePath> network_contexts_parent_directory_;

  // Handles web-browser implementation of the http auth feature.
  std::unique_ptr<HttpAuthCoordinator> http_auth_coordinator_;

#if !BUILDFLAG(IS_ANDROID)
  uint64_t num_keepalive_requests_ = 0;
  base::OneShotTimer keepalive_timer_;
  base::TimeTicks keepalive_deadline_;

  // Keeps the browser process and relevant profiles alive while browser-side
  // fetch keepalive / fetchLater loaders are in flight. Lazily created on the
  // first request when features::kKeepAliveBrowserProcessAlive is enabled.
  std::unique_ptr<FetchKeepAliveProcessManager>
      fetch_keepalive_process_manager_;
#endif

  std::unique_ptr<MainThreadStackSamplingProfiler> sampling_profiler_;

#if BUILDFLAG(IS_WIN)
  // True when the process was launched via `MainDllLoader` (`ChromeMain()` in
  // `chrome.dll`) rather than a monolithic test/fuzzer binary. Immutable after
  // construction so `PreSpawnChild()` can safely read it on the
  // PROCESS_LAUNCHER thread while UI-thread methods also read it.
  const bool launched_from_main_dll_loader_ = false;
  scoped_refptr<WindowsSystemTracingClient> windows_system_tracing_client_;
  // Cancels the `WaitForLaunch()` callback on reset or destruction even if
  // another subsystem still holds a ref to `windows_system_tracing_client_`.
  base::CallbackListSubscription windows_system_tracing_launch_subscription_;
#endif

  base::WeakPtrFactory<ChromeContentBrowserClient> weak_factory_{this};
};

// The implementation of ChromeContentBrowserClient::ShouldEnableBtm(), for use
// within //chrome.
bool ShouldBrowserContextEnableBtm(content::BrowserContext* browser_context);

#endif  // CHROME_BROWSER_CHROME_CONTENT_BROWSER_CLIENT_H_
