// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "extensions/browser/renderer_startup_helper.h"

#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "base/check_is_test.h"
#include "base/debug/crash_logging.h"
#include "base/debug/dump_without_crashing.h"
#include "base/feature_list.h"
#include "base/files/file.h"
#include "base/files/file_util.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/task/thread_pool.h"
#include "base/unguessable_token.h"
#include "base/values.h"
#include "components/guest_view/buildflags/buildflags.h"
#include "components/keyed_service/content/browser_context_dependency_manager.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "extensions/browser/agent_page_data.h"
#include "extensions/browser/bad_message.h"
#include "extensions/browser/browser_process_context_data.h"
#include "extensions/browser/extension_function_dispatcher.h"
#include "extensions/browser/extension_mojo_binder_registry.h"
#include "extensions/browser/extension_mojo_binder_registry_factory.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/extensions_browser_client.h"
#include "extensions/browser/l10n_file_util.h"
#include "extensions/browser/network_permissions_updater.h"
#include "extensions/browser/process_map.h"
#include "extensions/browser/script_injection_tracker.h"
#include "extensions/browser/service_worker/service_worker_task_queue.h"
#include "extensions/browser/user_script_manager.h"
#include "extensions/browser/user_script_world_configuration_manager.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension_api.h"
#include "extensions/common/extension_features.h"
#include "extensions/common/extension_id.h"
#include "extensions/common/extension_l10n_util.h"
#include "extensions/common/extension_resource.h"
#include "extensions/common/extension_set.h"
#include "extensions/common/extensions_client.h"
#include "extensions/common/features/feature_channel.h"
#include "extensions/common/features/feature_developer_mode_only.h"
#include "extensions/common/features/feature_session_type.h"
#include "extensions/common/file_util.h"
#include "extensions/common/manifest_handlers/background_info.h"
#include "extensions/common/manifest_handlers/default_locale_handler.h"
#include "extensions/common/manifest_handlers/incognito_info.h"
#include "extensions/common/manifest_handlers/shared_module_info.h"
#include "extensions/common/manifest_handlers/web_accessible_resources_info.h"
#include "extensions/common/message_bundle.h"
#include "extensions/common/mojom/context_type.mojom.h"
#include "extensions/common/mojom/renderer.mojom.h"
#include "extensions/common/permissions/permissions_data.h"
#include "ipc/ipc_channel_proxy.h"
#include "net/base/mime_util.h"
#include "ui/base/webui/web_ui_util.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_GUEST_VIEW)
#include "extensions/browser/guest_view/web_view/web_view_guest.h"
#include "extensions/browser/guest_view/web_view/web_view_renderer_state.h"
#endif

