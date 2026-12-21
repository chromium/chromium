// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef EXTENSIONS_BROWSER_EXTENSIONS_BROWSER_CLIENT_H_
#define EXTENSIONS_BROWSER_EXTENSIONS_BROWSER_CLIENT_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/scoped_refptr.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/common/child_process_id.h"
#include "extensions/browser/extension_event_histogram_value.h"
#include "extensions/common/event_args.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/mojom/view_type.mojom-forward.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "services/network/public/mojom/fetch_api.mojom-forward.h"
#include "services/network/public/mojom/url_loader.mojom-forward.h"
#include "services/network/public/mojom/url_loader_factory.mojom-forward.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/native_ui_types.h"

class ExtensionFunction;
class ExtensionFunctionRegistry;
class GURL;

namespace base {
class CommandLine;
class FilePath;
class ListValue;
class RefCountedMemory;
class Version;
}  // namespace base

namespace content {
class BrowserContext;
class RenderFrameHost;
class SiteInstance;
class StoragePartitionConfig;
class WebContents;
}  // namespace content

namespace download {
class DownloadItem;
}  // namespace download

namespace image_fetcher {
class ImageDecoder;
}  // namespace image_fetcher

namespace mojo {
template <typename>
class BinderMapWithContext;
}  // namespace mojo

namespace net {
class HttpResponseHeaders;
}  // namespace net

namespace network {
struct ResourceRequest;
namespace mojom {
class NetworkContext;
}
}  // namespace network

namespace update_client {
class Configurator;
class UpdateClient;
}  // namespace update_client

namespace url {
class Origin;
}  // namespace url

namespace base {
class CancelableTaskTracker;
}  // namespace base

namespace media_device_salt {
class MediaDeviceSaltService;
}  // namespace media_device_salt

namespace custom_handlers {
class ProtocolHandlerRegistry;
}  // namespace custom_handlers

namespace safe_browsing {
class SafeBrowsingDatabaseManager;
struct SBProtocolConfig;
}  // namespace safe_browsing

namespace extensions {

class Blocklist;
class BrowserContextLifetimeTracker;
class ComponentExtensionResourceManager;
class CrxInstaller;
class EarlyExtensionPrefsObserver;
class Extension;
class ExtensionAssetsManager;
class ExtensionCache;
class ExtensionError;
class ExtensionHostDelegate;
class ExtensionInstallPromptClient;
class ExtensionManagementClient;
class ExtensionSet;
class ExtensionSystem;
class ExtensionSystemProvider;
class ExtensionWebContentsObserver;
class ExtensionsBrowserAPIProvider;
class InstallPromptData;
class InstallStageTracker;
class InstallTracker;
class InstallVerifier;
class KioskDelegate;
class PermissionSet;
class ProcessManagerDelegate;
class ProcessMap;
class RuntimeAPIDelegate;
class SafeBrowsingDelegate;
class ScopedBrowserContextKeepAlive;
class ScriptExecutor;
class SharedModuleService;
class SitePermissionsHelper;
class UserScriptListener;
enum class ScreenshotAccessError;

// Interface to allow the extensions module to make browser-process-specific
// queries of the embedder. Should be Set() once in the browser process.
//
// NOTE: Methods that do not require knowledge of browser concepts should be
// added in ExtensionsClient (extensions/common/extensions_client.h) even if
// they are only used in the browser process.
class ExtensionsBrowserClient {
 public:
  ExtensionsBrowserClient();
  ExtensionsBrowserClient(const ExtensionsBrowserClient&) = delete;
  ExtensionsBrowserClient& operator=(const ExtensionsBrowserClient&) = delete;
  virtual ~ExtensionsBrowserClient();

  // Returns the single instance of `this`.
  static ExtensionsBrowserClient* Get();

  // Sets and initializes the single instance.
  static void Set(ExtensionsBrowserClient* client);

  // Registers all extension functions.
  void RegisterExtensionFunctions(ExtensionFunctionRegistry* registry);

