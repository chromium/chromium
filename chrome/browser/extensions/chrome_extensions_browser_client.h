// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_CHROME_EXTENSIONS_BROWSER_CLIENT_H_
#define CHROME_BROWSER_EXTENSIONS_CHROME_EXTENSIONS_BROWSER_CLIENT_H_

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/lazy_instance.h"
#include "base/memory/scoped_refptr.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "build/build_config.h"
#include "build/chromeos_buildflags.h"
#include "chrome/browser/extensions/activity_log/activity_actions.h"
#include "extensions/browser/extensions_browser_client.h"
#include "extensions/browser/kiosk/kiosk_delegate.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/event_args.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/mojom/view_type.mojom.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "services/network/public/mojom/fetch_api.mojom.h"

namespace base {
class CommandLine;
}

namespace content {
class BrowserContext;
class WebContents;
}  // namespace content

namespace url {
class Origin;
}  // namespace url

namespace update_client {
class Configurator;
}

namespace extensions {
class ChromeProcessManagerDelegate;
class ComponentExtensionResourceManager;
class EventRouterForwarder;
class ExtensionCache;
class ExtensionsAPIClient;
class ProcessManagerDelegate;
class SafeBrowsingDelegate;
class ScopedBrowserContextKeepAlive;
class ServiceWorkerStartupDeferral;
class UserScriptListener;

// Implementation of BrowserClient for Chrome, which includes
// knowledge of Profiles, BrowserContexts and incognito.
//
// NOTE: Methods that do not require knowledge of browser concepts should be
// implemented in ChromeExtensionsClient even if they are only used in the
// browser process (see chrome/common/extensions/chrome_extensions_client.h).
class ChromeExtensionsBrowserClient : public ExtensionsBrowserClient {
 public:
  // Manifest settings override types.
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // LINT.IfChange(ManifestSettingsOverrideType)
  enum ManifestSettingsOverrideType {
    // No overrides.
    kNoOverride = 0,
    // Overrides the default search engine.
    kSearchEngine = 1,
    // Overrides the new tab page.
    kNewTabPage = 2,
    // Overrides the default search engine and new tab page.
    kSearchEngineAndNewTabPage = 3,

    kMaxValue = kSearchEngineAndNewTabPage,
  };
  // LINT.ThenChange(/tools/metrics/histograms/metadata/extensions/enums.xml:ManifestSettingsOverrideType)

  ChromeExtensionsBrowserClient();

  ChromeExtensionsBrowserClient(const ChromeExtensionsBrowserClient&) = delete;
  ChromeExtensionsBrowserClient& operator=(
      const ChromeExtensionsBrowserClient&) = delete;

  ~ChromeExtensionsBrowserClient() override;

  // Returns the single instance of `ChromeExtensionsBrowserClient`, or nullptr.
  static ChromeExtensionsBrowserClient* Get();