namespace extensions {

namespace {

constexpr char kUnauthorizedActivityLog[] =
    "Renderer cannot log activity for an unauthorized extension ID.";

// RendererHost is process-scoped, so accept identities associated with any
// extension frame, worker, content script, or user script in the sender
// process.
bool IsRendererAssociatedWithExtension(const ExtensionId& extension_id,
                                       content::RenderProcessHost& process) {
  // This also covers hosted apps, whose documents have web origins.
  if (ProcessMap::Get(process.GetBrowserContext())
          ->Contains(extension_id, process.GetID())) {
    return true;
  }

  return util::CanRendererActOnBehalfOfExtension(
             extension_id, /*render_frame_host=*/nullptr, process,
             /*include_user_scripts=*/true) ||
         // Sandboxed extension documents have opaque origins. HostsOrigin()
         // validates the browser-recorded extension origin precursor as well.
         util::CanRendererHostExtensionOrigin(process.GetDeprecatedID(),
                                              extension_id,
                                              /*is_sandboxed=*/true);
}

// Activity is process-scoped. Only allow API/event names available to a script
// context the browser has recorded for this extension in the sending process.
bool CanRendererLogAPIForExtension(const Extension& extension,
                                   content::RenderProcessHost& process,
                                   const std::string& call_name) {
  auto* process_map = ProcessMap::Get(process.GetBrowserContext());
  if (process_map->IsPrivilegedExtensionProcess(extension, process.GetID())) {
    return true;
  }
  const auto is_available = [&](mojom::ContextType context) {
    return ExtensionAPI::GetSharedInstance()
        ->IsAvailable(call_name, &extension, context, GURL(),
                      CheckAliasStatus::ALLOWED,
                      util::GetBrowserContextId(process.GetBrowserContext()),
                      BrowserProcessContextData(&process))
        .is_available();
  };
  for (auto context :
       {mojom::ContextType::kContentScript, mojom::ContextType::kUserScript,
        mojom::ContextType::kUnprivilegedExtension,
        mojom::ContextType::kPrivilegedWebPage,
        mojom::ContextType::kAgentPage}) {
    if (process_map->CanProcessHostContextType(&extension, process, context) &&
        is_available(context)) {
      return true;
    }
  }
  return false;
}

// Web pages can load localized web-accessible CSS without running a content
// script. The supplied resource is untrusted: validate its extension and path,
// and use browser-known origins rather than a renderer-supplied initiator.
bool CanRendererLocalizeResource(const Extension& extension,
                                 content::RenderProcessHost& process,
                                 const std::optional<GURL>& resource_url) {
  // Dedicated PDF content processes are unprivileged and never legitimately
  // localize extension CSS resources; rejecting them avoids treating their
  // extension origin (or opaque precursor) as an extension initiator in
  // `WebAccessibleResourcesInfo`.
  if (process.IsPdf()) {
    return false;
  }
  if (!resource_url || !resource_url->is_valid() ||
      !resource_url->SchemeIs(kExtensionScheme) ||
      (resource_url->host() != extension.id() &&
       resource_url->host() != extension.guid())) {
    return false;
  }
  // Use the same MIME lookup as the extension resource loader. Merely having
  // a public image or script must not grant access to the message catalog.
  std::string mime_type;
  if (!net::GetWellKnownMimeTypeFromFile(
          file_util::ExtensionURLToRelativeFilePath(*resource_url),
          &mime_type) ||
      mime_type != "text/css") {
    return false;
  }
  bool allowed = false;
  process.ForEachRenderFrameHost([&](content::RenderFrameHost* frame) {
    const auto& origin = frame->GetLastCommittedOrigin();
    if (WebAccessibleResourcesInfo::IsResourceWebAccessibleRedirect(
            &extension, *resource_url, origin, GURL())) {
      allowed = true;
    }
  });
  return allowed;
}

#if BUILDFLAG(IS_CHROMEOS)
std::string GetFeatureSessionTypeAsString() {
  switch (GetCurrentFeatureSessionType()) {
    case mojom::FeatureSessionType::kInitial:
      return "Initial";
    case mojom::FeatureSessionType::kUnknown:
      return "Unknown";
    case mojom::FeatureSessionType::kRegular:
      return "Regular";
    case mojom::FeatureSessionType::kKiosk:
      return "Kiosk";
    case mojom::FeatureSessionType::kAutolaunchedKiosk:
      return "Auto-launched kiosk";
  }
}

void ReportActivationTokenError(content::BrowserContext* browser_context,
                                const Extension& extension,
                                const char* error_message) {
  std::ostringstream error_stream;
  error_stream << error_message << " "
               << "Extension ID: " << extension.id()
               << ". Session type: " << GetFeatureSessionTypeAsString()
               << ". Is guest session: "
               << ExtensionsBrowserClient::Get()->IsGuestSession(
                      browser_context);
  LOG(ERROR) << error_stream.str();
  static auto* const crash_key = base::debug::AllocateCrashKeyString(
      "GetActivationTokenForWorkerBasedExtension",
      base::debug::CrashKeySize::Size1024);
  base::debug::SetCrashKeyString(crash_key, error_stream.str());
  base::debug::DumpWithoutCrashing();
}
#endif

// Gets the current activation token for `extension`.
std::optional<base::UnguessableToken> GetActivationTokenForWorkerBasedExtension(
    content::BrowserContext* browser_context,
    const Extension& extension) {
  CHECK(BackgroundInfo::IsServiceWorkerBased(&extension));
  std::optional<base::UnguessableToken> activation_token =
      ServiceWorkerTaskQueue::Get(browser_context)
          ->GetCurrentActivationToken(extension.id());

  // For the on the record profile...
  if (!browser_context->IsOffTheRecord()) {
    // Service worker-based extensions always have an activation token
    CHECK(activation_token.has_value());
  }

  // For the off the record profile...
  if (browser_context->IsOffTheRecord()) {
    if (IncognitoInfo::IsSplitMode(&extension)) {
#if BUILDFLAG(IS_CHROMEOS)
      if (!activation_token.has_value()) {
        // TODO(crbug.com/442902361): Remove crash logging once activation
        // token issue has been fixed.
        ReportActivationTokenError(
            browser_context, extension,
            "Off-the-record extension running in split mode is "
            "missing an activation token.");
      }
#else
      // Split mode extensions will have a separate activation token.
      CHECK(activation_token.has_value());
      // TODO(crbug.com/357889496): Add a test that confirms that split mode
      // tokens are different across the OnTR and OffTR extension processes.
#endif
    } else if (IncognitoInfo::IsSpanningMode(&extension)) {
#if BUILDFLAG(IS_CHROMEOS)
      if (activation_token.has_value()) {
        // TODO(crbug.com/442902361): Remove crash logging once activation
        // token issue has been fixed.
        ReportActivationTokenError(
            browser_context, extension,
            "Off-the-record extension running in spanning mode "
            "incorrectly has an activation token.");
      }
#else
      // Spanning mode extensions will not have a separate activation token.
      CHECK(!activation_token.has_value());
#endif
    }
  }

  return activation_token;
}

using ::content::BrowserContext;

// Returns the current activation sequence of |extension| if the extension is
// Service Worker-based, otherwise returns std::nullopt.
std::optional<base::UnguessableToken> GetWorkerActivationToken(
    BrowserContext* browser_context,
    const Extension& extension) {
  if (BackgroundInfo::IsServiceWorkerBased(&extension)) {
    return GetActivationTokenForWorkerBasedExtension(browser_context,
                                                     extension);
  }
  return std::nullopt;
}

PermissionSet CreatePermissionSet(const PermissionSet& set) {
  return PermissionSet(set.apis().Clone(), set.manifest_permissions().Clone(),
                       set.explicit_hosts().Clone(),
                       set.scriptable_hosts().Clone());
}

mojom::ExtensionLoadedParamsPtr CreateExtensionLoadedParams(
    const Extension& extension,
    bool include_tab_permissions,
    BrowserContext* browser_context) {
  const PermissionsData* permissions_data = extension.permissions_data();

  base::flat_map<int, PermissionSet> tab_specific_permissions;
  if (include_tab_permissions) {
    for (const auto& pair : permissions_data->tab_specific_permissions()) {
      tab_specific_permissions[pair.first] = CreatePermissionSet(*pair.second);
    }
  }

  // TODO(crbug.com/390138269): Optimize by only setting the value for the
  // process(es) that host an extension that can use the userScripts API.
  UserScriptManager* user_script_manager =
      ExtensionSystem::Get(browser_context)->user_script_manager();
  if (!user_script_manager) {
    CHECK_IS_TEST();
  }
  bool user_scripts_allowed =
      user_script_manager &&
      user_script_manager->AreUserScriptsAllowed(extension);

  bool is_mojo_js_enabled_for_service_worker = false;
  if (auto* registry = ExtensionMojoBinderRegistryFactory::GetForBrowserContext(
          browser_context)) {
    is_mojo_js_enabled_for_service_worker =
        registry->IsMojoJsEnabledForServiceWorker(extension);
  }

  return mojom::ExtensionLoadedParams::New(
      extension.manifest()->value()->Clone(), extension.location(),
      extension.path(),
      CreatePermissionSet(permissions_data->active_permissions()),
      CreatePermissionSet(permissions_data->withheld_permissions()),
      std::move(tab_specific_permissions),
      permissions_data->policy_blocked_hosts(),
      permissions_data->policy_allowed_hosts(),
      permissions_data->UsesDefaultPolicyHostRestrictions(),
      user_scripts_allowed, extension.id(),
      GetWorkerActivationToken(browser_context, extension),
      extension.creation_flags(), extension.guid(),
      is_mojo_js_enabled_for_service_worker);
}

base::flat_map<std::string, std::string> ToFlatMap(
    const std::map<std::string, std::string>& map) {
  return {map.begin(), map.end()};
}

}  // namespace

RendererStartupHelper::RendererStartupHelper(BrowserContext* browser_context)
    : browser_context_(browser_context) {
  DCHECK(browser_context);
}

RendererStartupHelper::~RendererStartupHelper() {
  for (auto& process_entry : process_mojo_map_) {
    process_entry.first->RemoveObserver(this);
  }
}

void RendererStartupHelper::OnRenderProcessHostCreated(
    content::RenderProcessHost* host) {
  if (host->IsForTopChromeWebUI() &&
      base::FeatureList::IsEnabled(
          extensions_features::kInitialWebUIWithoutExtensions)) {
    // We initialize extension for topchrome processes on DidStartNavigation or
    // ReadyToCommitNavigation.
    return;
  }

  if (host->IsForGuestsOnly()) {
    // GuestView initialization is done in OnRenderProcessLaunched()
    // instead, because WebViewRendererState set up is not yet done at this
    // point.
    return;
  }
  InitializeProcess(host);
}

void RendererStartupHelper::OnRenderProcessLaunched(
    content::RenderProcessHost* host) {
  if (host->IsForTopChromeWebUI() &&
      base::FeatureList::IsEnabled(
          extensions_features::kInitialWebUIWithoutExtensions)) {
    // We initialize extension for topchrome processes on DidStartNavigation or
    // ReadyToCommitNavigation.
    return;
  }

  if (!host->IsForGuestsOnly()) {
    // Any process that *isn't* for guests or an initial WebUI with disabled
    // extensions should have already been initialized in
    // OnRenderProcessHostCreated(), if it corresponds to the same context.
    ExtensionsBrowserClient* client = ExtensionsBrowserClient::Get();
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS)
    // On Android and ChromeOS, handle race condition during process restart:
    // 1. OnRenderProcessHostCreated() initializes extensions and populates
    // process_mojo_map_.
    // 2. Process startup fails in some cases.
    // 3. RenderProcessExited() clears process_mojo_map_ via UntrackProcess().
    // 4. The process is reused and OnRenderProcessLaunched() is still called.
    //
    // Re-register the process to restore Mojo communication without
    // re-initializing extensions to avoid duplicate loading.
    if (GetRenderer(host) == nullptr &&
        client->IsSameContext(browser_context_, host->GetBrowserContext())) {
      RegisterProcess(host);
    }
#else
    CHECK(GetRenderer(host) != nullptr ||
          !client->IsSameContext(browser_context_, host->GetBrowserContext()));
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS)
    return;
  }
  // Otherwise, we should *not* have initialized the host yet.
  CHECK_EQ(nullptr, GetRenderer(host));
  InitializeProcess(host);
}

