// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/chrome_extensions_browser_client.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/callback.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/path_service.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "base/version.h"
#include "build/android_buildflags.h"
#include "build/build_config.h"
#include "build/chromeos_buildflags.h"
#include "chrome/browser/agents/agent_capabilities.h"
#include "chrome/browser/app_mode/app_mode_utils.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/download/download_crx_util.h"
#include "chrome/browser/download/download_prefs.h"
#include "chrome/browser/enterprise/isolated_mode/isolated_mode_settings_service_factory.h"
#include "chrome/browser/extensions/activity_log/activity_action_constants.h"
#include "chrome/browser/extensions/activity_log/activity_actions.h"
#include "chrome/browser/extensions/activity_log/activity_log.h"
#include "chrome/browser/extensions/api/chrome_extensions_api_client.h"
#include "chrome/browser/extensions/api/preference/autofill_settings_transformer.h"
#include "chrome/browser/extensions/api/preference/cookie_controls_mode_transformer.h"
#include "chrome/browser/extensions/api/preference/network_prediction_transformer.h"
#include "chrome/browser/extensions/api/preference/privacy_sandbox_transformer.h"
#include "chrome/browser/extensions/api/preference/protected_content_enabled_transformer.h"
#include "chrome/browser/extensions/api/proxy_override_rules/proxy_override_rules_transformer.h"
#include "chrome/browser/extensions/api/runtime/chrome_runtime_api_delegate.h"
#include "chrome/browser/extensions/blocklist_factory.h"
#include "chrome/browser/extensions/chrome_browser_context_lifetime_tracker.h"
#include "chrome/browser/extensions/chrome_component_extension_resource_manager.h"
#include "chrome/browser/extensions/chrome_content_browser_client_extensions_part.h"
#include "chrome/browser/extensions/chrome_extension_function_details.h"
#include "chrome/browser/extensions/chrome_extension_host_delegate.h"
#include "chrome/browser/extensions/chrome_extension_system_factory.h"
#include "chrome/browser/extensions/chrome_extension_web_contents_observer.h"
#include "chrome/browser/extensions/chrome_extensions_browser_api_provider.h"
#include "chrome/browser/extensions/chrome_extensions_browser_interface_binders.h"
#include "chrome/browser/extensions/chrome_kiosk_delegate.h"
#include "chrome/browser/extensions/chrome_process_manager_delegate.h"
#include "chrome/browser/extensions/chrome_url_request_util.h"
#include "chrome/browser/extensions/event_router_forwarder.h"
#include "chrome/browser/extensions/extension_action_runner.h"
#include "chrome/browser/extensions/extension_install_prompt.h"
#include "chrome/browser/extensions/extension_service.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/extension_util.h"
#include "chrome/browser/extensions/favicon/favicon_util.h"
#include "chrome/browser/extensions/forced_extensions/install_stage_tracker_factory.h"
#include "chrome/browser/extensions/install_tracker_factory.h"
#include "chrome/browser/extensions/install_verifier_factory.h"
#include "chrome/browser/extensions/pref_mapping.h"
#include "chrome/browser/extensions/profile_util.h"
#include "chrome/browser/extensions/service_worker_startup_deferral.h"
#include "chrome/browser/extensions/shared_module_service_factory.h"
#include "chrome/browser/extensions/tab_helper.h"
#include "chrome/browser/extensions/updater/chrome_update_client_config.h"
#include "chrome/browser/extensions/updater/extension_updater.h"
#include "chrome/browser/extensions/user_script_listener.h"
#include "chrome/browser/external_protocol/external_protocol_handler.h"
#include "chrome/browser/image_fetcher/image_decoder_impl.h"
#include "chrome/browser/media/webrtc/media_device_salt_service_factory.h"
#include "chrome/browser/net/system_network_context_manager.h"
#include "chrome/browser/policy/cloud/extension_install_policy_service.h"
#include "chrome/browser/policy/cloud/extension_install_policy_service_factory.h"
#include "chrome/browser/prefetch/pref_names.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "chrome/browser/safe_browsing/safe_browsing_service.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/task_manager/web_contents_tags.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "extensions/buildflags/buildflags.h"
#include "extensions/common/event_args.h"
#include "ui/base/page_transition_types.h"
#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#else
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#endif  // !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/simple_message_box.h"
#include "chrome/browser/ui/webui/chrome_web_ui_controller_factory.h"
#include "chrome/browser/usb/usb_chooser_context.h"
#include "chrome/browser/usb/usb_chooser_context_factory.h"
#include "chrome/common/channel_info.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/embedder_support/user_agent_utils.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/prefs/pref_service.h"
#include "components/privacy_sandbox/privacy_sandbox_prefs.h"
#include "components/proxy_config/proxy_config_pref_names.h"
#include "components/safe_browsing/core/browser/db/sb_protocol_config.h"
#include "components/search_engines/template_url_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/tabs/public/tab_interface.h"
#include "components/update_client/configurator.h"
#include "components/update_client/update_client.h"
#include "components/version_info/version_info.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/storage_partition_config.h"
#include "content/public/common/content_switches.h"
#include "extensions/browser/api/content_settings/content_settings_service.h"
#include "extensions/browser/api/core_extensions_browser_api_provider.h"
#include "extensions/browser/api/extensions_api_client.h"
#include "extensions/browser/api/proxy/proxy_pref_transformer.h"
#include "extensions/browser/component_extension_resource_manager.h"
#include "extensions/browser/crx_installer.h"
#include "extensions/browser/extension_management_client.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registrar.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/extensions_browser_interface_binders.h"
#include "extensions/browser/install_prompt_data.h"
#include "extensions/browser/permissions/active_tab_permission_granter.h"
#include "extensions/browser/permissions/site_permissions_helper.h"
#include "extensions/browser/pref_names.h"
#include "extensions/browser/process_manager_delegate.h"
#include "extensions/browser/safe_browsing_delegate.h"
#include "extensions/browser/scoped_extension_keep_alive.h"
#include "extensions/browser/screenshot_access.h"
#include "extensions/browser/unpacked_installer.h"
#include "extensions/browser/url_request_util.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/extension_urls.h"
#include "extensions/common/features/feature_channel.h"
#include "extensions/common/features/feature_developer_mode_only.h"
#include "extensions/common/manifest_handlers/chrome_url_overrides_handler.h"
#include "extensions/common/mojom/view_type.mojom-shared.h"
#include "extensions/common/permissions/permission_set.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/constants/ash_switches.h"
#include "chrome/browser/ash/login/demo_mode/demo_session.h"
#include "chrome/browser/ash/policy/dlp/dlp_content_manager.h"
#include "chrome/browser/extensions/extension_assets_manager_chromeos.h"
#include "chrome/browser/extensions/updater/chromeos_extension_cache_delegate.h"
#include "chrome/browser/extensions/updater/extension_cache_impl.h"
#include "chromeos/ash/components/demo_mode/utils/demo_session_utils.h"
#include "chromeos/components/mgs/managed_guest_session_utils.h"
#include "components/user_manager/user_manager.h"
#else
#include "extensions/browser/updater/null_extension_cache.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
#include "chrome/common/extensions/manifest_handlers/settings_overrides_handler.h"
#endif

#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
#include "chrome/browser/enterprise/connectors/reporting/extension_actor_tracker.h"
#include "extensions/browser/api/scripting/scripting_api.h"
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)