  // Adds a new API provider to the client.
  void AddAPIProvider(std::unique_ptr<ExtensionsBrowserAPIProvider> provider);

  /////////////////////////////////////////////////////////////////////////////
  // Virtual Methods

  // Initializes the client. For Chrome, must be called after g_browser_process
  // is constructed, due to dependencies of UserScriptLoader.
  virtual void Init() = 0;

  // Alerts the ExtensionsBrowserClient that the browser is shutting down,
  // indicating that we should perform any teardown necessary before being
  // destroyed (e.g. unsubscribing observers, or any other pre-emptive freeing
  // of resources. Note that we may still receive calls from other shutting
  // down objects after this call, so this should primarily be used for things
  // that may need to be cleaned up before other parts of the browser).
  virtual void StartTearDown();

  // Returns true if the embedder has started shutting down.
  virtual bool IsShuttingDown() = 0;

  // Returns true if extensions have been disabled (e.g. via a command-line flag
  // or preference).
  virtual bool AreExtensionsDisabled(const base::CommandLine& command_line,
                                     content::BrowserContext* context) = 0;

  // Returns true if the `context` is known to the embedder.
  // Note: This is a `void*` to ensure downstream uses do not use the `context`
  // in case it is *not* valid.
  virtual bool IsValidContext(void* context) = 0;

  // Returns true if the BrowserContexts could be considered equivalent, for
  // example, if one is an off-the-record context owned by the other.
  virtual bool IsSameContext(content::BrowserContext* first,
                             content::BrowserContext* second) = 0;

  // Returns true if `context` has an off-the-record context associated with it.
  virtual bool HasOffTheRecordContext(content::BrowserContext* context) = 0;

  // Returns the off-the-record context associated with `context`. If `context`
  // is already off-the-record, returns `context`.
  // WARNING: This may create a new off-the-record context. To avoid creating
  // another context, check HasOffTheRecordContext() first.
  virtual content::BrowserContext* GetOffTheRecordContext(
      content::BrowserContext* context) = 0;

  // Returns the original "recording" context. This method returns `context` if
  // `context` is not incognito.
  virtual content::BrowserContext* GetOriginalContext(
      content::BrowserContext* context) = 0;

  // The below methods are modeled off `Profile` and `ProfileSelections` in
  // //chrome where their implementation filters out Profiles based on their
  // types (Regular, Guest, System, etc..) and sub-implementation (Original vs
  // OTR).

  // - if `context` is a System Profile: returns null.
  // - if `context` is Original: returns itself.
  // - if `context` is OTR: returns the associated parent context.
  // - if `context` is ash internals: returns the associated parent context.
  virtual content::BrowserContext* GetContextRedirectedToOriginal(
      content::BrowserContext* context) = 0;

  // Similar to GetContextRedirectedToOriginal(), but additionally filters out
  // ash-internal profiles.
  // - if `context` is a System Profile: returns null.
  // - if `context` is Original: returns itself.
  // - if `context` is OTR: returns the associated parent context.
  // - if `context` is ash internals: returns null.
  virtual content::BrowserContext*
  GetContextRedirectedToOriginalWithoutAshInternals(
      content::BrowserContext* context) = 0;

  // - if `context` is a System Profile: returns null.
  // - if `context` is Original: returns itself.
  // - if `context` is OTR: returns itself.
  virtual content::BrowserContext* GetContextOwnInstance(
      content::BrowserContext* context) = 0;

  // - if `context` is a System Profile: returns null.
  // - if `context` is Original: returns itself.
  // - if `context` is OTR: returns null.
  virtual content::BrowserContext* GetContextForOriginalOnly(
      content::BrowserContext* context) = 0;

  // Returns whether the `context` has extensions disabled.
  // An example of an implementation of `BrowserContext` that has extensions
  // disabled is `Profile` of type System Profile.
  virtual bool AreExtensionsDisabledForContext(
      content::BrowserContext* context) = 0;

#if BUILDFLAG(IS_CHROMEOS)
  // Returns true if `browser_context` is the active one.
  virtual bool IsActiveContext(
      content::BrowserContext* browser_context) const = 0;
#endif