void RendererStartupHelper::RenderProcessExited(
    content::RenderProcessHost* host,
    const content::ChildProcessTerminationInfo& info) {
  UntrackProcess(host);
}

void RendererStartupHelper::RenderProcessHostDestroyed(
    content::RenderProcessHost* host) {
  UntrackProcess(host);
}

void RendererStartupHelper::RegisterProcess(
    content::RenderProcessHost* process) {
  process_mojo_map_.emplace(process, BindNewRendererRemote(process));
  process->AddObserver(this);
}

void RendererStartupHelper::InitializeProcess(
    content::RenderProcessHost* process) {
  // If the process is already initialized, we're done.
  if (process_mojo_map_.contains(process)) {
    return;
  }

  ExtensionsBrowserClient* client = ExtensionsBrowserClient::Get();
  if (!client->IsSameContext(browser_context_, process->GetBrowserContext())) {
    return;
  }

  // Otherwise, initialize the process.
  RegisterProcess(process);
  mojom::Renderer* renderer = GetRenderer(process);

  bool activity_logging_enabled =
      client->IsActivityLoggingEnabled(process->GetBrowserContext());
  // We only send the ActivityLoggingEnabled message if it is enabled; otherwise
  // the default (not enabled) is correct.
  if (activity_logging_enabled) {
    renderer->SetActivityLoggingEnabled(activity_logging_enabled);
  }

  bool telemetry_logging_enabled =
      client->IsTelemetryLoggingEnabled(process->GetBrowserContext());
  if (telemetry_logging_enabled) {
    renderer->SetPolicyActivityLoggingEnabled(telemetry_logging_enabled);
  }

  // extensions need to know the developer mode value for api restrictions.
  renderer->SetDeveloperMode(
      GetCurrentDeveloperMode(util::GetBrowserContextId(browser_context_)));

  // Extensions need to know the channel and the session type for API
  // restrictions. The values are sent to all renderers, as the non-extension
  // renderers may have content scripts.
  renderer->SetSessionInfo(GetCurrentChannel(), GetCurrentFeatureSessionType());

  // Platform apps need to know the system font.
  // TODO(dbeam): this is not the system font in all cases.
  renderer->SetSystemFont(webui::GetFontFamily(), webui::GetFontSize());

  // Scripting allowlist. This is modified by tests and must be communicated
  // to renderers.
  renderer->SetScriptingAllowlist(
      ExtensionsClient::Get()->GetScriptingAllowlist());

#if BUILDFLAG(ENABLE_GUEST_VIEW)
  // If the new render process is a WebView guest process, propagate the WebView
  // partition ID to it.
  if (WebViewRendererState::GetInstance()->IsGuest(
          process->GetDeprecatedID())) {
    std::string webview_partition_id = WebViewGuest::GetPartitionID(process);
    renderer->SetWebViewPartitionID(webview_partition_id);
  }
#endif

  BrowserContext* renderer_context = process->GetBrowserContext();

  // Load default policy_blocked_hosts and policy_allowed_hosts settings, part
  // of the ExtensionSettings policy.
  int context_id = util::GetBrowserContextId(renderer_context);
  renderer->UpdateDefaultPolicyHostRestrictions(
      PermissionsData::GetDefaultPolicyBlockedHosts(context_id),
      PermissionsData::GetDefaultPolicyAllowedHosts(context_id));

  renderer->UpdateUserHostRestrictions(
      PermissionsData::GetUserBlockedHosts(context_id),
      PermissionsData::GetUserAllowedHosts(context_id));

  // Loaded extensions.
  std::vector<mojom::ExtensionLoadedParamsPtr> loaded_extensions;
  const ExtensionSet& extensions =
      ExtensionRegistry::Get(browser_context_)->enabled_extensions();
  for (const auto& ext : extensions) {
    // OnExtensionLoaded should have already been called for the extension.
    DCHECK(extension_process_map_.contains(ext->id()));
    DCHECK(!extension_process_map_[ext->id()].contains(process));

    if (!util::IsExtensionVisibleToContext(*ext, renderer_context)) {
      continue;
    }

    // TODO(kalman): Only include tab specific permissions for extension
    // processes, no other process needs it, so it's mildly wasteful.
    // I am not sure this is possible to know this here, at such a low
    // level of the stack. Perhaps site isolation can help.
    loaded_extensions.push_back(CreateExtensionLoadedParams(
        *ext, true /* include tab permissions*/, renderer_context));
    extension_process_map_[ext->id()].insert(process);

    // Each extension needs to know its user script world configurations.
    std::vector<mojom::UserScriptWorldInfoPtr> worlds_info =
        UserScriptWorldConfigurationManager::Get(browser_context_)
            ->GetAllUserScriptWorlds(ext->id());
    renderer->UpdateUserScriptWorlds(std::move(worlds_info));
  }

  // Activate pending extensions.
  renderer->LoadExtensions(std::move(loaded_extensions));
  auto iter = pending_active_extensions_.find(process);
  if (iter != pending_active_extensions_.end()) {
    for (const ExtensionId& id : iter->second) {
      // The extension should be loaded in the process.
      DCHECK(extensions.Contains(id));
      DCHECK(extension_process_map_.contains(id));
      DCHECK(extension_process_map_[id].contains(process));
      renderer->ActivateExtension(id);
    }
  }

  pending_active_extensions_.erase(process);
}