namespace extensions {

namespace {

constexpr std::string_view kCrxUrlPath = "/service/update2/crx";
constexpr std::string_view kJsonUrlPath = "/service/update2/json";

// If true, the extensions client will behave as though there is always a
// new chrome update.
bool g_did_chrome_update_for_testing = false;

ChromeExtensionsBrowserClient* g_chrome_extensions_browser_client = nullptr;

class ChromeScopedBrowserContextKeepAlive
    : public ScopedBrowserContextKeepAlive {
 public:
  explicit ChromeScopedBrowserContextKeepAlive(
      std::unique_ptr<ScopedProfileKeepAlive> profile_keep_alive)
      : profile_keep_alive_(std::move(profile_keep_alive)) {}
  ChromeScopedBrowserContextKeepAlive(
      const ChromeScopedBrowserContextKeepAlive&) = delete;
  ChromeScopedBrowserContextKeepAlive& operator=(
      const ChromeScopedBrowserContextKeepAlive&) = delete;
  ~ChromeScopedBrowserContextKeepAlive() override = default;

 private:
  std::unique_ptr<ScopedProfileKeepAlive> profile_keep_alive_;
};

std::unique_ptr<ScopedBrowserContextKeepAlive> CreateExtensionKeepAlive(
    content::BrowserContext* context,
    ProfileKeepAliveOrigin type) {
  auto profile_keep_alive = ScopedProfileKeepAlive::TryAcquire(
      Profile::FromBrowserContext(context), type);
  if (!profile_keep_alive) {
    return nullptr;
  }

  return std::make_unique<ChromeScopedBrowserContextKeepAlive>(
      std::move(profile_keep_alive));
}

bool ShouldLogExtensionAction(content::BrowserContext* browser_context,
                              const ExtensionId& extension_id,
                              Action::ActionType action_type,
                              const std::string& api_name) {
  // We only send these IPCs if activity logging is enabled, but due to race
  // conditions (e.g. logging gets disabled but the renderer sends the message
  // before it gets updated), we still need this check here.
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  return browser_context &&
         g_browser_process->profile_manager()->IsValidProfile(
             browser_context) &&
         ActivityLog::GetInstance(browser_context) &&
         ActivityLog::GetInstance(browser_context)
             ->ShouldLog(extension_id, action_type, api_name);
}

// Logs an action to the extension activity log for the specified profile.
void AddActionToExtensionActivityLog(content::BrowserContext* browser_context,
                                     scoped_refptr<Action> action) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  // If the action included a URL, check whether it is for an incognito profile.
  // The check is performed here so that it can safely be done from the UI
  // thread.
  if (action->page_url().is_valid() || !action->page_title().empty()) {
    action->set_page_incognito(browser_context->IsOffTheRecord());
  }
  // Unlike page_incognito, mark the actions of an Enterprise Isolated Mode
  // profile even if they have no URL or title.
  action->set_isolated_mode(Profile::FromBrowserContext(browser_context)
                                ->IsEnterpriseIsolatedModeProfile());
  ActivityLog::GetInstance(browser_context)->LogAction(action);
}

bool RegisterTransformers() {
  PrefMapping* pref_mapping = PrefMapping::GetInstance();
  pref_mapping->RegisterPrefTransformer(
      autofill::prefs::kAutofillTypesBlocked,
      std::make_unique<AutofillSettingsTransformer>());
  pref_mapping->RegisterPrefTransformer(
      prefs::kCookieControlsMode,
      std::make_unique<CookieControlsModeTransformer>());
  pref_mapping->RegisterPrefTransformer(
      proxy_config::prefs::kProxy, std::make_unique<ProxyPrefTransformer>());
#if BUILDFLAG(ENABLE_EXTENSIONS)
  pref_mapping->RegisterPrefTransformer(
      proxy_config::prefs::kProxyOverrideRules,
      std::make_unique<ProxyOverrideRulesTransformer>());
#endif  // ENABLE_EXTENSIONS
  pref_mapping->RegisterPrefTransformer(
      prefetch::prefs::kNetworkPredictionOptions,
      std::make_unique<NetworkPredictionTransformer>());
  pref_mapping->RegisterPrefTransformer(
      prefs::kProtectedContentDefault,
      std::make_unique<ProtectedContentEnabledTransformer>());
  pref_mapping->RegisterPrefTransformer(
      prefs::kPrivacySandboxM1TopicsEnabled,
      std::make_unique<PrivacySandboxTransformer>());
  pref_mapping->RegisterPrefTransformer(
      prefs::kPrivacySandboxM1FledgeEnabled,
      std::make_unique<PrivacySandboxTransformer>());
  pref_mapping->RegisterPrefTransformer(
      prefs::kPrivacySandboxM1AdMeasurementEnabled,
      std::make_unique<PrivacySandboxTransformer>());

  return true;
}

}  // namespace

ChromeExtensionsBrowserClient::ChromeExtensionsBrowserClient()
    : resource_manager_(
          std::make_unique<ChromeComponentExtensionResourceManager>()),
      api_client_(std::make_unique<ChromeExtensionsAPIClient>()),
      event_router_forwarder_(base::MakeRefCounted<EventRouterForwarder>()) {
  CHECK(!g_chrome_extensions_browser_client);
  g_chrome_extensions_browser_client = this;
  AddAPIProvider(std::make_unique<CoreExtensionsBrowserAPIProvider>());
  AddAPIProvider(std::make_unique<ChromeExtensionsBrowserAPIProvider>());
  // This ensures transformers are only registered once. This is required
  // because testing will create the singleton ChromeExtensionsBrowserClient
  // instance multiple times within the same process.
  static bool registered = RegisterTransformers();
  CHECK(registered);

  SetCurrentChannel(chrome::GetChannel());
}

ChromeExtensionsBrowserClient::~ChromeExtensionsBrowserClient() {
  CHECK_EQ(g_chrome_extensions_browser_client, this);
  g_chrome_extensions_browser_client = nullptr;
}

// static
ChromeExtensionsBrowserClient* ChromeExtensionsBrowserClient::Get() {
  return g_chrome_extensions_browser_client;
}

bool ChromeExtensionsBrowserClient::IsShuttingDown() {
  return g_browser_process->IsShuttingDown();
}

bool ChromeExtensionsBrowserClient::AreExtensionsDisabled(
    const base::CommandLine& command_line,
    content::BrowserContext* context) {
  return util::AreExtensionsDisabled(command_line, context);
}

bool ChromeExtensionsBrowserClient::IsValidContext(void* context) {
  CHECK(context, base::NotFatalUntil::M161);
  if (!g_browser_process) {
    LOG(ERROR) << "Unexpected null g_browser_process";
    NOTREACHED() << "Unexpected null g_browser_process";
  }
  return g_browser_process->profile_manager() &&
         g_browser_process->profile_manager()->IsValidProfile(context);
}

bool ChromeExtensionsBrowserClient::IsSameContext(
    content::BrowserContext* first,
    content::BrowserContext* second) {
  Profile* first_profile = Profile::FromBrowserContext(first);
  Profile* second_profile = Profile::FromBrowserContext(second);
  return first_profile->IsSameOrParent(second_profile);
}

