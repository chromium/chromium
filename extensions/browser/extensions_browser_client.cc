// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/extensions_browser_client.h"

#include <memory>
#include <optional>

#include "base/base_paths.h"
#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/notreached.h"
#include "base/path_service.h"
#include "base/values.h"
#include "components/safe_browsing/core/browser/db/sb_protocol_config.h"
#include "components/update_client/configurator.h"
#include "components/update_client/update_client.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/storage_partition_config.h"
#include "extensions/browser/extension_api_frame_id_map.h"
#include "extensions/browser/extension_assets_manager.h"
#include "extensions/browser/extension_error.h"
#include "extensions/browser/extensions_browser_api_provider.h"
#include "extensions/browser/install_prompt_data.h"
#include "extensions/browser/scoped_extension_keep_alive.h"
#include "extensions/browser/screenshot_access.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/permissions/permission_set.h"
#include "url/gurl.h"

namespace extensions {

namespace {

ExtensionsBrowserClient* g_extension_browser_client = nullptr;

}  // namespace

ExtensionsBrowserClient::ExtensionsBrowserClient() = default;
ExtensionsBrowserClient::~ExtensionsBrowserClient() = default;

ExtensionsBrowserClient* ExtensionsBrowserClient::Get() {
  return g_extension_browser_client;
}

void ExtensionsBrowserClient::Set(ExtensionsBrowserClient* client) {
  g_extension_browser_client = client;
}

void ExtensionsBrowserClient::RegisterExtensionFunctions(
    ExtensionFunctionRegistry* registry) {
  for (const auto& provider : providers_) {
    provider->RegisterExtensionFunctions(registry);
  }
}

void ExtensionsBrowserClient::AddAPIProvider(
    std::unique_ptr<ExtensionsBrowserAPIProvider> provider) {
  providers_.push_back(std::move(provider));
}

void ExtensionsBrowserClient::StartTearDown() {}

bool ExtensionsBrowserClient::IsolatedModeReplacesIncognito(
    content::BrowserContext* context) const {
  return false;
}

scoped_refptr<update_client::UpdateClient>
ExtensionsBrowserClient::CreateUpdateClient(
    scoped_refptr<update_client::Configurator> configurator) {
  return scoped_refptr<update_client::UpdateClient>(nullptr);
}

scoped_refptr<update_client::Configurator>
ExtensionsBrowserClient::CreateUpdateClientConfigurator(
    content::BrowserContext* context) {
  return scoped_refptr<update_client::Configurator>(nullptr);
}

std::unique_ptr<ScopedBrowserContextKeepAlive>
ExtensionsBrowserClient::CreateUpdaterKeepAlive(
    content::BrowserContext* context) {
  return nullptr;
}

std::unique_ptr<ScopedBrowserContextKeepAlive>
ExtensionsBrowserClient::CreateCrxInstallerKeepAlive(
    content::BrowserContext* context) {
  return nullptr;
}

void ExtensionsBrowserClient::ReportError(
    content::BrowserContext* context,
    std::unique_ptr<ExtensionError> error) {
  LOG(ERROR) << error->GetDebugString();
}

bool ExtensionsBrowserClient::IsActivityLoggingEnabled(
    content::BrowserContext* context) {
  return false;
}

bool ExtensionsBrowserClient::IsTelemetryLoggingEnabled(
    content::BrowserContext* context) {
  return false;
}

void ExtensionsBrowserClient::GetTabAndWindowIdForWebContents(
    content::WebContents* web_contents,
    int* tab_id,
    int* window_id) {
  *tab_id = -1;
  *window_id = -1;
}

bool ExtensionsBrowserClient::IsExtensionEnabled(
    const ExtensionId& extension_id,
    content::BrowserContext* context) const {
  return false;
}

bool ExtensionsBrowserClient::IsWebUIAllowedToMakeNetworkRequests(
    const url::Origin& origin) {
  return false;
}

network::mojom::NetworkContext*
ExtensionsBrowserClient::GetSystemNetworkContext() {
  return nullptr;
}

UserScriptListener* ExtensionsBrowserClient::GetUserScriptListener() {
  return nullptr;
}

void ExtensionsBrowserClient::SignalContentScriptsLoaded(
    content::BrowserContext* context) {}

bool ExtensionsBrowserClient::ShouldSchemeBypassNavigationChecks(
    const std::string& scheme) const {
  return false;
}

bool ExtensionsBrowserClient::IsDefaultSearchEngineRedirect(
    content::BrowserContext* context,
    const ExtensionId& extension_id,
    const GURL& request_url,
    const GURL& redirect_url) const {
  return false;
}

base::FilePath ExtensionsBrowserClient::GetSaveFilePath(
    content::BrowserContext* context) {
  return base::FilePath();
}

void ExtensionsBrowserClient::SetLastSaveFilePath(
    content::BrowserContext* context,
    const base::FilePath& path) {}

bool ExtensionsBrowserClient::HasIsolatedStorage(
    const ExtensionId& extension_id,
    content::BrowserContext* context) {
  return false;
}

base::expected<void, ScreenshotAccessError>
ExtensionsBrowserClient::IsScreenshotRestricted(
    content::WebContents* web_contents) const {
  return base::ok();
}

bool ExtensionsBrowserClient::IsValidTabId(
    content::BrowserContext* browser_context,
    int tab_id,
    bool include_incognito,
    content::WebContents** web_contents) const {
  return false;
}

ScriptExecutor* ExtensionsBrowserClient::GetScriptExecutorForTab(
    content::WebContents& web_contents) {
  return nullptr;
}

void ExtensionsBrowserClient::OnWillExecuteScript(
    content::WebContents* web_contents,
    const ExtensionId& extension_id) {}

bool ExtensionsBrowserClient::IsUsbDeviceAllowedByPolicy(
    content::BrowserContext* context,
    const ExtensionId& extension_id,
    int vendor_id,
    int product_id) const {
  return false;
}

bool ExtensionsBrowserClient::IsApiAllowedForExtension(
    content::BrowserContext* context,
    const Extension& extension,
    std::string_view api_name) const {
  return true;
}

void ExtensionsBrowserClient::GetFavicon(
    content::BrowserContext* browser_context,
    const Extension* extension,
    const GURL& url,
    base::CancelableTaskTracker* tracker,
    base::OnceCallback<void(scoped_refptr<base::RefCountedMemory> bitmap_data)>
        callback) const {}

std::vector<content::BrowserContext*>
ExtensionsBrowserClient::GetRelatedContextsForExtension(
    content::BrowserContext* browser_context,
    const Extension& extension) const {
  return {browser_context};
}

void ExtensionsBrowserClient::AddAdditionalAllowedHosts(
    const PermissionSet& desired_permissions,
    PermissionSet* granted_permissions) const {}

void ExtensionsBrowserClient::AddAPIActionToActivityLog(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id,
    const std::string& call_name,
    base::ListValue args,
    const std::string& extra) {}

void ExtensionsBrowserClient::AddEventToActivityLog(
    content::BrowserContext* context,
    const ExtensionId& extension_id,
    const std::string& call_name,
    base::ListValue args,
    const std::string& extra) {}

void ExtensionsBrowserClient::AddDOMActionToActivityLog(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id,
    const std::string& call_name,
    base::ListValue args,
    const GURL& url,
    const std::u16string& url_title,
    int call_type) {}

void ExtensionsBrowserClient::GetWebViewStoragePartitionConfig(
    content::BrowserContext* browser_context,
    content::SiteInstance* owner_site_instance,
    const std::string& partition_name,
    bool in_memory,
    base::OnceCallback<void(std::optional<content::StoragePartitionConfig>)>
        callback) {
  auto partition_config = content::StoragePartitionConfig::Create(
      browser_context, owner_site_instance->GetSecurityPrincipal().GetHost(),
      partition_name, in_memory);

  if (owner_site_instance->GetSecurityPrincipal().SchemeIs(
          extensions::kExtensionScheme)) {
    const auto& owner_config =
        owner_site_instance->GetSecurityPrincipal().GetStoragePartitionConfig();
#if DCHECK_IS_ON()
    if (browser_context->IsOffTheRecord()) {
      DCHECK(owner_config.in_memory());
    }
#endif
    if (!owner_config.is_default()) {
      partition_config.set_fallback_to_partition_domain_for_blob_urls(
          owner_config.in_memory()
              ? content::StoragePartitionConfig::FallbackMode::
                    kFallbackPartitionInMemory
              : content::StoragePartitionConfig::FallbackMode::
                    kFallbackPartitionOnDisk);
      DCHECK_EQ(owner_config,
                partition_config.GetFallbackForBlobUrls().value());
    }
  }
  std::move(callback).Run(partition_config);
}

media_device_salt::MediaDeviceSaltService*
ExtensionsBrowserClient::GetMediaDeviceSaltService(
    content::BrowserContext* context) {
  return nullptr;
}

bool ExtensionsBrowserClient::HasControlledFrameCapability(
    content::BrowserContext* context,
    const GURL& url) {
  return false;
}

custom_handlers::ProtocolHandlerRegistry*
ExtensionsBrowserClient::GetProtocolHandlerRegistry(
    content::BrowserContext* context) {
  return nullptr;
}

void ExtensionsBrowserClient::CheckManagementPolicy(
    content::BrowserContext* context) {}

scoped_refptr<safe_browsing::SafeBrowsingDatabaseManager>
ExtensionsBrowserClient::GetSafeBrowsingDatabaseManager() const {
  return nullptr;
}

std::optional<safe_browsing::SBProtocolConfig>
ExtensionsBrowserClient::GetSBProtocolConfig() const {
  return std::nullopt;
}

void ExtensionsBrowserClient::OnActiveTabPermissionGranted(
    const Extension* extension,
    content::WebContents* web_contents) const {}

ExtensionManagementClient*
ExtensionsBrowserClient::GetExtensionManagementClient(
    content::BrowserContext* context) {
  return nullptr;
}

void ExtensionsBrowserClient::RunBlockActionsIfNeeded(
    const Extension* extension,
    content::WebContents* web_contents,
    SitePermissionsHelper* permission_helper,
    bool* reload_required) {}

void ExtensionsBrowserClient::ShowReloadBubbleForAllExtensions(
    const std::vector<const Extension*>& extensions,
    content::WebContents* web_contents) {}

bool ExtensionsBrowserClient::HasBeenBlocked(
    const Extension& extension,
    content::WebContents* web_contents) const {
  return false;
}

void ExtensionsBrowserClient::ShowWarningMessageBox(
    const std::u16string& title,
    const std::u16string& message) {}

void ExtensionsBrowserClient::RecordCommandLineMetricsOnUnpackedInstallation(
    content::BrowserContext* context,
    const Extension* extension) const {}

ExtensionAssetsManager* ExtensionsBrowserClient::GetAssetsManager() {
  if (!assets_manager_) {
    assets_manager_ = ExtensionAssetsManager::CreateDefaultInstance();
  }
  return assets_manager_.get();
}

Blocklist* ExtensionsBrowserClient::GetBlocklist(
    content::BrowserContext* context) {
  return nullptr;
}

InstallStageTracker* ExtensionsBrowserClient::GetInstallStageTracker(
    content::BrowserContext* context) {
  return nullptr;
}

InstallTracker* ExtensionsBrowserClient::GetInstallTracker(
    content::BrowserContext* context) {
  return nullptr;
}

InstallVerifier* ExtensionsBrowserClient::GetInstallVerifier(
    content::BrowserContext* context) {
  return nullptr;
}

SharedModuleService* ExtensionsBrowserClient::GetSharedModuleService(
    content::BrowserContext* context) {
  return nullptr;
}

scoped_refptr<CrxInstaller>
ExtensionsBrowserClient::CreateCrxInstallerFromDownloadItem(
    content::BrowserContext* context,
    const download::DownloadItem& download) {
  return nullptr;
}

void ExtensionsBrowserClient::UpdateCheckIfEnabled(
    content::BrowserContext* context) {}

base::FilePath ExtensionsBrowserClient::GetUserDataDir() {
  base::FilePath temp_dir;
  base::PathService::Get(base::DIR_TEMP, &temp_dir);
  return temp_dir;
}

std::unique_ptr<image_fetcher::ImageDecoder>
ExtensionsBrowserClient::CreateImageDecoder() {
  return nullptr;
}

bool ExtensionsBrowserClient::CanUseNonComponentExtensions(
    content::BrowserContext* context) {
  return true;
}

void ExtensionsBrowserClient::CanInstallExtensionByPolicy(
    content::BrowserContext* context,
    const ExtensionId& extension_id,
    const base::Version& extension_version,
    base::OnceCallback<void(bool, std::u16string)> callback) {
  std::move(callback).Run(/*can_install=*/true, std::u16string());
}

std::unique_ptr<ExtensionInstallPromptClient>
ExtensionsBrowserClient::CreateInstallPrompt(
    content::WebContents* web_contents,
    std::unique_ptr<InstallPromptData> prompt) {
  return nullptr;
}

std::unique_ptr<ExtensionInstallPromptClient>
ExtensionsBrowserClient::CreateInstallPromptForNativeWindow(
    gfx::NativeWindow native_window,
    content::BrowserContext& browser_context,
    std::unique_ptr<InstallPromptData> prompt) {
  return nullptr;
}

gfx::NativeWindow ExtensionsBrowserClient::GetNativeWindowForFunction(
    ExtensionFunction& function) {
  return gfx::NativeWindow();
}

bool ExtensionsBrowserClient::IsLazyKeyedServiceInstantiationEnabled() const {
  return false;
}

bool ExtensionsBrowserClient::
    IsLazySocketAndUsbKeyedServiceInstantiationEnabled() const {
  return false;
}

bool ExtensionsBrowserClient::
    IsLazyChromeOSResourceKeyedServiceInstantiationEnabled() const {
  return false;
}

bool ExtensionsBrowserClient::IsDeferringServiceWorkerStartup() const {
  return false;
}

base::CallbackListSubscription
ExtensionsBrowserClient::RegisterOnServiceWorkerStartupDeferralComplete(
    base::OnceClosure callback) {
  // Embedders returning true from `IsDeferringServiceWorkerStartup()` must
  // override this method.
  NOTREACHED();
}

}  // namespace extensions