void RendererStartupHelper::UntrackProcess(
    content::RenderProcessHost* process) {
  if (!ExtensionsBrowserClient::Get()->IsSameContext(
          browser_context_, process->GetBrowserContext())) {
    return;
  }

  process->RemoveObserver(this);
  process_mojo_map_.erase(process);
  pending_active_extensions_.erase(process);
  for (auto& extension_process_pair : extension_process_map_) {
    extension_process_pair.second.erase(process);
  }
}

void RendererStartupHelper::ActivateExtensionInProcess(
    const Extension& extension,
    content::RenderProcessHost* process) {
  // The extension should have been loaded already. Dump without crashing to
  // debug crbug.com/40434302.
  if (!extension_process_map_.contains(extension.id())) {
    DUMP_WILL_BE_NOTREACHED()
        << "Extension " << extension.id() << " activated before loading";
    return;
  }

  if (!util::IsExtensionVisibleToContext(extension,
                                         process->GetBrowserContext())) {
    return;
  }

  // Populate NetworkContext's OriginAccessList for this extension.
  //
  // Doing it in ActivateExtensionInProcess rather than in OnExtensionLoaded
  // ensures that we cover both the regular profile and incognito profiles.  See
  // also https://crbug.com/1197798.
  //
  // This is guaranteed to happen before the extension can make any network
  // requests (so there is no race) because ActivateExtensionInProcess will
  // always be called before creating URLLoaderFactory for any extension frames
  // that might be eventually hosted inside the renderer `process` (this
  // Browser-side ordering will be replicated within the NetworkService because
  // `SetCorsOriginAccessListsForOrigin()`, which is used in
  // NetworkPermissionsUpdater, and `CreateURLLoaderFactory()` are 2 methods
  // of the same mojom::NetworkContext interface).
  NetworkPermissionsUpdater::UpdateExtension(
      *process->GetBrowserContext(), extension,
      NetworkPermissionsUpdater::ContextSet::kCurrentContextOnly,
      base::DoNothing());

  auto remote = process_mojo_map_.find(process);
  if (remote != process_mojo_map_.end()) {
    DCHECK(extension_process_map_[extension.id()].contains(process));
    remote->second->ActivateExtension(extension.id());
  } else {
    pending_active_extensions_[process].insert(extension.id());
  }
}