bool ChromeExtensionsBrowserClient::HasOffTheRecordContext(
    content::BrowserContext* context) {
  return static_cast<Profile*>(context)->HasPrimaryOTRProfile();
}

content::BrowserContext* ChromeExtensionsBrowserClient::GetOffTheRecordContext(
    content::BrowserContext* context) {
  return static_cast<Profile*>(context)->GetPrimaryOTRProfile(
      /*create_if_needed=*/true);
}

content::BrowserContext* ChromeExtensionsBrowserClient::GetOriginalContext(
    content::BrowserContext* context) {
  CHECK(context, base::NotFatalUntil::M161);
  return static_cast<Profile*>(context)->GetOriginalProfile();
}

content::BrowserContext*
ChromeExtensionsBrowserClient::GetContextRedirectedToOriginal(
    content::BrowserContext* context) {
  return ProfileSelections::Builder()
      .WithRegular(ProfileSelection::kRedirectedToOriginal)
      .WithGuest(ProfileSelection::kRedirectedToOriginal)
      // TODO(crbug.com/41488885): Check if this service is needed for Ash
      // Internals.
      .WithAshInternals(ProfileSelection::kRedirectedToOriginal)
      .Build()
      .ApplyProfileSelection(Profile::FromBrowserContext(context));
}

content::BrowserContext* ChromeExtensionsBrowserClient::
    GetContextRedirectedToOriginalWithoutAshInternals(
        content::BrowserContext* context) {
  return ProfileSelections::Builder()
      .WithRegular(ProfileSelection::kRedirectedToOriginal)
      .WithGuest(ProfileSelection::kRedirectedToOriginal)
      .Build()
      .ApplyProfileSelection(Profile::FromBrowserContext(context));
}

content::BrowserContext* ChromeExtensionsBrowserClient::GetContextOwnInstance(
    content::BrowserContext* context) {
  return ProfileSelections::Builder()
      .WithRegular(ProfileSelection::kOwnInstance)
      .WithGuest(ProfileSelection::kOwnInstance)
      // TODO(crbug.com/41488885): Check if this service is needed for Ash
      // Internals.
      .WithAshInternals(ProfileSelection::kOwnInstance)
      .Build()
      .ApplyProfileSelection(Profile::FromBrowserContext(context));
}

content::BrowserContext*
ChromeExtensionsBrowserClient::GetContextForOriginalOnly(
    content::BrowserContext* context) {
  return ProfileSelections::Builder()
      .WithGuest(ProfileSelection::kOriginalOnly)
      // TODO(crbug.com/41488885): Check if this service is needed for Ash
      // Internals.
      .WithAshInternals(ProfileSelection::kOriginalOnly)
      .Build()
      .ApplyProfileSelection(Profile::FromBrowserContext(context));
}

bool ChromeExtensionsBrowserClient::AreExtensionsDisabledForContext(
    content::BrowserContext* context) {
  return ChromeContentBrowserClientExtensionsPart::
      AreExtensionsDisabledForProfile(Profile::FromBrowserContext(context));
}

#if BUILDFLAG(IS_CHROMEOS)
bool ChromeExtensionsBrowserClient::IsActiveContext(
    content::BrowserContext* browser_context) const {
  // Since we are creating one instance per profile / user, we should be fine
  // comparing against the active user. That said - if we ever change that,
  // this code will need to be changed.
  return static_cast<Profile*>(browser_context)
      ->IsSameOrParent(ProfileManager::GetActiveUserProfile());
}
#endif

bool ChromeExtensionsBrowserClient::IsGuestSession(
    content::BrowserContext* context) const {
  return static_cast<Profile*>(context)->IsGuestSession();
}

bool ChromeExtensionsBrowserClient::IsolatedModeReplacesIncognito(
    content::BrowserContext* context) const {
  return enterprise_isolated_mode::IsolatedModeReplacesIncognito(
      Profile::FromBrowserContext(context));
}

bool ChromeExtensionsBrowserClient::IsExtensionIncognitoEnabled(
    const ExtensionId& extension_id,
    content::BrowserContext* context) const {
  return IsGuestSession(context) ||
         util::IsIncognitoEnabled(extension_id, context);
}

bool ChromeExtensionsBrowserClient::IsExtensionIncognitoEnabled(
    const Extension* extension,
    content::BrowserContext* context) const {
  return IsGuestSession(context) ||
         util::IsIncognitoEnabled(extension, context);
}

bool ChromeExtensionsBrowserClient::CanExtensionCrossIncognito(
    const Extension* extension,
    content::BrowserContext* context) const {
  return IsGuestSession(context) || util::CanCrossIncognito(extension, context);
}

BrowserContextLifetimeTracker*
ChromeExtensionsBrowserClient::GetBrowserContextLifetimeTracker() {
  return ChromeBrowserContextLifetimeTracker::GetInstance();
}

base::FilePath ChromeExtensionsBrowserClient::GetBundleResourcePath(
    const network::ResourceRequest& request,
    const base::FilePath& extension_resources_path,
    int* resource_id) const {
  return chrome_url_request_util::GetBundleResourcePath(
      request, extension_resources_path, resource_id);
}

void ChromeExtensionsBrowserClient::LoadResourceFromResourceBundle(
    const network::ResourceRequest& request,
    mojo::PendingReceiver<network::mojom::URLLoader> loader,
    const base::FilePath& resource_relative_path,
    int resource_id,
    scoped_refptr<net::HttpResponseHeaders> headers,
    mojo::PendingRemote<network::mojom::URLLoaderClient> client,
    content::BrowserContext* browser_context) {
  chrome_url_request_util::LoadResourceFromResourceBundle(
      request, std::move(loader), resource_relative_path, resource_id,
      std::move(headers), std::move(client), browser_context);
}

bool ChromeExtensionsBrowserClient::AllowCrossRendererResourceLoad(
    const network::ResourceRequest& request,
    network::mojom::RequestDestination destination,
    ui::PageTransition page_transition,
    content::ChildProcessId child_id,
    bool is_incognito,
    const Extension* extension,
    const ExtensionSet& extensions,
    const ProcessMap& process_map,
    const GURL& upstream_url) {
  bool allowed = false;
  if (chrome_url_request_util::AllowCrossRendererResourceLoad(
          request, destination, page_transition, child_id, is_incognito,
          extension, extensions, process_map, upstream_url, &allowed)) {
    return allowed;
  }

  // Couldn't determine if resource is allowed. Block the load.
  return false;
}

void ChromeExtensionsBrowserClient::GetEarlyExtensionPrefsObservers(
    content::BrowserContext* context,
    std::vector<EarlyExtensionPrefsObserver*>* observers) const {
  observers->push_back(ContentSettingsService::Get(context));
}

std::unique_ptr<ExtensionHostDelegate>
ChromeExtensionsBrowserClient::CreateExtensionHostDelegate() {
  return std::make_unique<ChromeExtensionHostDelegate>();
}