  // Returns true if `context` corresponds to a guest session.
  virtual bool IsGuestSession(content::BrowserContext* context) const = 0;

  // Returns true if Enterprise Isolated Mode replaces Incognito mode.
  virtual bool IsolatedModeReplacesIncognito(
      content::BrowserContext* context) const;

  // Returns true if `extension_id` can run in an incognito window.
  virtual bool IsExtensionIncognitoEnabled(
      const ExtensionId& extension_id,
      content::BrowserContext* context) const = 0;
  virtual bool IsExtensionIncognitoEnabled(
      const Extension* extension,
      content::BrowserContext* context) const = 0;

  // Returns true if `extension` can see events and data from another
  // sub-profile (incognito to original profile, or vice versa).
  virtual bool CanExtensionCrossIncognito(
      const extensions::Extension* extension,
      content::BrowserContext* context) const = 0;

  // Returns a tracker for watching a BrowserContext's off-the-record
  // sibling's lifecycle, or null if this embedder does not support it.
  virtual BrowserContextLifetimeTracker* GetBrowserContextLifetimeTracker() = 0;

  // Return the resource relative path and id for the given request.
  virtual base::FilePath GetBundleResourcePath(
      const network::ResourceRequest& request,
      const base::FilePath& extension_resources_path,
      int* resource_id) const = 0;

  // Creates and starts a URLLoader to load an extension resource from the
  // embedder's resource bundle (.pak) files. Used for component extensions.
  virtual void LoadResourceFromResourceBundle(
      const network::ResourceRequest& request,
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      const base::FilePath& resource_relative_path,
      int resource_id,
      scoped_refptr<net::HttpResponseHeaders> headers,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      content::BrowserContext* browser_context) = 0;

  // Returns true if the embedder wants to allow a chrome-extension:// resource
  // request coming from renderer A to access a resource in an extension running
  // in renderer B. For example, Chrome overrides this to provide support for
  // webview and dev tools. May be called on either the UI or IO thread.
  virtual bool AllowCrossRendererResourceLoad(
      const network::ResourceRequest& request,
      network::mojom::RequestDestination destination,
      ui::PageTransition page_transition,
      content::ChildProcessId child_id,
      bool is_incognito,
      const Extension* extension,
      const ExtensionSet& extensions,
      const ProcessMap& process_map,
      const GURL& upstream_url) = 0;

  // Populates a list of ExtensionPrefs observers to be attached to each
  // BrowserContext's ExtensionPrefs upon construction. These observers
  // are not owned by ExtensionPrefs.
  virtual void GetEarlyExtensionPrefsObservers(
      content::BrowserContext* context,
      std::vector<EarlyExtensionPrefsObserver*>* observers) const = 0;

  // Returns the ProcessManagerDelegate shared across all BrowserContexts. May
  // return NULL in tests or for simple embedders.
  virtual ProcessManagerDelegate* GetProcessManagerDelegate() const = 0;

  virtual mojo::PendingRemote<network::mojom::URLLoaderFactory>
  GetControlledFrameEmbedderURLLoader(
      const url::Origin& app_origin,
      content::FrameTreeNodeId frame_tree_node_id,
      content::BrowserContext* browser_context) = 0;

  // Creates a new ExtensionHostDelegate instance.
  virtual std::unique_ptr<ExtensionHostDelegate>
  CreateExtensionHostDelegate() = 0;

  // Returns true if the client version has updated since the last run. Called
  // once each time the extensions system is loaded per browser_context. The
  // implementation may wish to use the BrowserContext to record the current
  // version for later comparison.
  virtual bool DidVersionUpdate(content::BrowserContext* context) = 0;

