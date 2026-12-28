// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_DEVTOOLS_DEVTOOLS_UI_BINDINGS_H_
#define CHROME_BROWSER_DEVTOOLS_DEVTOOLS_UI_BINDINGS_H_

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <variant>
#include <vector>

#include "base/containers/unique_ptr_adapters.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/values.h"
#include "chrome/browser/devtools/aida_client.h"
#include "chrome/browser/devtools/devtools_dispatch_http_request_params.h"
#include "chrome/browser/devtools/devtools_embedder_message_dispatcher.h"
#include "chrome/browser/devtools/devtools_file_helper.h"
#include "chrome/browser/devtools/devtools_file_storage.h"
#include "chrome/browser/devtools/devtools_file_system_indexer.h"
#include "chrome/browser/devtools/devtools_http_service_handler.h"
#include "chrome/browser/devtools/devtools_infobar_delegate.h"
#include "chrome/browser/devtools/devtools_settings.h"
#include "chrome/browser/devtools/devtools_targets_ui.h"
#include "chrome/browser/devtools/visual_logging.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_service_observer.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "content/public/browser/devtools_agent_host.h"
#include "content/public/browser/devtools_frontend_host.h"
#include "extensions/buildflags/buildflags.h"
#include "ui/gfx/geometry/size.h"
#include "ui/native_theme/native_theme.h"
#include "ui/native_theme/native_theme_observer.h"

#if !BUILDFLAG(IS_ANDROID)
// TODO(crbug.com/566012856, crbug.com/566012865): Enable DevToolsAndroidBridge
// on Android once device/ADB discovery is supported.
#include "chrome/browser/devtools/device/devtools_android_bridge.h"
#include "chrome/browser/themes/theme_service_observer.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_registry_observer.h"
#include "extensions/common/extension_id.h"
#endif

namespace content {
class NavigationHandle;
class WebContents;
}  // namespace content

namespace infobars {
class ContentInfoBarManager;
}

namespace network {
class SimpleURLLoader;
}

namespace permissions {
enum class PermissionAction;
}

namespace ui {
class DialogModel;
}

class DevToolsHttpServiceHandler;
class DevToolsHttpServiceRegistry;
class DevToolsUIBindingsDispatchHttpRequestTest;
class DevToolsUIBindingsLoadNetworkResourceTest;
class PortForwardingStatusSerializer;
class Profile;

// Base implementation of DevTools bindings around front-end.
class DevToolsUIBindings : public DevToolsEmbedderMessageDispatcher::Delegate,
                           public content::DevToolsAgentHostClient,
                           public TemplateURLServiceObserver,
                           public signin::IdentityManager::Observer,
                           public ui::NativeThemeObserver,
#if !BUILDFLAG(IS_ANDROID)
                           // TODO(crbug.com/566012856, crbug.com/566012865):
                           // Enable on Android once device/ADB discovery is
                           // supported.
                           public DevToolsAndroidBridge::DeviceCountListener,
                           public ThemeServiceObserver,
#endif
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
                           public extensions::ExtensionRegistryObserver,