bool ChromeExtensionsBrowserClient::DidVersionUpdate(
    content::BrowserContext* context) {
  Profile* profile = static_cast<Profile*>(context);

  // Unit tests may not provide prefs; assume everything is up to date.
  ExtensionPrefs* extension_prefs = ExtensionPrefs::Get(profile);
  if (!extension_prefs) {
    return false;
  }

  if (g_did_chrome_update_for_testing) {
    return true;
  }

  // If we're inside a browser test, then assume prefs are all up to date.
  if (base::CommandLine::ForCurrentProcess()->HasSwitch(
          ::switches::kTestType)) {
    return false;
  }

  PrefService* pref_service = extension_prefs->pref_service();
  base::Version last_version;
  if (pref_service->HasPrefPath(pref_names::kLastChromeVersion)) {
    std::string last_version_str =
        pref_service->GetString(pref_names::kLastChromeVersion);
    last_version = base::Version(last_version_str);
  }

  std::string current_version_str(version_info::GetVersionNumber());
  const base::Version& current_version = version_info::GetVersion();
  pref_service->SetString(pref_names::kLastChromeVersion, current_version_str);

  // If there was no version string in prefs, assume we're out of date.
  if (!last_version.IsValid()) {
    return true;
  }
  // If the current version string is invalid, assume we didn't update.
  if (!current_version.IsValid()) {
    return false;
  }

  return last_version < current_version;
}

void ChromeExtensionsBrowserClient::PermitExternalProtocolHandler() {
  ExternalProtocolHandler::PermitLaunchUrl();
}

bool ChromeExtensionsBrowserClient::IsInDemoMode() {
#if BUILDFLAG(IS_CHROMEOS)
  return ash::demo_mode::IsDeviceInDemoMode();
#else
  return false;
#endif
}

bool ChromeExtensionsBrowserClient::IsScreensaverInDemoMode(
    const std::string& app_id) {
#if BUILDFLAG(IS_CHROMEOS)
  return app_id == ash::DemoSession::GetScreensaverAppId() && IsInDemoMode();
#else
  return false;
#endif
}

bool ChromeExtensionsBrowserClient::IsRunningInForcedAppMode() {
  return ::IsRunningInForcedAppMode();
}

bool ChromeExtensionsBrowserClient::IsAppModeForcedForApp(
    const ExtensionId& extension_id) {
  return IsRunningInForcedAppModeForApp(extension_id);
}

bool ChromeExtensionsBrowserClient::IsLoggedInAsPublicAccount() {
#if BUILDFLAG(IS_CHROMEOS)
  return chromeos::IsManagedGuestSession();
#else
  return false;
#endif
}

ExtensionSystemProvider*
ChromeExtensionsBrowserClient::GetExtensionSystemFactory() {
  return ChromeExtensionSystemFactory::GetInstance();
}

void ChromeExtensionsBrowserClient::RegisterBrowserInterfaceBindersForFrame(
    mojo::BinderMapWithContext<content::RenderFrameHost*>* binder_map,
    content::RenderFrameHost* render_frame_host,
    const Extension* extension) const {
  PopulateExtensionFrameBinders(binder_map, render_frame_host, extension);
  PopulateChromeFrameBindersForExtension(binder_map, render_frame_host,
                                         extension);
}

std::unique_ptr<RuntimeAPIDelegate>
ChromeExtensionsBrowserClient::CreateRuntimeAPIDelegate(
    content::BrowserContext* context) const {
  return std::make_unique<ChromeRuntimeAPIDelegate>(context);
}

const ComponentExtensionResourceManager*
ChromeExtensionsBrowserClient::GetComponentExtensionResourceManager() {
  return resource_manager_.get();
}

void ChromeExtensionsBrowserClient::BroadcastEventToRenderers(
    events::HistogramValue histogram_value,
    const std::string& event_name,
    scoped_refptr<const EventArgs> args,
    bool dispatch_to_off_the_record_profiles) {
  event_router_forwarder_->BroadcastEventToRenderers(
      histogram_value, event_name, std::move(args),
      dispatch_to_off_the_record_profiles);
}

ExtensionCache* ChromeExtensionsBrowserClient::GetExtensionCache() {
  if (!extension_cache_.get()) {
#if BUILDFLAG(IS_CHROMEOS)
    extension_cache_ = std::make_unique<ExtensionCacheImpl>(
        std::make_unique<ChromeOSExtensionCacheDelegate>());
#else
    extension_cache_ = std::make_unique<NullExtensionCache>();
#endif
  }
  return extension_cache_.get();
}

bool ChromeExtensionsBrowserClient::IsBackgroundUpdateAllowed() {
  return !base::CommandLine::ForCurrentProcess()->HasSwitch(
      ::switches::kDisableBackgroundNetworking);
}

bool ChromeExtensionsBrowserClient::IsMinBrowserVersionSupported(
    const std::string& min_version) {
  const base::Version& browser_version = version_info::GetVersion();
  base::Version browser_min_version(min_version);
  return !browser_version.IsValid() || !browser_min_version.IsValid() ||
         browser_min_version.CompareTo(browser_version) <= 0;
}

void ChromeExtensionsBrowserClient::CreateExtensionWebContentsObserver(
    content::WebContents* web_contents) {
  ChromeExtensionWebContentsObserver::CreateForWebContents(web_contents);
}

ExtensionWebContentsObserver*
ChromeExtensionsBrowserClient::GetExtensionWebContentsObserver(
    content::WebContents* web_contents) {
  return ChromeExtensionWebContentsObserver::FromWebContents(web_contents);
}

void ChromeExtensionsBrowserClient::ClearBackForwardCache() {
  ExtensionTabUtil::ClearBackForwardCache();

  if (on_clear_back_forward_cache_for_test_) {
    std::move(on_clear_back_forward_cache_for_test_).Run();
  }
}

void ChromeExtensionsBrowserClient::AttachExtensionTaskManagerTag(
    content::WebContents* web_contents,
    mojom::ViewType view_type) {
  switch (view_type) {
    case mojom::ViewType::kAppWindow:
    case mojom::ViewType::kComponent:
    case mojom::ViewType::kExtensionBackgroundPage:
    case mojom::ViewType::kExtensionPopup:
    case mojom::ViewType::kOffscreenDocument:
    case mojom::ViewType::kExtensionSidePanel:
      // These are the only types that are tracked by the ExtensionTag.
      task_manager::WebContentsTags::CreateForExtension(web_contents,
                                                        view_type);
      return;

    case mojom::ViewType::kBackgroundContents:
    case mojom::ViewType::kExtensionGuest:
    case mojom::ViewType::kTabContents:
    case mojom::ViewType::kDeveloperTools:
      // Those types are tracked by other tags:
      // BACKGROUND_CONTENTS --> task_manager::BackgroundContentsTag.
      // GUEST --> ChromeGuestViewManagerDelegate.
      // PANEL --> task_manager::PanelTag.
      // TAB_CONTENTS --> task_manager::TabContentsTag.
      // DEVELOPER_TOOLS --> task_manager::DevToolsTag.
      // These tags are created and attached to the web_contents in other
      // locations, and they must be ignored here.
      return;

    case mojom::ViewType::kInvalid:
      NOTREACHED();
  }
}

scoped_refptr<update_client::UpdateClient>
ChromeExtensionsBrowserClient::CreateUpdateClient(
    scoped_refptr<update_client::Configurator> configurator) {
  return update_client::UpdateClientFactory(configurator);
}