void RendererStartupHelper::OnExtensionLoaded(const Extension& extension) {
  DCHECK(!extension_process_map_.contains(extension.id()));

  // Mark the extension as loaded.
  std::set<raw_ptr<content::RenderProcessHost>>& loaded_process_set =
      extension_process_map_[extension.id()];

  // util::IsExtensionVisibleToContext() would filter out themes, but we choose
  // to return early for performance reasons.
  if (extension.is_theme()) {
    return;
  }

  for (auto& process_entry : process_mojo_map_) {
    content::RenderProcessHost* process = process_entry.first;
    if (!util::IsExtensionVisibleToContext(extension,
                                           process->GetBrowserContext())) {
      continue;
    }

    // We don't need to include tab permissions here, since the extension
    // was just loaded.
    // Uninitialized renderers will be informed of the extension load during the
    // first batch of messages.
    std::vector<mojom::ExtensionLoadedParamsPtr> params;
    params.emplace_back(CreateExtensionLoadedParams(
        extension, /*include_tab_permissions=*/false,
        process->GetBrowserContext()));
    mojom::Renderer* renderer = GetRenderer(process);
    if (renderer) {
      renderer->LoadExtensions(std::move(params));
    }

    loaded_process_set.insert(process);
  }
}

void RendererStartupHelper::OnExtensionUnloaded(const Extension& extension) {
  DCHECK(extension_process_map_.contains(extension.id()));

  const std::set<raw_ptr<content::RenderProcessHost>>& loaded_process_set =
      extension_process_map_[extension.id()];
  for (content::RenderProcessHost* process : loaded_process_set) {
    mojom::Renderer* renderer = GetRenderer(process);
    if (renderer) {
      renderer->UnloadExtension(extension.id());
    }
  }

  // Resets registered origin access lists in the BrowserContext asynchronously.
  NetworkPermissionsUpdater::ResetOriginAccessForExtension(*browser_context_,
                                                           extension);

  for (auto& process_extensions_pair : pending_active_extensions_) {
    process_extensions_pair.second.erase(extension.id());
  }

  // Mark the extension as unloaded.
  extension_process_map_.erase(extension.id());
}