  // Permits an external protocol handler to be launched. See
  // ExternalProtocolHandler::PermitLaunchUrl() in Chrome.
  virtual void PermitExternalProtocolHandler() = 0;

  // Return true if the device is enrolled in Demo Mode.
  virtual bool IsInDemoMode() = 0;

  // Return true if `app_id` matches the screensaver and the device is enrolled
  // in Demo Mode.
  virtual bool IsScreensaverInDemoMode(const std::string& app_id) = 0;

  // Return true if the system is run in forced app mode.
  virtual bool IsRunningInForcedAppMode() = 0;

  // Returns whether the system is run in forced app mode for app with the
  // provided extension ID.
  virtual bool IsAppModeForcedForApp(const ExtensionId& id) = 0;

  // Return true if the user is logged in as a public session.
  virtual bool IsLoggedInAsPublicAccount() = 0;

  // Returns the factory that provides an ExtensionSystem to be returned from
  // ExtensionSystem::Get.
  virtual ExtensionSystemProvider* GetExtensionSystemFactory() = 0;

  // Registers additional interfaces to a binder map for a browser interface
  // broker.
  virtual void RegisterBrowserInterfaceBindersForFrame(
      mojo::BinderMapWithContext<content::RenderFrameHost*>* binder_map,
      content::RenderFrameHost* render_frame_host,
      const Extension* extension) const = 0;

  // Creates a RuntimeAPIDelegate responsible for handling extensions
  // management-related events such as update and installation on behalf of the
  // core runtime API implementation.
  virtual std::unique_ptr<RuntimeAPIDelegate> CreateRuntimeAPIDelegate(
      content::BrowserContext* context) const = 0;

  // Returns the manager of resource bundles used in extensions. Returns NULL if
  // the manager doesn't exist.
  virtual const ComponentExtensionResourceManager*
  GetComponentExtensionResourceManager() = 0;

  // Propagate a event to all the renderers in every browser context. The
  // implementation must be safe to call from any thread.
  virtual void BroadcastEventToRenderers(
      events::HistogramValue histogram_value,
      const std::string& event_name,
      scoped_refptr<const EventArgs> args,
      bool dispatch_to_off_the_record_profiles) = 0;

  // Gets the single ExtensionCache instance shared across the browser process.
  virtual ExtensionCache* GetExtensionCache() = 0;

  // Indicates whether extension update checks should be allowed.
  virtual bool IsBackgroundUpdateAllowed() = 0;

  // Indicates whether an extension update which specifies its minimum browser
  // version as `min_version` can be installed by the client. Not all extensions
  // embedders share the same versioning model, so interpretation of the string
  // is left up to the embedder.
  virtual bool IsMinBrowserVersionSupported(const std::string& min_version) = 0;

  // Embedders can override this function to handle extension errors.
  virtual void ReportError(content::BrowserContext* context,
                           std::unique_ptr<ExtensionError> error);

  // Creates a new instance of an ExtensionWebContentsObserver and attaches it
  // to the given `web_contents`.
  virtual void CreateExtensionWebContentsObserver(
      content::WebContents* web_contents) = 0;

  // Returns the ExtensionWebContentsObserver for the given `web_contents`.
  virtual ExtensionWebContentsObserver* GetExtensionWebContentsObserver(
      content::WebContents* web_contents) = 0;

  // Cleans up browser-side state associated with a WebView that is being
  // destroyed.
  virtual void CleanUpWebView(content::BrowserContext* browser_context,
                              int embedder_process_id,
                              int view_instance_id) {}

  // Clears the back-forward cache for all active tabs across all browser
  // contexts.
  virtual void ClearBackForwardCache() {}

  // Attaches the task manager extension tag to `web_contents`, if needed based
  // on `view_type`, so that its corresponding task shows up in the task
  // manager.
  virtual void AttachExtensionTaskManagerTag(content::WebContents* web_contents,
                                             mojom::ViewType view_type) {}