scoped_refptr<update_client::Configurator>
ChromeExtensionsBrowserClient::CreateUpdateClientConfigurator(
    content::BrowserContext* context) {
  std::optional<GURL> override_url;
  GURL update_url = extension_urls::GetWebstoreUpdateUrl();
  if (update_url != extension_urls::GetDefaultWebstoreUpdateUrl()) {
    if (update_url.GetPath() == kCrxUrlPath) {
      override_url = update_url.GetWithEmptyPath().Resolve(kJsonUrlPath);
    } else {
      override_url = update_url;
    }
  }
  return ChromeUpdateClientConfig::Create(context, override_url);
}

std::unique_ptr<ScopedBrowserContextKeepAlive>
ChromeExtensionsBrowserClient::CreateUpdaterKeepAlive(
    content::BrowserContext* context) {
  return CreateExtensionKeepAlive(context,
                                  ProfileKeepAliveOrigin::kExtensionUpdater);
}

std::unique_ptr<ScopedBrowserContextKeepAlive>
ChromeExtensionsBrowserClient::CreateCrxInstallerKeepAlive(
    content::BrowserContext* context) {
  return CreateExtensionKeepAlive(context,
                                  ProfileKeepAliveOrigin::kCrxInstaller);
}

bool ChromeExtensionsBrowserClient::IsActivityLoggingEnabled(
    content::BrowserContext* context) {
  ActivityLog* activity_log = ActivityLog::GetInstance(context);
  return activity_log && activity_log->is_active();
}

bool ChromeExtensionsBrowserClient::IsTelemetryLoggingEnabled(
    content::BrowserContext* context) {
  ActivityLog* activity_log = ActivityLog::GetInstance(context);
  return activity_log &&
         activity_log->IsTelemetryLoggingActiveForContext(context);
}

void ChromeExtensionsBrowserClient::GetTabAndWindowIdForWebContents(
    content::WebContents* web_contents,
    int* tab_id,
    int* window_id) {
  sessions::SessionTabHelper* session_tab_helper =
      sessions::SessionTabHelper::FromWebContents(web_contents);
  if (session_tab_helper) {
    *tab_id = session_tab_helper->session_id().id();
    *window_id = session_tab_helper->window_id().id();
  } else {
    *tab_id = -1;
    *window_id = -1;
  }
}

KioskDelegate* ChromeExtensionsBrowserClient::GetKioskDelegate() {
  if (!kiosk_delegate_) {
    kiosk_delegate_ = std::make_unique<ChromeKioskDelegate>();
  }
  return kiosk_delegate_.get();
}

SafeBrowsingDelegate* ChromeExtensionsBrowserClient::GetSafeBrowsingDelegate() {
  return safe_browsing_delegate_.get();
}

std::string ChromeExtensionsBrowserClient::GetApplicationLocale() {
  return g_browser_process->GetApplicationLocale();
}

bool ChromeExtensionsBrowserClient::IsExtensionEnabled(
    const ExtensionId& extension_id,
    content::BrowserContext* context) const {
  return ExtensionRegistrar::Get(context)->IsExtensionEnabled(extension_id);
}

bool ChromeExtensionsBrowserClient::IsWebUIAllowedToMakeNetworkRequests(
    const url::Origin& origin) {
  return ChromeWebUIControllerFactory::IsWebUIAllowedToMakeNetworkRequests(
      origin);
}

network::mojom::NetworkContext*
ChromeExtensionsBrowserClient::GetSystemNetworkContext() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M161);
  return g_browser_process->system_network_context_manager()->GetContext();
}

UserScriptListener* ChromeExtensionsBrowserClient::GetUserScriptListener() {
  return user_script_listener_.get();
}

void ChromeExtensionsBrowserClient::SignalContentScriptsLoaded(
    content::BrowserContext* context) {
  user_script_listener_->OnScriptsLoaded(context);
}

bool ChromeExtensionsBrowserClient::ShouldSchemeBypassNavigationChecks(
    const std::string& scheme) const {
  if (scheme == chrome::kChromeSearchScheme) {
    return true;
  }

  return ExtensionsBrowserClient::ShouldSchemeBypassNavigationChecks(scheme);
}

bool ChromeExtensionsBrowserClient::IsDefaultSearchEngineRedirect(
    content::BrowserContext* context,
    const ExtensionId& extension_id,
    const GURL& request_url,
    const GURL& redirect_url) const {
  // Exempt internal extension pages, blank pages, and browser internal URLs.
  if (redirect_url.SchemeIs(extensions::kExtensionScheme) ||
      redirect_url.IsAboutBlank() ||
      redirect_url.SchemeIs(content::kChromeUIScheme)) {
    return false;
  }
  // Exempt trusted extensions.
  const Extension* extension =
      ExtensionRegistry::Get(context)->enabled_extensions().GetByID(
          extension_id);
  if (extension && (Manifest::IsComponentLocation(extension->location()) ||
                    Manifest::IsPolicyLocation(extension->location()))) {
    return false;
  }

  Profile* profile = Profile::FromBrowserContext(context);
  CHECK(profile);

  TemplateURLService* service =
      TemplateURLServiceFactory::GetForProfile(profile);
  if (!service) {
    return false;
  }
  return service->IsSearchResultsPageFromDefaultSearchProvider(request_url) &&
         !service->IsSearchResultsPageFromDefaultSearchProvider(redirect_url);
}

base::FilePath ChromeExtensionsBrowserClient::GetSaveFilePath(
    content::BrowserContext* context) {
  DownloadPrefs* download_prefs = DownloadPrefs::FromBrowserContext(context);
  return download_prefs->SaveFilePath();
}

void ChromeExtensionsBrowserClient::SetLastSaveFilePath(
    content::BrowserContext* context,
    const base::FilePath& path) {
  DownloadPrefs* download_prefs = DownloadPrefs::FromBrowserContext(context);
  download_prefs->SetSaveFilePath(path);
}

bool ChromeExtensionsBrowserClient::HasIsolatedStorage(
    const ExtensionId& extension_id,
    content::BrowserContext* context) {
  return util::HasIsolatedStorage(extension_id, context);
}

base::expected<void, extensions::ScreenshotAccessError>
ChromeExtensionsBrowserClient::IsScreenshotRestricted(
    content::WebContents* web_contents) const {
  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  if (profile->GetPrefs()->GetBoolean(
          policy::policy_prefs::kDisableScreenshots)) {
    return base::unexpected(
        extensions::ScreenshotAccessError::kDisabledByPreferences);
  }
#if BUILDFLAG(IS_CHROMEOS)
  if (policy::DlpContentManager::Get()->IsScreenshotApiRestricted(
          web_contents)) {
    return base::unexpected(extensions::ScreenshotAccessError::kDisabledByDlp);
  }
#endif
  return base::ok();
}

bool ChromeExtensionsBrowserClient::IsValidTabId(
    content::BrowserContext* context,
    int tab_id,
    bool include_incognito,
    content::WebContents** web_contents) const {
  return ExtensionTabUtil::GetTabById(tab_id, context, include_incognito,
                                      web_contents);
}

ScriptExecutor* ChromeExtensionsBrowserClient::GetScriptExecutorForTab(
    content::WebContents& web_contents) {
  TabHelper* tab_helper = TabHelper::FromWebContents(&web_contents);
  return tab_helper ? tab_helper->script_executor() : nullptr;
}