void RendererStartupHelper::OnDeveloperModeChanged(bool in_developer_mode) {
  for (auto& process_entry : process_mojo_map_) {
    content::RenderProcessHost* process = process_entry.first;
    mojom::Renderer* renderer = GetRenderer(process);
    if (renderer) {
      renderer->SetDeveloperMode(in_developer_mode);
    }
  }
}

void RendererStartupHelper::OnUserScriptsAllowedChanged(
    const ExtensionId& extension_id,
    bool allowed) {
  for (auto& process_entry : process_mojo_map_) {
    content::RenderProcessHost* process = process_entry.first;
    mojom::Renderer* renderer = GetRenderer(process);
    if (renderer) {
      renderer->SetUserScriptsAllowed(extension_id, allowed);
    }
  }
}

void RendererStartupHelper::SetUserScriptWorldProperties(
    const Extension& extension,
    mojom::UserScriptWorldInfoPtr world_info) {
  for (auto& process_entry : process_mojo_map_) {
    content::RenderProcessHost* process = process_entry.first;
    mojom::Renderer* renderer = GetRenderer(process);
    if (!renderer) {
      continue;
    }

    if (!util::IsExtensionVisibleToContext(extension,
                                           process->GetBrowserContext())) {
      continue;
    }

    std::vector<mojom::UserScriptWorldInfoPtr> worlds_info;
    worlds_info.push_back(world_info.Clone());
    renderer->UpdateUserScriptWorlds(std::move(worlds_info));
  }
}

void RendererStartupHelper::ClearUserScriptWorldProperties(
    const Extension& extension,
    const std::optional<std::string>& world_id) {
  for (auto& process_entry : process_mojo_map_) {
    content::RenderProcessHost* process = process_entry.first;
    mojom::Renderer* renderer = GetRenderer(process);
    if (!renderer) {
      continue;
    }

    if (!util::IsExtensionVisibleToContext(extension,
                                           process->GetBrowserContext())) {
      continue;
    }

    renderer->ClearUserScriptWorldConfig(extension.id(), world_id);
  }
}

mojo::PendingAssociatedRemote<mojom::Renderer>
RendererStartupHelper::BindNewRendererRemote(
    content::RenderProcessHost* process) {
  mojo::AssociatedRemote<mojom::Renderer> renderer_interface;
  process->GetChannel()->GetRemoteAssociatedInterface(&renderer_interface);
  return renderer_interface.Unbind();
}

mojom::Renderer* RendererStartupHelper::GetRenderer(
    content::RenderProcessHost* process) {
  auto it = process_mojo_map_.find(process);
  if (it == process_mojo_map_.end()) {
    return nullptr;
  }

  return it->second.get();
}

void RendererStartupHelper::ReportUnauthorizedExtensionMessage(
    content::RenderProcessHost& process,
    const ExtensionId& extension_id,
    const std::string& call_name,
    UnauthorizedMessageAction action) {
  SCOPED_CRASH_KEY_STRING64("RendererHost", "extension_id", extension_id);
  SCOPED_CRASH_KEY_STRING64("RendererHost", "call_name", call_name);
  SCOPED_CRASH_KEY_NUMBER(
      "RendererHost", "cs_ext_count",
      ScriptInjectionTracker::GetExtensionsThatRanContentScriptsInProcess(
          process)
          .size());
  SCOPED_CRASH_KEY_BOOL(
      "RendererHost", "cpsp_allows_origin",
      content::ChildProcessSecurityPolicy::GetInstance()
          ->CanAccessDataForOrigin(
              process.GetDeprecatedID(),
              url::Origin::Create(
                  Extension::GetBaseURLFromExtensionId(extension_id))));
  SCOPED_CRASH_KEY_STRING64("RendererHost", "process_map_entry",
                            ProcessMap::Get(process.GetBrowserContext())
                                ->GetExtensionIdForProcess(process.GetID())
                                .value_or("none"));
  if (action == UnauthorizedMessageAction::kTerminateRenderer) {
    receivers_.ReportBadMessage(kUnauthorizedActivityLog);
  } else {
    base::debug::DumpWithoutCrashing();
  }
}