  // Returns a new UpdateClient.
  virtual scoped_refptr<update_client::UpdateClient> CreateUpdateClient(
      scoped_refptr<update_client::Configurator> configurator);

  // Returns a new update_client::Configurator.
  virtual scoped_refptr<update_client::Configurator>
  CreateUpdateClientConfigurator(content::BrowserContext* context);

  // Returns a new ScopedBrowserContextKeepAlive, or nullptr if the embedder
  // does not support keeping the context alive while the updater is running.
  virtual std::unique_ptr<ScopedBrowserContextKeepAlive> CreateUpdaterKeepAlive(
      content::BrowserContext* context);

  // Returns a new ScopedBrowserContextKeepAlive, or nullptr if the embedder
  // does not support keeping the context alive while the installer is running.
  virtual std::unique_ptr<ScopedBrowserContextKeepAlive>
  CreateCrxInstallerKeepAlive(content::BrowserContext* context);

  // Returns true if activity logging is enabled for the given `context`.
  virtual bool IsActivityLoggingEnabled(content::BrowserContext* context);

  // Returns true if telemetry logging is enabled for the given `context`.
  virtual bool IsTelemetryLoggingEnabled(content::BrowserContext* context);

  // Retrives the embedder's notion of tab and window ID for a given
  // WebContents. May return -1 for either or both values if the embedder does
  // not implement any such concepts. This is used to support the WebRequest API
  // exposing such numbers to callers.
  virtual void GetTabAndWindowIdForWebContents(
      content::WebContents* web_contents,
      int* tab_id,
      int* window_id);

  // Returns a delegate that provides kiosk mode functionality.
  virtual KioskDelegate* GetKioskDelegate() = 0;

  // Returns a delegate that provides safe browsing functionality.
  virtual SafeBrowsingDelegate* GetSafeBrowsingDelegate() = 0;

  // Returns the locale used by the application.
  virtual std::string GetApplicationLocale() = 0;

  // Returns whether `extension_id` is currently enabled.
  // This will only return a valid answer for installed extensions (regardless
  // of whether it is currently loaded or not) under the provided `context`.
  // Loaded extensions return true if they are currently loaded or terminated.
  // Unloaded extensions will return true if they are not blocked, disabled,
  // blocklisted or uninstalled (for external extensions). The default return
  // value of this function is false.
  virtual bool IsExtensionEnabled(const ExtensionId& extension_id,
                                  content::BrowserContext* context) const;

  // http://crbug.com/40091019
  // Renderers with WebUI bindings shouldn't make http(s) requests for security
  // reasons (e.g. to avoid malicious responses being able to run code in
  // priviliged renderers). Fix these webui's to make requests through C++
  // code instead.
  virtual bool IsWebUIAllowedToMakeNetworkRequests(const url::Origin& origin);

  virtual network::mojom::NetworkContext* GetSystemNetworkContext();

  virtual UserScriptListener* GetUserScriptListener();

  // Called when all initial script loads from extensions have been completed
  // for the given BrowserContext.
  virtual void SignalContentScriptsLoaded(content::BrowserContext* context);

  // Returns whether `scheme` should bypass extension-specific navigation checks
  // (e.g. whether the `scheme` is allowed to initiate navigations to extension
  // resources that are not declared as web accessible).
  virtual bool ShouldSchemeBypassNavigationChecks(
      const std::string& scheme) const;

  // Checks whether the given `request_url` and `redirect_url` correspond to a
  // Default Search Engine redirect.
  virtual bool IsDefaultSearchEngineRedirect(content::BrowserContext* context,
                                             const ExtensionId& extension_id,
                                             const GURL& request_url,
                                             const GURL& redirect_url) const;

  // Gets and sets the last save (download) path for a given context.
  virtual base::FilePath GetSaveFilePath(content::BrowserContext* context);
  virtual void SetLastSaveFilePath(content::BrowserContext* context,
                                   const base::FilePath& path);