  // ExtensionsBrowserClient overrides:
  void Init() override;
  void StartTearDown() override;
  bool IsShuttingDown() override;
  bool AreExtensionsDisabled(const base::CommandLine& command_line,
                             content::BrowserContext* context) override;
  bool IsValidContext(void* context) override;
  bool IsSameContext(content::BrowserContext* first,
                     content::BrowserContext* second) override;
  bool HasOffTheRecordContext(content::BrowserContext* context) override;
  content::BrowserContext* GetOffTheRecordContext(
      content::BrowserContext* context) override;
  content::BrowserContext* GetOriginalContext(
      content::BrowserContext* context) override;
  content::BrowserContext* GetContextRedirectedToOriginal(
      content::BrowserContext* context) override;
  content::BrowserContext* GetContextRedirectedToOriginalWithoutAshInternals(
      content::BrowserContext* context) override;
  content::BrowserContext* GetContextOwnInstance(
      content::BrowserContext* context) override;
  content::BrowserContext* GetContextForOriginalOnly(
      content::BrowserContext* context) override;
  bool AreExtensionsDisabledForContext(
      content::BrowserContext* context) override;
#if BUILDFLAG(IS_CHROMEOS)
  bool IsActiveContext(content::BrowserContext* browser_context) const override;
#endif
  bool IsGuestSession(content::BrowserContext* context) const override;
  bool IsolatedModeReplacesIncognito(
      content::BrowserContext* context) const override;
  bool IsExtensionIncognitoEnabled(
      const ExtensionId& extension_id,
      content::BrowserContext* context) const override;
  bool IsExtensionIncognitoEnabled(
      const Extension* extension,
      content::BrowserContext* context) const override;
  bool CanExtensionCrossIncognito(
      const Extension* extension,
      content::BrowserContext* context) const override;
  BrowserContextLifetimeTracker* GetBrowserContextLifetimeTracker() override;
  base::FilePath GetBundleResourcePath(
      const network::ResourceRequest& request,
      const base::FilePath& extension_resources_path,
      int* resource_id) const override;
  void LoadResourceFromResourceBundle(
      const network::ResourceRequest& request,
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      const base::FilePath& resource_relative_path,
      int resource_id,
      scoped_refptr<net::HttpResponseHeaders> headers,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      content::BrowserContext* browser_context) override;
  bool AllowCrossRendererResourceLoad(
      const network::ResourceRequest& request,
      network::mojom::RequestDestination destination,
      ui::PageTransition page_transition,
      content::ChildProcessId child_id,
      bool is_incognito,
      const Extension* extension,
      const ExtensionSet& extensions,
      const ProcessMap& process_map,
      const GURL& upstream_url) override;
  void GetEarlyExtensionPrefsObservers(
      content::BrowserContext* context,
      std::vector<EarlyExtensionPrefsObserver*>* observers) const override;
  ProcessManagerDelegate* GetProcessManagerDelegate() const override;
  mojo::PendingRemote<network::mojom::URLLoaderFactory>
  GetControlledFrameEmbedderURLLoader(
      const url::Origin& app_origin,
      content::FrameTreeNodeId frame_tree_node_id,
      content::BrowserContext* browser_context) override;
  std::unique_ptr<ExtensionHostDelegate> CreateExtensionHostDelegate() override;
  bool DidVersionUpdate(content::BrowserContext* context) override;
  void PermitExternalProtocolHandler() override;
  bool IsInDemoMode() override;
  bool IsScreensaverInDemoMode(const std::string& app_id) override;
  bool IsRunningInForcedAppMode() override;
  bool IsAppModeForcedForApp(const ExtensionId& extension_id) override;
  bool IsLoggedInAsPublicAccount() override;
  ExtensionSystemProvider* GetExtensionSystemFactory() override;
  void RegisterBrowserInterfaceBindersForFrame(
      mojo::BinderMapWithContext<content::RenderFrameHost*>* binder_map,
      content::RenderFrameHost* render_frame_host,
      const Extension* extension) const override;
  std::unique_ptr<RuntimeAPIDelegate> CreateRuntimeAPIDelegate(
      content::BrowserContext* context) const override;
  const ComponentExtensionResourceManager*
  GetComponentExtensionResourceManager() override;
  void BroadcastEventToRenderers(
      events::HistogramValue histogram_value,
      const std::string& event_name,
      scoped_refptr<const EventArgs> args,
      bool dispatch_to_off_the_record_profiles) override;
  ExtensionCache* GetExtensionCache() override;
  bool IsBackgroundUpdateAllowed() override;
  bool IsMinBrowserVersionSupported(const std::string& min_version) override;
  void CreateExtensionWebContentsObserver(
      content::WebContents* web_contents) override;
  ExtensionWebContentsObserver* GetExtensionWebContentsObserver(
      content::WebContents* web_contents) override;
  void ReportError(content::BrowserContext* context,
                   std::unique_ptr<ExtensionError> error) override;
  void ClearBackForwardCache() override;
  void AttachExtensionTaskManagerTag(content::WebContents* web_contents,
                                     mojom::ViewType view_type) override;
  scoped_refptr<update_client::UpdateClient> CreateUpdateClient(
      scoped_refptr<update_client::Configurator>) override;
  scoped_refptr<update_client::Configurator> CreateUpdateClientConfigurator(
      content::BrowserContext* context) override;
  std::unique_ptr<ScopedBrowserContextKeepAlive> CreateUpdaterKeepAlive(
      content::BrowserContext* context) override;
  std::unique_ptr<ScopedBrowserContextKeepAlive> CreateCrxInstallerKeepAlive(
      content::BrowserContext* context) override;
  bool IsActivityLoggingEnabled(content::BrowserContext* context) override;
  bool IsTelemetryLoggingEnabled(content::BrowserContext* context) override;
  void GetTabAndWindowIdForWebContents(content::WebContents* web_contents,
                                       int* tab_id,
                                       int* window_id) override;
  KioskDelegate* GetKioskDelegate() override;
  SafeBrowsingDelegate* GetSafeBrowsingDelegate() override;
  std::string GetApplicationLocale() override;
  bool IsExtensionEnabled(const ExtensionId& extension_id,
                          content::BrowserContext* context) const override;
  bool IsWebUIAllowedToMakeNetworkRequests(const url::Origin& origin) override;
  network::mojom::NetworkContext* GetSystemNetworkContext() override;
  UserScriptListener* GetUserScriptListener() override;
  void SignalContentScriptsLoaded(content::BrowserContext* context) override;
  bool ShouldSchemeBypassNavigationChecks(
      const std::string& scheme) const override;
  bool IsDefaultSearchEngineRedirect(content::BrowserContext* context,
                                     const ExtensionId& extension_id,
                                     const GURL& request_url,
                                     const GURL& redirect_url) const override;
  base::FilePath GetSaveFilePath(content::BrowserContext* context) override;
  void SetLastSaveFilePath(content::BrowserContext* context,
                           const base::FilePath& path) override;
  bool HasIsolatedStorage(const ExtensionId& extension_id,
                          content::BrowserContext* context) override;
  base::expected<void, extensions::ScreenshotAccessError>
  IsScreenshotRestricted(content::WebContents* web_contents) const override;
  bool IsValidTabId(content::BrowserContext* context,
                    int tab_id,
                    bool include_incognito,
                    content::WebContents** web_contents) const override;
  ScriptExecutor* GetScriptExecutorForTab(
      content::WebContents& web_contents) override;
  void OnWillExecuteScript(content::WebContents* web_contents,
                           const ExtensionId& extension_id) override;
  bool IsUsbDeviceAllowedByPolicy(content::BrowserContext* context,
                                  const ExtensionId& extension_id,
                                  int vendor_id,
                                  int product_id) const override;
  bool IsApiAllowedForExtension(content::BrowserContext* context,
                                const Extension& extension,
                                std::string_view api_name) const override;
  void GetFavicon(content::BrowserContext* browser_context,
                  const Extension* extension,
                  const GURL& url,
                  base::CancelableTaskTracker* tracker,
                  base::OnceCallback<
                      void(scoped_refptr<base::RefCountedMemory> bitmap_data)>
                      callback) const override;
  std::vector<content::BrowserContext*> GetRelatedContextsForExtension(
      content::BrowserContext* browser_context,
      const Extension& extension) const override;
  void AddAdditionalAllowedHosts(
      const PermissionSet& desired_permissions,
      PermissionSet* granted_permissions) const override;
  void AddAPIActionToActivityLog(content::BrowserContext* browser_context,
                                 const ExtensionId& extension_id,
                                 const std::string& call_name,
                                 base::ListValue args,
                                 const std::string& extra) override;
  void AddEventToActivityLog(content::BrowserContext* browser_context,
                             const ExtensionId& extension_id,
                             const std::string& call_name,
                             base::ListValue args,
                             const std::string& extra) override;
  void AddDOMActionToActivityLog(content::BrowserContext* browser_context,
                                 const ExtensionId& extension_id,
                                 const std::string& call_name,
                                 base::ListValue args,
                                 const GURL& url,
                                 const std::u16string& url_title,
                                 int call_type) override;
  media_device_salt::MediaDeviceSaltService* GetMediaDeviceSaltService(
      content::BrowserContext* context) override;
  bool HasControlledFrameCapability(content::BrowserContext* context,
                                    const GURL& url) override;

// On Android, we rely on the stub implementations in ExtensionsBrowserClient
// for these methods, so we cannot declare them here (otherwise the linker
// sees them as un-implemented).
#if BUILDFLAG(ENABLE_EXTENSIONS)
  void CleanUpWebView(content::BrowserContext* browser_context,
                      int embedder_process_id,
                      int view_instance_id) override;
  void GetWebViewStoragePartitionConfig(
      content::BrowserContext* browser_context,
      content::SiteInstance* owner_site_instance,
      const std::string& partition_name,
      bool in_memory,
      base::OnceCallback<void(std::optional<content::StoragePartitionConfig>)>
          callback) override;
  custom_handlers::ProtocolHandlerRegistry* GetProtocolHandlerRegistry(
      content::BrowserContext* context) override;
#endif  // BUILDFLAG(ENABLE_EXTENSIONS)