BrowserContext* RendererStartupHelper::GetContextForActivityLog(
    const std::optional<ExtensionId>& extension_id,
    const std::string& call_name,
    bool is_dom_action) {
  auto* process =
      content::RenderProcessHost::FromID(receivers_.current_context());
  if (!process || !extension_id) {
    return nullptr;
  }
  // Logging can race with disable/unload. Ignore stale messages.
  const Extension* extension =
      ExtensionRegistry::Get(process->GetBrowserContext())
          ->enabled_extensions()
          .GetByID(*extension_id);
  // The registry is shared with the original profile. Treat extensions hidden
  // from this sender like missing extensions, including for stale associations.
  if (!extension || !util::IsExtensionVisibleToContext(
                        *extension, process->GetBrowserContext())) {
    return nullptr;
  }
  // Agent pages log API activity, but never DOM actions. The frame isn't known
  // here, so check whether the process has hosted one.
  const bool allow_agent_page =
      !is_dom_action &&
      AgentPageData::DidProcessHostAgentPage(*process, *extension_id);
  if (!allow_agent_page &&
      !IsRendererAssociatedWithExtension(*extension_id, *process)) {
    ReportUnauthorizedExtensionMessage(
        *process, *extension_id, call_name,
        UnauthorizedMessageAction::kTerminateRenderer);
    return nullptr;
  }
  if (!is_dom_action &&
      !CanRendererLogAPIForExtension(*extension, *process, call_name)) {
    // Availability can change while a log message is in flight (for example,
    // optional permissions can be revoked). Drop it without killing the sender.
    return nullptr;
  }
  return process->GetBrowserContext();
}

void RendererStartupHelper::AddAPIActionToActivityLog(
    const std::optional<ExtensionId>& extension_id,
    const std::string& call_name,
    base::ListValue args,
    const std::string& extra) {
  if (auto* context = GetContextForActivityLog(extension_id, call_name,
                                               /*is_dom_action=*/false)) {
    ExtensionsBrowserClient::Get()->AddAPIActionToActivityLog(
        context, *extension_id, call_name, std::move(args), extra);
  }
}

void RendererStartupHelper::AddEventToActivityLog(
    const std::optional<ExtensionId>& extension_id,
    const std::string& call_name,
    base::ListValue args,
    const std::string& extra) {
  if (auto* context = GetContextForActivityLog(extension_id, call_name,
                                               /*is_dom_action=*/false)) {
    ExtensionsBrowserClient::Get()->AddEventToActivityLog(
        context, *extension_id, call_name, std::move(args), extra);
  }
}

void RendererStartupHelper::AddDOMActionToActivityLog(
    const ExtensionId& extension_id,
    const std::string& call_name,
    base::ListValue args,
    const GURL& url,
    const std::u16string& url_title,
    int32_t call_type) {
  if (auto* context = GetContextForActivityLog(extension_id, call_name,
                                               /*is_dom_action=*/true)) {
    ExtensionsBrowserClient::Get()->AddDOMActionToActivityLog(
        context, extension_id, call_name, std::move(args), url, url_title,
        call_type);
  }
}

// static
void RendererStartupHelper::BindForRenderer(
    content::ChildProcessId process_id,
    mojo::PendingAssociatedReceiver<mojom::RendererHost> receiver) {
  auto* host = content::RenderProcessHost::FromID(process_id);
  if (!host) {
    return;
  }

  auto* renderer_startup_helper =
      RendererStartupHelperFactory::GetForBrowserContext(
          host->GetBrowserContext());
  renderer_startup_helper->receivers_.Add(renderer_startup_helper,
                                          std::move(receiver), process_id);
}

void RendererStartupHelper::FlushAllForTesting() {
  for (auto& it : process_mojo_map_) {
    it.second.FlushForTesting();  // IN-TEST
  }
}