  // Returns true if the `extension_id` requires its own isolated storage
  // partition.
  virtual bool HasIsolatedStorage(const ExtensionId& extension_id,
                                  content::BrowserContext* context);

  // Returns whether screenshot of `web_contents` is restricted due to
  // preference or Data Leak Protection policy.
  virtual base::expected<void, ScreenshotAccessError> IsScreenshotRestricted(
      content::WebContents* web_contents) const;

  // Returns true if `tab_id` exists on `browser_context`. `browser_context`
  // may be null (e.g. after an ExtensionFunction has been shut down); return
  // false then.
  virtual bool IsValidTabId(content::BrowserContext* browser_context,
                            int tab_id,
                            bool include_incognito,
                            content::WebContents** web_contents) const;

  // Returns the script executor for `web_contents`.
  virtual ScriptExecutor* GetScriptExecutorForTab(
      content::WebContents& web_contents);

  // Called before `extension_id` injects JavaScript into `web_contents`. No-op
  // by default; can't affect the injection.
  virtual void OnWillExecuteScript(content::WebContents* web_contents,
                                   const ExtensionId& extension_id);

  // Return true if the USB device is allowed by policy.
  virtual bool IsUsbDeviceAllowedByPolicy(content::BrowserContext* context,
                                          const ExtensionId& extension_id,
                                          int vendor_id,
                                          int product_id) const;

  // Returns whether `extension` may use the extension API `api_name` in
  // `context`. `api_name` is the full name of a function or event, such as
  // "tabs.query" or "tabs.onCreated". This lets the embedder take an API away
  // from an extension at run time, on top of the availability rules in the
  // features files. Returns true by default.
  //
  // This is asked for extension function calls, for events dispatched through
  // EventDispatchHelper, and for message channels opened to a tab. Other
  // message channels and EventRouter::DispatchEventToSender() don't ask.
  //
  // TODO(crbug.com/593046030): The renderer doesn't know the answer, so it
  // still exposes an API that isn't allowed, and calls to it fail. Hide the
  // API from the bindings as well. This check stays as the enforcement.
  virtual bool IsApiAllowedForExtension(content::BrowserContext* context,
                                        const Extension& extension,
                                        std::string_view api_name) const;

  // Populate callback with the asynchronously retrieved cached favicon image.
  virtual void GetFavicon(
      content::BrowserContext* browser_context,
      const Extension* extension,
      const GURL& url,
      base::CancelableTaskTracker* tracker,
      base::OnceCallback<void(
          scoped_refptr<base::RefCountedMemory> bitmap_data)> callback) const;

  // Returns all BrowserContexts related to the given extension. For an
  // extension limited to a signal context, this will be a vector of the single
  // passed-in context. For extensions allowed to run in incognito contexts
  // associated with `browser_context`, this will include all those contexts.
  // Note: It may not be appropriate to treat these the same depending on
  // whether the extension runs in "split" or "spanning" mode.
  virtual std::vector<content::BrowserContext*> GetRelatedContextsForExtension(
      content::BrowserContext* browser_context,
      const Extension& extension) const;

  // Adds any hosts that should be automatically considered "granted" if
  // requested to `granted_permissions`.
  virtual void AddAdditionalAllowedHosts(
      const PermissionSet& desired_permissions,
      PermissionSet* granted_permissions) const;

  virtual void AddAPIActionToActivityLog(
      content::BrowserContext* browser_context,
      const ExtensionId& extension_id,
      const std::string& call_name,
      base::ListValue args,
      const std::string& extra);
  virtual void AddEventToActivityLog(content::BrowserContext* context,
                                     const ExtensionId& extension_id,
                                     const std::string& call_name,
                                     base::ListValue args,
                                     const std::string& extra);
  virtual void AddDOMActionToActivityLog(
      content::BrowserContext* browser_context,
      const ExtensionId& extension_id,
      const std::string& call_name,
      base::ListValue args,
      const GURL& url,
      const std::u16string& url_title,
      int call_type);