void ChromeExtensionsBrowserClient::OnWillExecuteScript(
    content::WebContents* web_contents,
    const ExtensionId& extension_id) {
#if BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
  // The injected script can navigate the tab. No-op unless enterprise
  // extension actor attribution is enabled.
  enterprise_connectors::ExtensionActorTracker::SetActiveActor(
      web_contents, extension_id,
      ScriptingExecuteScriptFunction::static_function_name());
#endif  // BUILDFLAG(ENTERPRISE_CLOUD_CONTENT_ANALYSIS)
}

bool ChromeExtensionsBrowserClient::IsUsbDeviceAllowedByPolicy(
    content::BrowserContext* context,
    const ExtensionId& extension_id,
    int vendor_id,
    int product_id) const {
  url::Origin origin = Extension::CreateOriginFromExtensionId(extension_id);

  UsbChooserContext* usb_chooser_context =
      UsbChooserContextFactory::GetForProfile(static_cast<Profile*>(context));
  // This will never be null as even incognito mode has its own instance.
  CHECK(usb_chooser_context, base::NotFatalUntil::M161);

  // Check against WebUsbAllowDevicesForUrls.
  return usb_chooser_context->usb_policy_allowed_devices().IsDeviceAllowed(
      origin, {vendor_id, product_id});
}

bool ChromeExtensionsBrowserClient::IsApiAllowedForExtension(
    content::BrowserContext* context,
    const Extension& extension,
    std::string_view api_name) const {
  return agents::IsApiAllowedForExtension(context, extension, api_name);
}

void ChromeExtensionsBrowserClient::GetFavicon(
    content::BrowserContext* browser_context,
    const Extension* extension,
    const GURL& url,
    base::CancelableTaskTracker* tracker,
    base::OnceCallback<void(scoped_refptr<base::RefCountedMemory> bitmap_data)>
        callback) const {
  favicon_util::GetFaviconForExtensionRequest(browser_context, extension, url,
                                              tracker, std::move(callback));
}

std::vector<content::BrowserContext*>
ChromeExtensionsBrowserClient::GetRelatedContextsForExtension(
    content::BrowserContext* browser_context,
    const Extension& extension) const {
  return util::GetAllRelatedProfiles(
      Profile::FromBrowserContext(browser_context), extension);
}

void ChromeExtensionsBrowserClient::AddAdditionalAllowedHosts(
    const PermissionSet& desired_permissions,
    PermissionSet* granted_permissions) const {
  auto get_new_host_patterns = [](const URLPatternSet& desired_patterns,
                                  const URLPatternSet& granted_patterns) {
    URLPatternSet new_patterns = granted_patterns.Clone();
    for (const URLPattern& pattern : desired_patterns) {
      // The chrome://favicon permission is special. It is requested by
      // extensions to access stored favicons, but is not a traditional
      // host permission. Since it cannot be reasonably runtime-granted
      // while the user is on the site (i.e., the user never visits
      // chrome://favicon/), we auto-grant it and treat it like an API
      // permission.
      bool is_chrome_favicon = pattern.scheme() == content::kChromeUIScheme &&
                               pattern.host() == chrome::kChromeUIFaviconHost;
      if (is_chrome_favicon) {
        new_patterns.AddPattern(pattern);
      }
    }
    return new_patterns;
  };

  URLPatternSet new_explicit_hosts =
      get_new_host_patterns(desired_permissions.explicit_hosts(),
                            granted_permissions->explicit_hosts());
  URLPatternSet new_scriptable_hosts =
      get_new_host_patterns(desired_permissions.scriptable_hosts(),
                            granted_permissions->scriptable_hosts());
  granted_permissions->SetExplicitHosts(std::move(new_explicit_hosts));
  granted_permissions->SetScriptableHosts(std::move(new_scriptable_hosts));
}

void ChromeExtensionsBrowserClient::AddAPIActionToActivityLog(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id,
    const std::string& call_name,
    base::ListValue args,
    const std::string& extra) {
  AddAPIActionOrEventToActivityLog(browser_context, extension_id,
                                   Action::ACTION_API_CALL, call_name,
                                   std::move(args), extra);
}

void ChromeExtensionsBrowserClient::AddEventToActivityLog(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id,
    const std::string& call_name,
    base::ListValue args,
    const std::string& extra) {
  AddAPIActionOrEventToActivityLog(browser_context, extension_id,
                                   Action::ACTION_API_EVENT, call_name,
                                   std::move(args), extra);
}

void ChromeExtensionsBrowserClient::AddDOMActionToActivityLog(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id,
    const std::string& call_name,
    base::ListValue args,
    const GURL& url,
    const std::u16string& url_title,
    int call_type) {
  if (!ShouldLogExtensionAction(browser_context, extension_id,
                                Action::ACTION_DOM_ACCESS, call_name)) {
    return;
  }

  auto action = base::MakeRefCounted<Action>(
      extension_id, base::Time::Now(), Action::ACTION_DOM_ACCESS, call_name);
  action->set_args(std::move(args));
  action->set_page_url(url);
  action->set_page_title(base::UTF16ToUTF8(url_title));
  action->mutable_other().Set(activity_log_constants::kActionDomVerb,
                              call_type);
  AddActionToExtensionActivityLog(browser_context, action);
}

void ChromeExtensionsBrowserClient::AddAPIActionOrEventToActivityLog(
    content::BrowserContext* browser_context,
    const ExtensionId& extension_id,
    Action::ActionType action_type,
    const std::string& call_name,
    base::ListValue args,
    const std::string& extra) {
  if (!ShouldLogExtensionAction(browser_context, extension_id, action_type,
                                call_name)) {
    return;
  }

  auto action = base::MakeRefCounted<Action>(extension_id, base::Time::Now(),
                                             action_type, call_name);
  action->set_args(std::move(args));
  if (!extra.empty()) {
    action->mutable_other().Set(activity_log_constants::kActionExtra, extra);
  }
  AddActionToExtensionActivityLog(browser_context, action);
}

media_device_salt::MediaDeviceSaltService*
ChromeExtensionsBrowserClient::GetMediaDeviceSaltService(
    content::BrowserContext* context) {
  return MediaDeviceSaltServiceFactory::GetInstance()->GetForBrowserContext(
      context);
}

bool ChromeExtensionsBrowserClient::HasControlledFrameCapability(
    content::BrowserContext* context,
    const GURL& url) {
  // This checks for the controlled frame content setting that is generated from
  // controlled frame admin policies (check
  // components/policy/resources/templates/policy_definitions/ContentSettings).
  return HostContentSettingsMapFactory::GetForProfile(context)
             ->GetContentSetting(url, /*secondary_url=*/GURL(),
                                 content_settings::mojom::ContentSettingsType::
                                     CONTROLLED_FRAME) == CONTENT_SETTING_ALLOW;
}

void ChromeExtensionsBrowserClient::CheckManagementPolicy(
    content::BrowserContext* context) {
  ExtensionSystem::Get(context)->extension_service()->CheckManagementPolicy();
}

scoped_refptr<safe_browsing::SafeBrowsingDatabaseManager>
ChromeExtensionsBrowserClient::GetSafeBrowsingDatabaseManager() const {
#if BUILDFLAG(SAFE_BROWSING_DB_LOCAL)
  return g_browser_process && g_browser_process->safe_browsing_service()
             ? g_browser_process->safe_browsing_service()->database_manager()
             : nullptr;
#else
  return nullptr;
#endif
}