void RendererStartupHelper::GetMessageBundle(
    const ExtensionId& extension_id,
    const std::optional<GURL>& resource_url,
    GetMessageBundleCallback callback) {
  auto* process =
      content::RenderProcessHost::FromID(receivers_.current_context());
  if (!process) {
    std::move(callback).Run({});
    return;
  }

  auto* browser_context = process->GetBrowserContext();
  const ExtensionSet& extension_set =
      ExtensionRegistry::Get(browser_context)->enabled_extensions();
  const Extension* extension = extension_set.GetByID(extension_id);

  // Do not expose regular-profile extensions to incognito renderers, even
  // through public CSS. Match the missing-extension response to avoid probing.
  if (!extension ||
      !util::IsExtensionVisibleToContext(*extension, browser_context)) {
    std::move(callback).Run({});
    return;
  }

  const bool associated =
      IsRendererAssociatedWithExtension(extension_id, *process);
  if (!associated &&
      !CanRendererLocalizeResource(*extension, *process, resource_url)) {
    // A resource response may outlive its initiating frame or navigation.
    // For i18n calls, collect diagnostics for missing process associations
    // without terminating a potentially legitimate sender.
    if (!resource_url) {
      ReportUnauthorizedExtensionMessage(
          *process, extension_id, "GetMessageBundle",
          UnauthorizedMessageAction::kDumpWithoutCrashing);
    }
    std::move(callback).Run({});
    return;
  }

  std::optional<ExtensionResource> resource_to_check;
  if (!associated) {
    resource_to_check = extension->GetResource(
        file_util::ExtensionURLToRelativeFilePath(*resource_url));
  }
  const std::string& default_locale = LocaleInfo::GetDefaultLocale(extension);
  if (default_locale.empty() && !resource_to_check) {
    // A little optimization: send the answer here to avoid an extra thread hop.
    std::unique_ptr<MessageBundle::SubstitutionMap> dictionary_map =
        l10n_file_util::LoadNonLocalizedMessageBundleSubstitutionMap(
            extension_id);
    std::move(callback).Run(ToFlatMap(*dictionary_map));
    return;
  }

  std::vector<base::FilePath> paths_to_load;
  paths_to_load.push_back(extension->path());

  auto imports = SharedModuleInfo::GetImports(extension);
  // Iterate through the imports in reverse.  This will allow later imported
  // modules to override earlier imported modules, as the list order is
  // maintained from the definition in manifest.json of the imports.
  for (const SharedModuleInfo::ImportInfo& import :
       std::views::reverse(imports)) {
    const Extension* imported_extension =
        extension_set.GetByID(import.extension_id);
    if (!imported_extension) {
      NOTREACHED() << "Missing shared module " << import.extension_id;
    }
    paths_to_load.push_back(imported_extension->path());
  }

  // This blocks tab loading. Priority is inherited from the calling context.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()},
      base::BindOnce(
          [](const std::vector<base::FilePath>& extension_paths,
             const ExtensionId& main_extension_id,
             const std::string& default_locale,
             extension_l10n_util::GzippedMessagesPermission gzip_permission,
             const std::optional<ExtensionResource>& resource_to_check) {
            // A wildcard WAR declaration must not let a renderer invent a CSS
            // filename to read an otherwise unrelated extension's catalog.
            if (resource_to_check) {
              base::File::Info info;
              if (!base::GetFileInfo(resource_to_check->GetFilePath(), &info) ||
                  info.is_directory) {
                return std::make_unique<MessageBundle::SubstitutionMap>();
              }
            }
            if (default_locale.empty()) {
              return l10n_file_util::
                  LoadNonLocalizedMessageBundleSubstitutionMap(
                      main_extension_id);
            }
            return l10n_file_util::LoadMessageBundleSubstitutionMapFromPaths(
                extension_paths, main_extension_id, default_locale,
                gzip_permission);
          },
          paths_to_load, extension_id, default_locale,
          extension_l10n_util::GetGzippedMessagesPermissionForExtension(
              extension),
          resource_to_check),
      base::BindOnce(
          [](GetMessageBundleCallback callback,
             std::unique_ptr<MessageBundle::SubstitutionMap> dictionary_map) {
            std::move(callback).Run(ToFlatMap(*dictionary_map));
          },
          std::move(callback)));
}

//////////////////////////////////////////////////////////////////////////////

// static
RendererStartupHelper* RendererStartupHelperFactory::GetForBrowserContext(
    BrowserContext* context) {
  return static_cast<RendererStartupHelper*>(
      GetInstance()->GetServiceForBrowserContext(context, true));
}

// static
RendererStartupHelperFactory* RendererStartupHelperFactory::GetInstance() {
  static base::NoDestructor<RendererStartupHelperFactory> instance;
  return instance.get();
}

RendererStartupHelperFactory::RendererStartupHelperFactory()
    : BrowserContextKeyedServiceFactory(
          "RendererStartupHelper",
          BrowserContextDependencyManager::GetInstance()) {}

RendererStartupHelperFactory::~RendererStartupHelperFactory() = default;

std::unique_ptr<KeyedService>
RendererStartupHelperFactory::BuildServiceInstanceForBrowserContext(
    BrowserContext* context) const {
  return std::make_unique<RendererStartupHelper>(context);
}

BrowserContext* RendererStartupHelperFactory::GetBrowserContextToUse(
    BrowserContext* context) const {
  // Redirected in incognito.
  return ExtensionsBrowserClient::Get()->GetContextRedirectedToOriginal(
      context);
}

bool RendererStartupHelperFactory::ServiceIsCreatedWithBrowserContext() const {
  return true;
}

}  // namespace extensions