  void CheckManagementPolicy(content::BrowserContext* context) override;
  scoped_refptr<safe_browsing::SafeBrowsingDatabaseManager>
  GetSafeBrowsingDatabaseManager() const override;
  std::optional<safe_browsing::SBProtocolConfig> GetSBProtocolConfig()
      const override;
  void OnActiveTabPermissionGranted(
      const Extension* extension,
      content::WebContents* web_contents) const override;
  ExtensionManagementClient* GetExtensionManagementClient(
      content::BrowserContext* context) override;
  void RunBlockActionsIfNeeded(const Extension* extension,
                               content::WebContents* web_contents,
                               SitePermissionsHelper* permission_helper,
                               bool* reload_required) override;
  void ShowReloadBubbleForAllExtensions(
      const std::vector<const Extension*>& extensions,
      content::WebContents* web_contents) override;
  bool HasBeenBlocked(const Extension& extension,
                      content::WebContents* web_contents) const override;
  void ShowWarningMessageBox(const std::u16string& title,
                             const std::u16string& message) override;
  void RecordCommandLineMetricsOnUnpackedInstallation(
      content::BrowserContext* context,
      const Extension* extension) const override;
  ExtensionAssetsManager* GetAssetsManager() override;
  Blocklist* GetBlocklist(content::BrowserContext* context) override;
  InstallStageTracker* GetInstallStageTracker(
      content::BrowserContext* context) override;
  InstallTracker* GetInstallTracker(content::BrowserContext* context) override;
  InstallVerifier* GetInstallVerifier(
      content::BrowserContext* context) override;
  SharedModuleService* GetSharedModuleService(
      content::BrowserContext* context) override;
  void UpdateCheckIfEnabled(content::BrowserContext* context) override;
  base::FilePath GetUserDataDir() override;
  scoped_refptr<CrxInstaller> CreateCrxInstallerFromDownloadItem(
      content::BrowserContext* context,
      const download::DownloadItem& download) override;
  std::unique_ptr<image_fetcher::ImageDecoder> CreateImageDecoder() override;
  bool CanUseNonComponentExtensions(content::BrowserContext* context) override;
  void CanInstallExtensionByPolicy(
      content::BrowserContext* context,
      const ExtensionId& extension_id,
      const base::Version& extension_version,
      base::OnceCallback<void(bool, std::u16string)> callback) override;
  std::unique_ptr<ExtensionInstallPromptClient> CreateInstallPrompt(
      content::WebContents* web_contents,
      std::unique_ptr<InstallPromptData> prompt) override;
  std::unique_ptr<ExtensionInstallPromptClient>
  CreateInstallPromptForNativeWindow(
      gfx::NativeWindow native_window,
      content::BrowserContext& browser_context,
      std::unique_ptr<InstallPromptData> prompt) override;
  gfx::NativeWindow GetNativeWindowForFunction(
      ExtensionFunction& function) override;
  bool IsLazyKeyedServiceInstantiationEnabled() const override;
  bool IsLazySocketAndUsbKeyedServiceInstantiationEnabled() const override;
  bool IsLazyChromeOSResourceKeyedServiceInstantiationEnabled() const override;
  bool IsDeferringServiceWorkerStartup() const override;
  [[nodiscard]] base::CallbackListSubscription
  RegisterOnServiceWorkerStartupDeferralComplete(
      base::OnceClosure callback) override;