std::optional<safe_browsing::SBProtocolConfig>
ChromeExtensionsBrowserClient::GetSBProtocolConfig() const {
#if BUILDFLAG(SAFE_BROWSING_AVAILABLE)
  return g_browser_process && g_browser_process->safe_browsing_service()
             ? std::optional(g_browser_process->safe_browsing_service()
                                 ->GetSBProtocolConfig())
             : std::nullopt;
#else
  return std::nullopt;
#endif
}

void ChromeExtensionsBrowserClient::OnActiveTabPermissionGranted(
    const Extension* extension,
    content::WebContents* web_contents) const {
  ExtensionActionRunner::GetForWebContents(web_contents)
      ->OnActiveTabPermissionGranted(extension);
}

ExtensionManagementClient*
ChromeExtensionsBrowserClient::GetExtensionManagementClient(
    content::BrowserContext* context) {
  return ExtensionManagementFactory::GetForBrowserContext(context);
}

void ChromeExtensionsBrowserClient::RunBlockActionsIfNeeded(
    const Extension* extension,
    content::WebContents* web_contents,
    SitePermissionsHelper* permission_helper,
    bool* reload_required) {
  ExtensionActionRunner* action_runner =
      ExtensionActionRunner::GetForWebContents(web_contents);
  if (!action_runner) {
    return;
  }

  // Run blocked actions when granting user site permissions.
  int blocked_actions = action_runner->GetBlockedActions(extension->id());
  if (permission_helper->PageNeedsRefreshToRun(blocked_actions)) {
    *reload_required = true;
  } else if (blocked_actions != BLOCKED_ACTION_NONE) {
    action_runner->RunBlockedActions(extension);
  }
}

void ChromeExtensionsBrowserClient::ShowReloadBubbleForAllExtensions(
    const std::vector<const Extension*>& extensions,
    content::WebContents* web_contents) {
  if (!web_contents) {
    return;
  }

  url::Origin origin =
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin();
  if (origin.opaque()) {
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(web_contents->GetBrowserContext());
  if (!profile) {
    return;
  }

  const bool is_tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents) != nullptr;

  // For the initiating WebContents (which may be a side panel WebContents not
  // in any TabStripModel) and open tabs on the same origin: clear activeTab
  // permissions and mark the WebContents as requiring a reload. When the
  // action was triggered from a non-tab WebContents (such as a side panel),
  // only pop up the reload bubble immediately for the initiating
  // `web_contents` so that a visible tab on the same origin does not show a
  // competing reload bubble and steal focus.
  auto process_web_contents = [&](content::WebContents* contents) {
    if (!contents) {
      return;
    }
    if (!contents->GetPrimaryMainFrame()
             ->GetLastCommittedOrigin()
             .IsSameOriginWith(origin)) {
      return;
    }

    if (auto* granter = ActiveTabPermissionGranter::FromWebContents(contents)) {
      for (const auto* extension : extensions) {
        granter->ClearActiveExtensionAndNotify(extension->id());
      }
    }
    if (auto* tab_helper = TabHelper::FromWebContents(contents)) {
      const bool show_bubble_if_visible = is_tab || contents == web_contents;
      tab_helper->SetReloadRequired(extensions, show_bubble_if_visible);
    }
  };

  process_web_contents(web_contents);

#if !BUILDFLAG(IS_ANDROID)
  if (auto* collection = ProfileBrowserCollection::GetForProfile(profile)) {
    collection->ForEach([&](BrowserWindowInterface* bwi) {
      if (auto* model = bwi->GetTabStripModel()) {
        for (int i = 0; i < model->count(); ++i) {
          content::WebContents* tab_contents = model->GetWebContentsAt(i);
          if (tab_contents != web_contents) {
            process_web_contents(tab_contents);
          }
        }
      }
      return true;
    });
  }
#else
  TabModelList::ForEach(profile, [&](TabModel* model) {
    for (int i = 0; i < model->GetTabCount(); ++i) {
      content::WebContents* tab_contents = model->GetWebContentsAt(i);
      if (tab_contents != web_contents) {
        process_web_contents(tab_contents);
      }
    }
    return true;
  });
#endif  // !BUILDFLAG(IS_ANDROID)
}

bool ChromeExtensionsBrowserClient::HasBeenBlocked(
    const Extension& extension,
    content::WebContents* web_contents) const {
  ExtensionActionRunner* action_runner =
      ExtensionActionRunner::GetForWebContents(web_contents);
  return action_runner && action_runner->WantsToRun(&extension);
}

void ChromeExtensionsBrowserClient::ShowWarningMessageBox(
    const std::u16string& title,
    const std::u16string& message) {
  // TODO(crbug.com/425390966): Find a way to make this dialog asynchronous
  // so that we don't block the main thread.
  //
  // This dialog is synchronous to prevent a race condition during startup.
  //
  // In the asynchronous case, the sequence of events is:
  // 1. A startup task to load an extension fails, and an asynchronous call
  //    is made to show this parentless dialog.
  // 2. The dialog's widget initializes, registering an accessibility observer
  //    with `AXPlatform`. The async call then returns immediately, marking
  //    the startup task as complete.
  // 3. Because the startup task is finished and no windows are open, the
  //    browser process begins its shutdown sequence.
  // 4. During shutdown, `AXPlatform` is destroyed before the dialog is. Its
  //    destructor's `CHECK` for no remaining observers fails because the
  //    dialog's observer is still registered, causing a crash.
  //
  // By using a synchronous dialog, we block the startup task from completing
  // until the user dismisses the alert, ensuring steps 3 and 4 cannot
  // happen until after the dialog and its observers are gone.
  chrome::ShowWarningMessageBoxSync(gfx::NativeWindow(), title, message);
}

void ChromeExtensionsBrowserClient::
    RecordCommandLineMetricsOnUnpackedInstallation(
        content::BrowserContext* context,
        const Extension* extension) const {
  if (!extension->is_extension() ||
      extension->location() != mojom::ManifestLocation::kCommandLine) {
    return;
  }

  ExtensionRegistry* extension_registry = ExtensionRegistry::Get(context);
  if (!extension_registry->GetInstalledExtension(extension->id())) {
    return;
  }

  // Manifest settings override metrics.
  base::UmaHistogramCounts100("Extensions.CommandLineInstalled", 1);

  bool new_tab_page_set =
      URLOverrides::GetChromeURLOverrides(extension).count("newtab");
  bool default_search_engine_set = false;
  // SettingsOverrides are only available on Windows and macOS.
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC)
  const SettingsOverrides* settings = SettingsOverrides::Get(extension);
  default_search_engine_set = settings && settings->search_engine &&
                              settings->search_engine->is_default;
#endif

  if (new_tab_page_set && default_search_engine_set) {
    base::UmaHistogramEnumeration(
        "Extensions.CommandLineManifestSettingsOverride",
        kSearchEngineAndNewTabPage);
  } else if (new_tab_page_set) {
    base::UmaHistogramEnumeration(
        "Extensions.CommandLineManifestSettingsOverride", kNewTabPage);
  } else if (default_search_engine_set) {
    base::UmaHistogramEnumeration(
        "Extensions.CommandLineManifestSettingsOverride", kSearchEngine);
  } else {
    base::UmaHistogramEnumeration(
        "Extensions.CommandLineManifestSettingsOverride", kNoOverride);
  }
}