  // Invokes `callback` with the StoragePartitionConfig that should be used for
  // a <webview> or <controlledframe> with the given `partition_name` that is
  // owned by a frame within `owner_site_instance`.
  virtual void GetWebViewStoragePartitionConfig(
      content::BrowserContext* browser_context,
      content::SiteInstance* owner_site_instance,
      const std::string& partition_name,
      bool in_memory,
      base::OnceCallback<void(std::optional<content::StoragePartitionConfig>)>
          callback);

  // Returns a service that provides persistent salts for generating media
  // device IDs. Can be null if the embedder does not support persistent salts.
  virtual media_device_salt::MediaDeviceSaltService* GetMediaDeviceSaltService(
      content::BrowserContext* context);

  // TODO(crbug.com/399198255): as per rdcronin@: this doesn't belong here,
  // since extensions shouldn't have knowledge of Controlled Frame.
  virtual bool HasControlledFrameCapability(content::BrowserContext* context,
                                            const GURL& url);

  // Returns the ProtocolHandlerRegistry instance associated with the user
  // profile, or null if the embedder has none; extension protocol_handlers
  // are then ignored.
  virtual custom_handlers::ProtocolHandlerRegistry* GetProtocolHandlerRegistry(
      content::BrowserContext* context);

  // Go through each extension and unload those that are not allowed to run by
  // management policy providers (ie. network admin and Google-managed
  // blocklist).
  virtual void CheckManagementPolicy(content::BrowserContext* context);

  // Get the locally-managed database manager of the safe browsing service.
  virtual scoped_refptr<safe_browsing::SafeBrowsingDatabaseManager>
  GetSafeBrowsingDatabaseManager() const;

  // Get the default SB protocol config struct from the safe browsing service.
  virtual std::optional<safe_browsing::SBProtocolConfig> GetSBProtocolConfig()
      const;

  // Notifies the ExtensionActionRunner that an extension has been granted
  // active tab permissions. This will run any pending injections for that
  // extension.
  virtual void OnActiveTabPermissionGranted(
      const Extension* extension,
      content::WebContents* web_contents) const;

  // Returns the client of ExtensionManagement.
  virtual ExtensionManagementClient* GetExtensionManagementClient(
      content::BrowserContext* context);

  // Runs blocked actions that were blocked for the given `extension`. If
  // blocked actions requires the page to be reloaded, `reload_required` will
  // be set to true.
  virtual void RunBlockActionsIfNeeded(const Extension* extension,
                                       content::WebContents* web_contents,
                                       SitePermissionsHelper* permission_helper,
                                       bool* reload_required);

  // Shows the reload bubble for all specified `extensions`.
  virtual void ShowReloadBubbleForAllExtensions(
      const std::vector<const Extension*>& extensions,
      content::WebContents* web_contents);

  // Returns whether the given `extension` has been blocked on the specified
  // `web_contents`.
  virtual bool HasBeenBlocked(const Extension& extension,
                              content::WebContents* web_contents) const;

  // Shows a dialog box with the given |title| and |message|.
  virtual void ShowWarningMessageBox(const std::u16string& title,
                                     const std::u16string& message);

  // Records command-line extension metrics, emitted when a command line
  // extension is installed.
  virtual void RecordCommandLineMetricsOnUnpackedInstallation(
      content::BrowserContext* context,
      const Extension* extension) const;

  // Returns the implementation of ExtensionAssetsManager.
  // On ChromeOS, this provides a platform-specific implementation, while
  // other platforms fall back to a trivial default implementation.
  virtual ExtensionAssetsManager* GetAssetsManager();

  // Returns GetBlocklist associated with `context`.
  virtual Blocklist* GetBlocklist(content::BrowserContext* context);

  // Returns InstallStageTracker associated with `context`.
  virtual InstallStageTracker* GetInstallStageTracker(
      content::BrowserContext* context);

  // Returns InstallTracker associated with `context`.
  virtual InstallTracker* GetInstallTracker(content::BrowserContext* context);