  // Arms one-shot extension service worker startup deferral with a failsafe
  // timeout of `timeout` (restarted once initial tab monitoring begins).
  // No-op when `kDeferExtensionServiceWorkerStartup` is disabled, on
  // subsequent calls after arming, or with a non-positive `timeout`.
  void ArmServiceWorkerStartupDeferral(base::TimeDelta timeout);

  // Observes `web_contents` (may be null) and ends startup deferral on its
  // first visually non-empty paint, destruction, or timeout. Passing nullptr
  // or an already-painted or being-destroyed `web_contents` completes deferral
  // immediately. No-op if deferral is not currently active or already
  // monitoring a `WebContents`.
  void MonitorFirstWebContentsPaintForStartupDeferral(
      content::WebContents* web_contents);

  void SetAPIClientForTest(std::unique_ptr<ExtensionsAPIClient> client);

  static void set_did_chrome_update_for_testing(bool did_update);

  void set_on_clear_back_forward_cache_for_test(base::OnceClosure closure) {
    on_clear_back_forward_cache_for_test_ = std::move(closure);
  }

 private:
  friend struct base::LazyInstanceTraitsBase<ChromeExtensionsBrowserClient>;

  void TearDownServiceWorkerStartupDeferral();

  void AddAPIActionOrEventToActivityLog(
      content::BrowserContext* browser_context,
      const ExtensionId& extension_id,
      Action::ActionType action_type,
      const std::string& call_name,
      base::ListValue args,
      const std::string& extra);

  // Support for ProcessManager. May be null on some platforms (e.g. Android).
  std::unique_ptr<ChromeProcessManagerDelegate> process_manager_delegate_;

  // May be null on some platforms (e.g. Android).
  std::unique_ptr<ComponentExtensionResourceManager> resource_manager_;

  // Client for API implementations.
  std::unique_ptr<ExtensionsAPIClient> api_client_;

  std::unique_ptr<ExtensionCache> extension_cache_;

  std::unique_ptr<KioskDelegate> kiosk_delegate_;

  std::unique_ptr<SafeBrowsingDelegate> safe_browsing_delegate_;

  std::unique_ptr<UserScriptListener> user_script_listener_;

  scoped_refptr<EventRouterForwarder> event_router_forwarder_;

  base::OnceClosure on_clear_back_forward_cache_for_test_;

  // False once startup deferral arming has been attempted or teardown has
  // started, preventing arming more than once or during shutdown.
  bool can_arm_service_worker_startup_deferral_ = true;
  std::unique_ptr<ServiceWorkerStartupDeferral>
      service_worker_startup_deferral_;
};

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_CHROME_EXTENSIONS_BROWSER_CLIENT_H_