// static
void ChromeExtensionsBrowserClient::set_did_chrome_update_for_testing(
    bool did_update) {
  g_did_chrome_update_for_testing = did_update;
}

ExtensionAssetsManager* ChromeExtensionsBrowserClient::GetAssetsManager() {
#if BUILDFLAG(IS_CHROMEOS)
  if (!assets_manager_) {
    assets_manager_ = std::make_unique<ExtensionAssetsManagerChromeOS>();
  }
  return assets_manager_.get();
#else
  // If not Chrome OS, use trivial implementation that doesn't share anything.
  return ExtensionsBrowserClient::GetAssetsManager();
#endif  // BUILDFLAG(IS_CHROMEOS)
}

Blocklist* ChromeExtensionsBrowserClient::GetBlocklist(
    content::BrowserContext* context) {
  return BlocklistFactory::GetForBrowserContext(context);
}

InstallStageTracker* ChromeExtensionsBrowserClient::GetInstallStageTracker(
    content::BrowserContext* context) {
  return InstallStageTrackerFactory::GetForBrowserContext(context);
}

InstallTracker* ChromeExtensionsBrowserClient::GetInstallTracker(
    content::BrowserContext* context) {
  return InstallTrackerFactory::GetForBrowserContext(context);
}

InstallVerifier* ChromeExtensionsBrowserClient::GetInstallVerifier(
    content::BrowserContext* context) {
  return InstallVerifierFactory::GetForBrowserContext(context);
}

SharedModuleService* ChromeExtensionsBrowserClient::GetSharedModuleService(
    content::BrowserContext* context) {
  return SharedModuleServiceFactory::GetForBrowserContext(context);
}

void ChromeExtensionsBrowserClient::UpdateCheckIfEnabled(
    content::BrowserContext* context) {
  auto* extension_updater = ExtensionUpdater::Get(context);
  if (extension_updater->enabled()) {
    extension_updater->CheckSoon();
  }
}

base::FilePath ChromeExtensionsBrowserClient::GetUserDataDir() {
  base::FilePath user_data_dir;
  base::PathService::Get(chrome::DIR_USER_DATA, &user_data_dir);
  return user_data_dir;
}

scoped_refptr<CrxInstaller>
ChromeExtensionsBrowserClient::CreateCrxInstallerFromDownloadItem(
    content::BrowserContext* context,
    const download::DownloadItem& download) {
  return download_crx_util::CreateCrxInstaller(
      Profile::FromBrowserContext(context), download);
}

std::unique_ptr<image_fetcher::ImageDecoder>
ChromeExtensionsBrowserClient::CreateImageDecoder() {
  return std::make_unique<ImageDecoderImpl>();
}

bool ChromeExtensionsBrowserClient::CanUseNonComponentExtensions(
    content::BrowserContext* context) {
  return profile_util::ProfileCanUseNonComponentExtensions(
      Profile::FromBrowserContext(context));
}

void ChromeExtensionsBrowserClient::CanInstallExtensionByPolicy(
    content::BrowserContext* context,
    const ExtensionId& extension_id,
    const base::Version& extension_version,
    base::OnceCallback<void(bool, std::u16string)> callback) {
  policy::ExtensionInstallPolicyService* extension_install_policy_service =
      policy::ExtensionInstallPolicyServiceFactory::GetForBrowserContext(
          Profile::FromBrowserContext(context));
  if (extension_install_policy_service) {
    extension_install_policy_service->CanInstallExtension(
        {extension_id, extension_version.GetString()}, std::move(callback));
  } else {
    std::move(callback).Run(/*can_install=*/true, std::u16string());
  }
}

std::unique_ptr<ExtensionInstallPromptClient>
ChromeExtensionsBrowserClient::CreateInstallPrompt(
    content::WebContents* web_contents,
    std::unique_ptr<InstallPromptData> prompt) {
  return std::make_unique<ExtensionInstallPrompt>(web_contents,
                                                  std::move(prompt));
}

std::unique_ptr<ExtensionInstallPromptClient>
ChromeExtensionsBrowserClient::CreateInstallPromptForNativeWindow(
    gfx::NativeWindow native_window,
    content::BrowserContext& browser_context,
    std::unique_ptr<InstallPromptData> prompt) {
  return std::make_unique<ExtensionInstallPrompt>(
      Profile::FromBrowserContext(&browser_context), native_window,
      std::move(prompt));
}

gfx::NativeWindow ChromeExtensionsBrowserClient::GetNativeWindowForFunction(
    ExtensionFunction& function) {
  return ChromeExtensionFunctionDetails(&function).GetNativeWindowForUI();
}

bool ChromeExtensionsBrowserClient::IsLazyKeyedServiceInstantiationEnabled()
    const {
  return base::FeatureList::IsEnabled(
             features::kLazyKeyedServiceInstantiation) &&
         features::kLazyKeyedServiceInstantiationExtensionsApi.Get();
}

bool ChromeExtensionsBrowserClient::
    IsLazySocketAndUsbKeyedServiceInstantiationEnabled() const {
  return base::FeatureList::IsEnabled(
             features::kLazyKeyedServiceInstantiation) &&
         features::kLazyKeyedServiceInstantiationExtensionsSocketsAndUsb.Get();
}

bool ChromeExtensionsBrowserClient::
    IsLazyChromeOSResourceKeyedServiceInstantiationEnabled() const {
#if BUILDFLAG(IS_CHROMEOS)
  return base::FeatureList::IsEnabled(
             features::kLazyKeyedServiceInstantiation) &&
         features::kLazyKeyedServiceInstantiationExtensionsChromeOSResources
             .Get();
#else
  return false;
#endif
}

bool ChromeExtensionsBrowserClient::IsDeferringServiceWorkerStartup() const {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  return service_worker_startup_deferral_ &&
         service_worker_startup_deferral_->is_deferring();
}

base::CallbackListSubscription
ChromeExtensionsBrowserClient::RegisterOnServiceWorkerStartupDeferralComplete(
    base::OnceClosure callback) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  CHECK(IsDeferringServiceWorkerStartup());
  return service_worker_startup_deferral_->RegisterCallback(
      std::move(callback));
}

void ChromeExtensionsBrowserClient::ArmServiceWorkerStartupDeferral(
    base::TimeDelta timeout) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!can_arm_service_worker_startup_deferral_ ||
      !base::FeatureList::IsEnabled(
          extensions_features::kDeferExtensionServiceWorkerStartup)) {
    return;
  }
  can_arm_service_worker_startup_deferral_ = false;
  if (!timeout.is_positive()) {
    return;
  }
  service_worker_startup_deferral_ =
      std::make_unique<ServiceWorkerStartupDeferral>(timeout);
}

void ChromeExtensionsBrowserClient::
    MonitorFirstWebContentsPaintForStartupDeferral(
        content::WebContents* web_contents) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI);
  if (!service_worker_startup_deferral_) {
    return;
  }
  service_worker_startup_deferral_->MonitorWebContents(web_contents);
}

void ChromeExtensionsBrowserClient::SetAPIClientForTest(
    std::unique_ptr<ExtensionsAPIClient> client) {
  api_client_ = std::move(client);
}

void ChromeExtensionsBrowserClient::TearDownServiceWorkerStartupDeferral() {
  can_arm_service_worker_startup_deferral_ = false;
  service_worker_startup_deferral_.reset();
}

}  // namespace extensions