#endif
                           public DevToolsFileHelper::Delegate {
  friend class DevToolsUIBindingsDispatchHttpRequestTest;
  friend class DevToolsUIBindingsDispatchHttpRequestStreamingTest;
  friend class DevToolsUIBindingsLoadNetworkResourceTest;
  friend class DevToolsUIBindingsNavigationTest;

 public:
  class Delegate {
   public:
    virtual ~Delegate() = default;
    virtual content::WebContents* GetInspectedWebContents() = 0;
    virtual void ActivateWindow() = 0;
    virtual void CloseWindow() = 0;
    virtual void Inspect(scoped_refptr<content::DevToolsAgentHost> host) = 0;
    virtual void SetInspectedPageBounds(const gfx::Rect& rect) = 0;
    virtual void InspectElementCompleted() = 0;
    virtual void SetIsDocked(bool is_docked) = 0;
    // `initiator_id` is the DevTools target id (or frame id) of the frame or
    // worker that `url` came from, if the frontend knows it.
    virtual void OpenInNewTab(
        const std::string& url,
        const std::optional<std::string>& initiator_id) = 0;
    virtual void OpenSearchResultsInNewTab(const std::string& query) = 0;
    virtual void SetWhitelistedShortcuts(const std::string& message) = 0;
    virtual void SetEyeDropperActive(bool active) = 0;
    virtual void OpenNodeFrontend() = 0;

    virtual void InspectedContentsClosing() = 0;
    virtual void OnLoadCompleted() = 0;
    virtual void ReadyForTest() = 0;
    virtual void ConnectionReady() = 0;
    virtual void SetOpenNewWindowForPopups(bool value) = 0;
    virtual infobars::ContentInfoBarManager* GetInfoBarManager() = 0;
    virtual void RenderProcessGone(bool crashed) = 0;
    virtual void ShowCertificateViewer(const std::string& cert_chain) = 0;

    virtual int GetDockStateForLogging() = 0;
    virtual int GetOpenedByForLogging() = 0;
    virtual int GetClosedByForLogging() = 0;
  };

  static DevToolsUIBindings* ForWebContents(content::WebContents* web_contents);

  static GURL SanitizeFrontendURL(const GURL& url);
  static bool IsValidFrontendURL(const GURL& url);
  static bool IsValidRemoteFrontendURL(const GURL& url);

  static base::DictValue GetHostConfigDictionary(Profile* profile);
  static void SetChromeFlagInternal(Profile* profile,
                                    const std::string& flag_name,
                                    bool value);

  explicit DevToolsUIBindings(content::WebContents* web_contents);

  DevToolsUIBindings(const DevToolsUIBindings&) = delete;
  DevToolsUIBindings& operator=(const DevToolsUIBindings&) = delete;

  ~DevToolsUIBindings() override;

  std::string GetTypeForMetrics() override;

  content::WebContents* web_contents() { return web_contents_; }
  Profile* profile() { return profile_; }
  content::DevToolsAgentHost* agent_host() { return agent_host_.get(); }
  bool IsTrustedLocalFrontend() const {
    return frontend_host_ != nullptr && is_local_frontend_;
  }

  // Takes ownership over the |delegate|.
  void SetDelegate(Delegate* delegate);
  void TransferDelegate(DevToolsUIBindings& other);
  void CallClientMethod(
      const std::string& object_name,
      const std::string& method_name,
      base::Value arg1 = {},
      base::Value arg2 = {},
      base::Value arg3 = {},
      base::OnceCallback<void(base::Value)> completion_callback =
          base::OnceCallback<void(base::Value)>());
  void AttachTo(const scoped_refptr<content::DevToolsAgentHost>& agent_host);
  void AttachViaBrowserTarget(
      const scoped_refptr<content::DevToolsAgentHost>& agent_host);
  void Detach();
  bool IsAttachedTo(content::DevToolsAgentHost* agent_host);

#if !BUILDFLAG(IS_ANDROID)
  // ThemeServiceObserver implementation
  void OnThemeChanged() override;
#endif

  void SetHttpServiceRegistryForTesting(
      std::unique_ptr<DevToolsHttpServiceRegistry> service_registry);
  const std::map<std::string, std::string>& GetExtensionsAPIForTesting() const {
    return extensions_api_;
  }
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  const std::set<extensions::ExtensionId>& GetDevToolsExtensionIdsForTesting()
      const {
    return devtools_extension_ids_;
  }
#endif
  void RegisterExtensionsAPIForTesting(const std::string& origin,
                                       const std::string& script) {
    RegisterExtensionsAPI(origin, script);
  }
  bool has_frontend_host_for_testing() const {
    return frontend_host_ != nullptr;
  }
  void ReadyToCommitNavigationForTesting(
      content::NavigationHandle* navigation_handle) {
    ReadyToCommitNavigation(navigation_handle);
  }

  void ShowDevToolsInfoBarForTesting(
      const std::u16string& message,
      DevToolsInfoBarDelegate::Callback callback) {
    ShowDevToolsInfoBar(message, std::move(callback));
  }
  static std::unique_ptr<ui::DialogModel>
  CreateDirectoryPermissionDialogForTesting(
      const std::string& directory_path,
      DevToolsInfoBarDelegate::Callback callback);

  static base::DictValue GetSyncInformationForProfile(Profile* profile);

 protected:
  virtual void CallClientMethodImpl(
      const std::string& object_name,
      const std::string& method_name,
      base::Value arg1,
      base::Value arg2,
      base::Value arg3,
      base::OnceCallback<void(base::Value)> completion_callback);

 private:
  using DevToolsUIBindingsList = std::vector<DevToolsUIBindings*>;

  void HandleMessageFromDevToolsFrontend(base::DictValue message);

  // content::DevToolsAgentHostClient implementation.
  void DispatchProtocolMessage(content::DevToolsAgentHost* agent_host,
                               base::span<const uint8_t> message) override;
  void AgentHostClosed(content::DevToolsAgentHost* agent_host) override;
  bool MayWriteLocalFiles() override;

  // DevToolsEmbedderMessageDispatcher::Delegate implementation.
  bool IsLocalFrontend() const override;
  void ActivateWindow() override;
  void CloseWindow() override;
  void LoadCompleted() override;
  void SetInspectedPageBounds(const gfx::Rect& rect) override;
  void InspectElementCompleted() override;
  void InspectedURLChanged(const std::string& url) override;
  void LoadNetworkResource(DispatchCallback callback,
                           const std::string& url,
                           const std::string& headers,
                           int stream_id) override;
  void SetIsDocked(DispatchCallback callback, bool is_docked) override;
  void OpenInNewTab(const std::string& url,
                    const std::optional<std::string>& initiator_id) override;
  void OpenSearchResultsInNewTab(const std::string& query) override;
  void ShowItemInFolder(const std::string& file_system_path) override;
  void SaveToFile(const std::string& url,
                  const std::string& content,
                  bool save_as,
                  bool is_base64) override;
  void AppendToFile(const std::string& url,
                    const std::string& content) override;
  void RequestFileSystems() override;
  void AddFileSystem(const std::string& type) override;
  void RemoveFileSystem(const std::string& file_system_path) override;
  void UpgradeDraggedFileSystemPermissions(
      const std::string& file_system_url) override;
  void ConnectAutomaticFileSystem(DispatchCallback callback,
                                  const std::string& file_system_path,
                                  const std::string& file_system_uuid,
                                  bool add_if_missing) final;
  void DisconnectAutomaticFileSystem(const std::string& file_system_path) final;
  void IndexPath(int index_request_id,
                 const std::string& file_system_path,
                 const std::string& excluded_folders) override;
  void StopIndexing(int index_request_id) override;
  void SearchInPath(int search_request_id,
                    const std::string& file_system_path,
                    const std::string& query) override;
  void SetWhitelistedShortcuts(const std::string& message) override;
  void SetEyeDropperActive(bool active) override;
  void ShowCertificateViewer(const std::string& cert_chain) override;
  void ZoomIn() override;
  void ZoomOut() override;
  void ResetZoom() override;
  void SetDevicesDiscoveryConfig(
      bool discover_usb_devices,
      bool port_forwarding_enabled,
      const std::string& port_forwarding_config,
      bool network_discovery_enabled,
      const std::string& network_discovery_config) override;
  void SetDevicesUpdatesEnabled(bool enabled) override;
  void OpenRemotePage(const std::string& browser_id,
                      const std::string& url) override;
  void OpenNodeFrontend() override;
  void DispatchProtocolMessageFromDevToolsFrontend(
      const std::string& message) override;
  void RecordCountHistogram(const std::string& name,
                            int sample,
                            int min,
                            int exclusive_max,
                            int buckets) override;
  void RecordEnumeratedHistogram(const std::string& name,
                                 int sample,
                                 int boundary_value) override;
  void RecordPerformanceHistogram(const std::string& name,
                                  double duration) override;
  void RecordPerformanceHistogramMedium(const std::string& name,
                                        double duration) override;
  void RecordUserMetricsAction(const std::string& name) override;
  void RecordImpression(const ImpressionEvent& event) override;
  void RecordResize(const ResizeEvent& event) override;
  void RecordClick(const ClickEvent& event) override;
  void RecordHover(const HoverEvent& event) override;
  void RecordDrag(const DragEvent& event) override;
  void RecordChange(const ChangeEvent& event) override;
  void RecordKeyDown(const KeyDownEvent& event) override;
  void RecordSettingAccess(const SettingAccessEvent& event) override;
  void RecordFunctionCall(const FunctionCallEvent& event) override;
  void RegisterPreference(const std::string& name,
                          const RegisterOptions& options) override;
  void RecordNewBadgeUsage(const std::string& feature_name) override;
  void GetPreferences(DispatchCallback callback) override;
  void GetPreference(DispatchCallback callback,
                     const std::string& name) override;
  void SetPreference(const std::string& name,
                     const std::string& value) override;
  void RemovePreference(const std::string& name) override;
  void ClearPreferences() override;
  void GetSyncInformation(DispatchCallback callback) override;
  void GetHostConfig(DispatchCallback callback) override;
  void Reattach(DispatchCallback callback) override;
  void ReadyForTest() override;
  void ConnectionReady() override;
  void SetOpenNewWindowForPopups(bool value) override;
  void RegisterExtensionsAPI(const std::string& origin,
                             const std::string& script) override;
  void ShowSurvey(DispatchCallback callback,
                  const std::string& trigger) override;
  void CanShowSurvey(DispatchCallback callback,
                     const std::string& trigger) override;
  bool EnsureAidaClientAvailable();
  void HandleAidaClientUnavailable(DispatchCallback callback);
  void DoAidaConversation(DispatchCallback callback,
                          const std::string& request,
                          int stream_id) override;
  void AidaCodeComplete(DispatchCallback callback,
                        const std::string& request) override;
  void RegisterAidaClientEvent(DispatchCallback callback,
                               const std::string& request) override;
  void SetChromeFlag(const std::string& flag_name, bool value) override;
  void RequestRestart() override;

  // Dispatches a generic HTTP request to a backend service.
  // This is a centralized entry point for DevTools frontend to make network
  // requests to a allow-listed set of backend services.
  //
  // Contract with the DevTools frontend:
  //
  // Parameters:
  // - `service`: A string identifier for the target service (e.g.,
  //   `aidaService`).
  // - `path`: The specific API path (e.g., `/v1/aida:codeComplete`).
  // - `method`: The HTTP method (e.g., `POST`).
  // - `body`: The optional request payload.
  // - `queryParams`: An optional dictionary of URL query parameters. Keys are
  //   strings, and values can be either a string or an array of strings.
  // - `headers`: An optional dictionary of HTTP request headers.
  //
  // Successful Response:
  // The callback will be invoked with a dictionary containing:
  // - `response` (string): The response body from the server.
  // - `statusCode` (int): The HTTP status code.
  //
  // Error Responses:
  // In case of an error, the callback is invoked with a dictionary
  // containing an `error` key. The value is a string describing the error.
  // Additional details may be provided.
  //
  // Possible error scenarios:
  // 1. Service not found: `{"error": "Service not found"}`
  // 2. Disallowed path, method, or header:
  //    `{"error": "Disallowed path, method, or header"}`
  // 3. Pre-request validation failed: `{"error": "Request validation
  // failed"}`
  // 4. Token fetch failure: `{"error": "Token fetch error", "detail":
  // "<error_details>"}`
  // 5. Network request failure (including non-2xx responses):
  //    `{"error": "Request failed", "detail": "<response_body>", "netError":
  //    net::OK, "netErrorName": "net::ERR_FAILED", "statusCode":
  //    <http_status>}`
  void DispatchHttpRequest(
      DispatchCallback callback,
      const DevToolsDispatchHttpRequestParams& params) override;

  void EnableRemoteDeviceCounter(bool enable);

  void SendMessageAck(int request_id,
                      const base::Value* arg1);
  void InnerAttach();

#if !BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/566012856, crbug.com/566012865): Enable on Android once
  // device/ADB discovery is supported.
  // DevToolsAndroidBridge::DeviceCountListener override:
  void DeviceCountChanged(int count) override;
#endif  // !BUILDFLAG(IS_ANDROID)

  // Forwards discovered devices to frontend.
  virtual void DevicesUpdated(const std::string& source,
                              const base::Value& targets);

  void ReadyToCommitNavigation(content::NavigationHandle* navigation_handle);
  void DocumentOnLoadCompletedInPrimaryMainFrame();
  void PrimaryPageChanged();
#if BUILDFLAG(IS_ANDROID)
  void OnColorProviderChanged();
#endif
  void FrontendLoaded();

  void DevicesDiscoveryConfigUpdated();
  void SendPortForwardingStatus(base::Value status);

  // DevToolsFileHelper::Delegate overrides.
  void FileSystemAdded(
      const std::string& error,
      const DevToolsFileHelper::FileSystem* file_system) override;
  void FileSystemRemoved(const std::string& file_system_path) override;
  void FilePathsChanged(const std::vector<std::string>& changed_paths,
                        const std::vector<std::string>& added_paths,
                        const std::vector<std::string>& removed_paths) override;

  // DevToolsFileHelper callbacks.
  void FileSavedAs(const std::string& url,
                   bool is_remote,
                   const std::string& file_system_path);
  void CanceledFileSaveAs(const std::string& url, bool is_remote);
  void AppendedTo(const std::string& url);
  void ConnectAutomaticFileSystemDone(DispatchCallback callback, bool success);
  void IndexingTotalWorkCalculated(int request_id,
                                   const std::string& file_system_path,
                                   int total_work);
  void IndexingWorked(int request_id,
                      const std::string& file_system_path,
                      int worked);
  void IndexingDone(int request_id, const std::string& file_system_path);
  void SearchCompleted(int request_id,
                       const std::string& file_system_path,
                       const std::vector<std::string>& file_paths);
  void HandleDirectoryPermissions(const std::string& directory_path,
                                  const std::u16string& message,
                                  DevToolsInfoBarDelegate::Callback callback);
  void ShowDevToolsInfoBar(const std::u16string& message,
                           DevToolsInfoBarDelegate::Callback callback);
  void ShowDirectoryPermissionDialog(
      const std::string& directory_path,
      DevToolsInfoBarDelegate::Callback callback);
  void OnPermissionDialogResult(DevToolsInfoBarDelegate::Callback callback,
                                permissions::PermissionAction result);
  void MaybeStartLogging();
  base::TimeDelta GetTimeSinceSessionStart();
  void HandleAidaRequestError(
      DispatchCallback callback,
      std::variant<network::ResourceRequest, std::string>
          resource_request_or_error);
  void OnAidaConversationRequest(
      DispatchCallback callback,
      int stream_id,
      const std::string& request,
      base::TimeDelta delay,
      std::variant<network::ResourceRequest, std::string>
          resource_request_or_error);
  void OnAidaConversationResponse(
      DispatchCallback callback,
      int stream_id,
      const std::string request,
      base::TimeDelta delay,
      std::variant<network::ResourceRequest, std::string>
          resource_request_or_error,
      const base::Value* response);
  void OnAidaRequest(const GURL& url,
                     const std::string& response_histogram_name,
                     DispatchCallback callback,
                     const std::string& request,
                     std::variant<network::ResourceRequest, std::string>
                         resource_request_or_error);
  void OnAidaResponse(
      const std::string& histogram_name,
      DispatchCallback callback,
      std::unique_ptr<network::SimpleURLLoader> simple_url_loader,
      base::TimeTicks start_time,
      std::optional<std::string> response_body);

  void OnHttpRequestPerformed(
      DispatchCallback callback,
      std::unique_ptr<DevToolsHttpServiceHandler::Result> result);

  // Pushes a hostConfigChanged notification to the frontend if the host config
  // has changed since the last sent value.
  void NotifyHostConfigChanged();

  // Extensions support.
  void UpdateIsPrivilegedInspectedTarget(
      content::DevToolsAgentHost* target = nullptr);
  bool IsInspectingPrivilegedTarget();
  void AddDevToolsExtensionsToClient();
  void UpdateOriginsForbiddenForExtensions();

  // TemplateURLServiceObserver:
  void OnTemplateURLServiceChanged() override;
  void OnTemplateURLServiceShuttingDown() override;

  // signin::IdentityManager::Observer:
  void OnPrimaryAccountChanged(
      const signin::PrimaryAccountChangeEvent& event_details) override;
  void OnExtendedAccountInfoUpdated(const AccountInfo& info) override;
  void OnExtendedAccountInfoRemoved(const AccountInfo& info) override;
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;

  // ui::NativeThemeObserver:
  void OnNativeThemeUpdated(ui::NativeTheme* observed_theme) override;

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // extensions::ExtensionRegistryObserver:
  void OnExtensionUnloaded(content::BrowserContext* browser_context,
                           const extensions::Extension* extension,
                           extensions::UnloadedExtensionReason reason) override;
  void OnShutdown(extensions::ExtensionRegistry* registry) override;
#endif

  static bool GetFeatureStateForDevTools(const base::Feature& feature,
                                         std::string enabled_by_flags,
                                         std::string disabled_by_flags);
  static bool HasUntrustedOpenerChain(content::WebContents* web_contents);
  static std::unique_ptr<ui::DialogModel> CreateDirectoryPermissionDialog(
      const std::string& directory_path,
      DevToolsInfoBarDelegate::Callback callback);

  static DevToolsUIBindingsList& GetDevToolsUIBindings();

  class FrontendWebContentsObserver;
  std::unique_ptr<FrontendWebContentsObserver> frontend_contents_observer_;

  raw_ptr<Profile> profile_;
  raw_ptr<content::WebContents> web_contents_;
  std::unique_ptr<Delegate> delegate_;
  scoped_refptr<content::DevToolsAgentHost> agent_host_;
  std::unique_ptr<content::DevToolsFrontendHost> frontend_host_;
  DevToolsFileStorage file_storage_;
  DevToolsFileHelper file_helper_;
  scoped_refptr<DevToolsFileSystemIndexer> file_system_indexer_;
  typedef std::map<
      int,
      scoped_refptr<DevToolsFileSystemIndexer::FileSystemIndexingJob> >
      IndexingJobsMap;
  IndexingJobsMap indexing_jobs_;

  bool devices_updates_enabled_;
  bool frontend_loaded_;
  std::unique_ptr<DevToolsTargetsUIHandler> remote_targets_handler_;
#if !BUILDFLAG(IS_ANDROID)
  // TODO(crbug.com/566012865): Enable on Android once remote device port
  // forwarding is supported.
  std::unique_ptr<PortForwardingStatusSerializer> port_status_serializer_;
#endif  // !BUILDFLAG(IS_ANDROID)
  PrefChangeRegistrar pref_change_registrar_;
  std::unique_ptr<DevToolsEmbedderMessageDispatcher>
      embedder_message_dispatcher_;
  GURL url_;

  class NetworkResourceLoader;
  std::set<std::unique_ptr<NetworkResourceLoader>, base::UniquePtrComparator>
      loaders_;

  using ExtensionsAPIs = std::map<std::string, std::string>;
  ExtensionsAPIs extensions_api_;
  std::string initial_target_id_;
  base::ScopedObservation<TemplateURLService, TemplateURLServiceObserver>
      template_url_service_observation_{this};
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  base::ScopedObservation<extensions::ExtensionRegistry,
                          extensions::ExtensionRegistryObserver>
      extension_registry_observation_{this};
  std::set<extensions::ExtensionId> devtools_extension_ids_;
#endif

  DevToolsSettings settings_;
  base::TimeTicks session_start_time_;

  std::unique_ptr<AidaClient> aida_client_;
  bool can_access_aida_ = false;

  std::unique_ptr<DevToolsHttpServiceRegistry> http_service_registry_;

  base::UnguessableToken session_id_for_logging_;
  bool is_local_frontend_ = false;
  bool is_privileged_inspected_target_ = false;
  bool has_previous_frontend_host_ = false;
  bool pending_remote_save_dialog_ = false;
  std::optional<int> last_sent_caret_blink_interval_ms_;
  std::optional<base::DictValue> last_sent_host_config_;
  PrefChangeRegistrar host_config_pref_change_registrar_;
  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  base::ScopedObservation<ui::NativeTheme, ui::NativeThemeObserver>
      native_theme_observation_{this};
  base::WeakPtrFactory<DevToolsUIBindings> weak_factory_{this};
};

#endif  // CHROME_BROWSER_DEVTOOLS_DEVTOOLS_UI_BINDINGS_H_