  // Returns InstallVerifier associated with `context`.
  virtual InstallVerifier* GetInstallVerifier(content::BrowserContext* context);

  // Returns SharedModuleService associated with `context`.
  virtual SharedModuleService* GetSharedModuleService(
      content::BrowserContext* context);

  // Run an update check if the updater is enabled.
  virtual void UpdateCheckIfEnabled(content::BrowserContext* context);

  // Returns the path to the user's data directory.
  virtual base::FilePath GetUserDataDir();

  // Creates and pre-configures a CrxInstaller with an install prompt UI for a
  // given |download_item|.
  virtual scoped_refptr<CrxInstaller> CreateCrxInstallerFromDownloadItem(
      content::BrowserContext* context,
      const download::DownloadItem& download);

  // Creates an implementation of image_fetcher::ImageDecoder.
  virtual std::unique_ptr<image_fetcher::ImageDecoder> CreateImageDecoder();

  // Returns whether the given browser context is allowed to use non-component
  // extensions.
  virtual bool CanUseNonComponentExtensions(content::BrowserContext* context);

  // Checks whether the extension can be installed based on policy.
  virtual void CanInstallExtensionByPolicy(
      content::BrowserContext* context,
      const ExtensionId& extension_id,
      const base::Version& extension_version,
      base::OnceCallback<void(bool, std::u16string)> callback);

  // Creates install prompt UI.
  virtual std::unique_ptr<ExtensionInstallPromptClient> CreateInstallPrompt(
      content::WebContents* web_contents,
      std::unique_ptr<InstallPromptData> prompt);

  // Creates install prompt UI anchored to `native_window` rather than a
  // WebContents, for use when `function`'s caller has no directly associated
  // WebContents (e.g. an extension service worker).
  virtual std::unique_ptr<ExtensionInstallPromptClient>
  CreateInstallPromptForNativeWindow(gfx::NativeWindow native_window,
                                     content::BrowserContext& browser_context,
                                     std::unique_ptr<InstallPromptData> prompt);

  // Returns a native window suitable for anchoring UI (e.g. a
  // permission-request prompt) triggered by `function`. Returns null if none
  // is found.
  virtual gfx::NativeWindow GetNativeWindowForFunction(
      ExtensionFunction& function);

  // Returns true if lazy keyed service instantiation is enabled for extension
  // services.
  virtual bool IsLazyKeyedServiceInstantiationEnabled() const;
  virtual bool IsLazySocketAndUsbKeyedServiceInstantiationEnabled() const;

  // Returns true if lazy keyed service instantiation is enabled for ChromeOS
  // extension API resource manager and dispatcher services.
  virtual bool IsLazyChromeOSResourceKeyedServiceInstantiationEnabled() const;

  // Returns true while the embedder is deferring non-blocking extension
  // service worker starts during initial browser startup. Any embedder that
  // returns true must eventually complete the deferral (transitioning this to
  // false) and run callbacks registered via
  // `RegisterOnServiceWorkerStartupDeferralComplete()` unless shutting down.
  virtual bool IsDeferringServiceWorkerStartup() const;

  // Registers `callback` to run on the UI thread once initial extension
  // service worker startup deferral completes. Must only be called while
  // `IsDeferringServiceWorkerStartup()` is true, and must be overridden by any
  // embedder that returns true from `IsDeferringServiceWorkerStartup()` so
  // registered callbacks eventually run when deferral ends (unless shutting
  // down).
  [[nodiscard]] virtual base::CallbackListSubscription
  RegisterOnServiceWorkerStartupDeferralComplete(base::OnceClosure callback);

 protected:
  std::unique_ptr<ExtensionAssetsManager> assets_manager_;

 private:
  std::vector<std::unique_ptr<ExtensionsBrowserAPIProvider>> providers_;
};

}  // namespace extensions

#endif  // EXTENSIONS_BROWSER_EXTENSIONS_BROWSER_CLIENT_H_
