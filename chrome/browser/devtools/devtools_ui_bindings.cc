// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/devtools/devtools_ui_bindings.h"

#include <stddef.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <variant>

#include "aida_client.h"
#include "base/base64.h"
#include "base/command_line.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/string_escape.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/user_metrics.h"
#include "base/no_destructor.h"
#include "base/notimplemented.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/escape.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "base/uuid.h"
#include "base/values.h"
#include "base/version_info/channel.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/about_flags.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/devtools/aida_service_handler.h"
#include "chrome/browser/devtools/devtools_file_watcher.h"
#include "chrome/browser/devtools/devtools_http_service_registry.h"
#include "chrome/browser/devtools/devtools_select_file_dialog.h"
#include "chrome/browser/devtools/features.h"
#include "chrome/browser/devtools/url_constants.h"
#include "chrome/browser/infobars/browser_infobar_manager.h"
#include "chrome/browser/infobars/infobar_features.h"
#include "chrome/browser/infobars/infobar_spec.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/policy/profile_policy_connector.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_avatar_icon_util.h"
#include "chrome/browser/search/search.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/dialogs/browser_dialogs.h"
#include "chrome/browser/ui/hats/hats_service.h"
#include "chrome/browser/ui/hats/hats_service_factory.h"
#include "chrome/common/channel_info.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/common/url_constants.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/content_settings/core/common/features.h"
#include "components/infobars/content/content_infobar_manager.h"
#include "components/metrics/structured/structured_events.h"
#include "components/metrics/structured/structured_metrics_client.h"
#include "components/permissions/permission_util.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/core/common/policy_service.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/scoped_user_pref_update.h"
#include "components/search_engines/util.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/service/sync_service.h"
#include "components/sync_preferences/pref_service_syncable.h"
#include "components/webui/flags/pref_service_flags_storage.h"
#include "components/zoom/page_zoom.h"
#include "content/common/features.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/child_process_security_policy.h"
#include "content/public/browser/devtools_external_agent_proxy.h"
#include "content/public/browser/devtools_external_agent_proxy_delegate.h"
#include "content/public/browser/file_url_loader.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/shared_cors_origin_access_list.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_ui_url_loader_factory.h"
#include "content/public/common/url_constants.h"
#include "content/public/common/url_utils.h"
#include "extensions/buildflags/buildflags.h"
#include "google_apis/google_api_keys.h"
#include "ipc/constants.mojom.h"
#include "net/base/features.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/base/url_util.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/cpp/simple_url_loader_stream_consumer.h"
#include "services/network/public/cpp/wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/blink/public/common/custom_handlers/protocol_handler_utils.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/security/protocol_handler_security_level.h"
#include "third_party/blink/public/public_buildflags.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "chrome/browser/ui/user_education/browser_user_education_interface.h"
#include "chrome/browser/user_education/user_education_service.h"
#include "chrome/browser/user_education/user_education_service_factory.h"
#endif

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/extensions/extension_management.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/browser/extension_util.h"
#include "extensions/common/constants.h"
#include "extensions/common/manifest.h"
#include "extensions/common/manifest_handlers/devtools_page_handler.h"
#include "extensions/common/mojom/api_permission_id.mojom-shared.h"
#include "extensions/common/permissions/permissions_data.h"
#include "extensions/common/switches.h"
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

using content::BrowserThread;

namespace content {
struct LoadCommittedDetails;
struct FrameNavigateParams;
}  // namespace content

namespace {

const char kFrontendHostId[] = "id";
const char kFrontendHostMethod[] = "method";
const char kFrontendHostParams[] = "params";
const char kTitleFormat[] = "DevTools - %s";

const char kConfigDiscoverUsbDevices[] = "discoverUsbDevices";
const char kConfigPortForwardingEnabled[] = "portForwardingEnabled";
const char kConfigPortForwardingConfig[] = "portForwardingConfig";
const char kConfigNetworkDiscoveryEnabled[] = "networkDiscoveryEnabled";
const char kConfigNetworkDiscoveryConfig[] = "networkDiscoveryConfig";

// This constant should be in sync with
// the constant
// kShellMaxMessageChunkSize in content/shell/browser/shell_devtools_bindings.cc
// and
// kLayoutTestMaxMessageChunkSize in
// content/shell/browser/layout_test/devtools_protocol_test_bindings.cc.
const size_t kMaxMessageChunkSize = IPC::mojom::kChannelMaximumMessageSize / 4;

// DevTools Google Developer Profiles are not supported on Android.
// If enabled, the underlying OAuth token request for the
// "devprofiles.full_control" scope fails with a RestrictedClient error, which
// can sign the user out of Chrome.
bool IsDevToolsGdpProfilesSupported() {
#if BUILDFLAG(IS_ANDROID)
  return false;
#else
  return true;
#endif
}

std::string_view GetUserColorSource(Profile* profile) {
#if !BUILDFLAG(IS_ANDROID)
  if (profile) {
    if (const auto* theme_service =
            ThemeServiceFactory::GetForProfile(profile->GetOriginalProfile())) {
      if (theme_service->GetIsGrayscale()) {
        return "baseline-grayscale";
      }
      if (theme_service->GetIsBaseline()) {
        return "baseline-default";
      }
      return "dynamic";
    }
  }
#endif
  return "baseline-default";
}

std::optional<int> GetCaretBlinkIntervalMs(
    const ui::NativeTheme* native_theme) {
  if (!native_theme) {
    native_theme = ui::NativeTheme::GetInstanceForNativeUi();
  }
  if (!native_theme) {
    return std::nullopt;
  }
  const base::TimeDelta interval = native_theme->caret_blink_interval();
  if (!interval.is_positive() || interval.is_max()) {
    return 0;
  }
  return base::saturated_cast<int>(interval.InMillisecondsRoundedUp());
}

base::DictValue CreateFileSystemValue(
    DevToolsFileHelper::FileSystem file_system) {
  base::DictValue file_system_value;
  file_system_value.Set("type", file_system.type);
  file_system_value.Set("fileSystemName", file_system.file_system_name);
  file_system_value.Set("rootURL", file_system.root_url);
  file_system_value.Set("fileSystemPath", file_system.file_system_path);
  return file_system_value;
}

// DevToolsUIDefaultDelegate --------------------------------------------------

class DefaultBindingsDelegate : public DevToolsUIBindings::Delegate {
 public:
  explicit DefaultBindingsDelegate(content::WebContents* web_contents)
      : web_contents_(web_contents) {}

  DefaultBindingsDelegate(const DefaultBindingsDelegate&) = delete;
  DefaultBindingsDelegate& operator=(const DefaultBindingsDelegate&) = delete;

 private:
  ~DefaultBindingsDelegate() override = default;

  content::WebContents* GetInspectedWebContents() override { return nullptr; }
  void ActivateWindow() override;
  void CloseWindow() override {}
  void Inspect(scoped_refptr<content::DevToolsAgentHost> host) override {}
  void SetInspectedPageBounds(const gfx::Rect& rect) override {}
  void InspectElementCompleted() override {}
  void SetIsDocked(bool is_docked) override {}
  void OpenInNewTab(const std::string& url,
                    const std::optional<std::string>& initiator_id) override;
  void OpenSearchResultsInNewTab(const std::string& query) override;
  void SetWhitelistedShortcuts(const std::string& message) override {}
  void SetEyeDropperActive(bool active) override {}
  void OpenNodeFrontend() override {}
  using DispatchCallback =
      DevToolsEmbedderMessageDispatcher::Delegate::DispatchCallback;

  void InspectedContentsClosing() override;
  void OnLoadCompleted() override {}
  void ReadyForTest() override {}
  void ConnectionReady() override {}
  void SetOpenNewWindowForPopups(bool value) override {}
  infobars::ContentInfoBarManager* GetInfoBarManager() override;
  void RenderProcessGone(bool crashed) override {}
  void ShowCertificateViewer(const std::string& cert_chain) override {}

  int GetDockStateForLogging() override { return 0; }
  int GetOpenedByForLogging() override { return 0; }
  int GetClosedByForLogging() override { return 0; }
  raw_ptr<content::WebContents> web_contents_;
};

void DefaultBindingsDelegate::ActivateWindow() {
  web_contents_->GetDelegate()->ActivateContents(web_contents_);
  web_contents_->Focus();
}

void DefaultBindingsDelegate::OpenInNewTab(
    const std::string& url,
    const std::optional<std::string>& initiator_id) {
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL(url), ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_LINK);
  // The URL typically originates from content that is controlled by the
  // inspected target, which is not a local WebContents here (e.g. a remote
  // page or a Node.js process), so `initiator_id` cannot be resolved to a
  // local frame or worker. There is nothing to attribute the navigation to,
  // but it must not look like a navigation typed into the omnibox either, or
  // the request would carry SameSite=Strict cookies and `Sec-Fetch-Site:
  // none`. An opaque initiator origin is never same-site with the destination,
  // so the navigation is treated as cross-site. See
  // DevToolsWindow::OpenInNewTab() and https://crbug.com/554558674.
  params.initiator_origin = url::Origin();
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents_);
  // Check if the browser is still alive, as it might have been closed in the
  // meantime.
  // TODO(https://crbug.com/403946437): We should definitely understand why this
  // happens.
  if (browser) {
    browser->OpenURL(params, /*navigation_handle_callback=*/{});
  }
}

void DefaultBindingsDelegate::OpenSearchResultsInNewTab(
    const std::string& query) {
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(web_contents_);
  if (!browser) {
    return;
  }
  TemplateURLService* url_service =
      TemplateURLServiceFactory::GetForProfile(browser->GetProfile());
  CHECK(url_service, base::NotFatalUntil::M161);
  GURL url =
      GetDefaultSearchURLForSearchTerms(url_service, base::UTF8ToUTF16(query));
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL(url), ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_LINK);
  browser->OpenURL(params, /*navigation_handle_callback=*/{});
}

void DefaultBindingsDelegate::InspectedContentsClosing() {
  web_contents_->ClosePage();
}

infobars::ContentInfoBarManager* DefaultBindingsDelegate::GetInfoBarManager() {
  return infobars::ContentInfoBarManager::FromWebContents(web_contents_);
}

base::DictValue BuildObjectForResponse(const net::HttpResponseHeaders* rh,
                                       bool success,
                                       int net_error) {
  base::DictValue response;
  int responseCode = 200;
  if (rh) {
    responseCode = rh->response_code();
  } else if (!success) {
    // In case of no headers, assume file:// URL and failed to load
    responseCode = 404;
  }
  response.Set("statusCode", responseCode);
  response.Set("netError", net_error);
  response.Set("netErrorName", net::ErrorToString(net_error));

  base::DictValue headers;
  size_t iterator = 0;
  std::string name;
  std::string value;
  // TODO(caseq): this probably needs to handle duplicate header names
  // correctly by folding them.
  while (rh && rh->EnumerateHeaderLines(&iterator, &name, &value)) {
    headers.Set(name, value);
  }

  response.Set("headers", std::move(headers));
  return response;
}

GURL SanitizeFrontendURL(const GURL& url,
                         const std::string& scheme,
                         const std::string& host,
                         const std::string& path,
                         bool allow_query_and_fragment);

std::string SanitizeRevision(const std::string& revision) {
  for (size_t i = 0; i < revision.length(); i++) {
    if (!(revision[i] == '@' && i == 0) &&
        !(revision[i] >= '0' && revision[i] <= '9') &&
        !(revision[i] >= 'a' && revision[i] <= 'z') &&
        !(revision[i] >= 'A' && revision[i] <= 'Z')) {
      return std::string();
    }
  }
  return revision;
}

std::string SanitizeRemoteVersion(const std::string& remoteVersion) {
  for (size_t i = 0; i < remoteVersion.length(); i++) {
    if (remoteVersion[i] != '.' &&
        !(remoteVersion[i] >= '0' && remoteVersion[i] <= '9')) {
      return std::string();
    }
  }
  return remoteVersion;
}

std::string SanitizeFrontendPath(const std::string& path) {
  for (size_t i = 0; i < path.length(); i++) {
    if (path[i] != '/' && path[i] != '-' && path[i] != '_' && path[i] != '.' &&
        path[i] != '@' && !(path[i] >= '0' && path[i] <= '9') &&
        !(path[i] >= 'a' && path[i] <= 'z') &&
        !(path[i] >= 'A' && path[i] <= 'Z')) {
      return std::string();
    }
  }
  return path;
}

std::string SanitizeEndpoint(const std::string& value) {
  if (value.find('&') != std::string::npos ||
      value.find('?') != std::string::npos) {
    return std::string();
  }
  return value;
}

std::string SanitizeRemoteBase(const std::string& value) {
  GURL url(value);
  std::string path = url.GetPath();
  std::vector<std::string> parts =
      base::SplitString(path, "/", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  std::string revision = parts.size() > 2 ? parts[2] : "";
  revision = SanitizeRevision(revision);
  path = base::StringPrintf("/%s/%s/", kRemoteFrontendPath, revision.c_str());
  return SanitizeFrontendURL(url, url::kHttpsScheme, kRemoteFrontendDomain,
                             path, false)
      .spec();
}

std::string SanitizeRemoteFrontendURL(const std::string& value) {
  GURL url(base::UnescapeBinaryURLComponent(
      value, base::UnescapeRule::REPLACE_PLUS_WITH_SPACE));
  std::string path = url.GetPath();
  std::vector<std::string> parts =
      base::SplitString(path, "/", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  std::string revision = parts.size() > 2 ? parts[2] : "";
  revision = SanitizeRevision(revision);
  std::string filename = !parts.empty() ? parts[parts.size() - 1] : "";
  if (filename != "devtools.html") {
    filename = "inspector.html";
  }
  path = base::StringPrintf("/serve_rev/%s/%s", revision.c_str(),
                            filename.c_str());
  std::string sanitized = SanitizeFrontendURL(url, url::kHttpsScheme,
                                              kRemoteFrontendDomain, path, true)
                              .spec();
  return base::EscapeQueryParamValue(sanitized, false);
}

std::string SanitizeEnabledExperiments(const std::string& value) {
  const auto is_legal = [](char ch) {
    return base::IsAsciiAlpha(ch) || base::IsAsciiDigit(ch) || ch == ';' ||
           ch == '_';
  };
  return std::ranges::all_of(value, is_legal) ? value : std::string();
}

std::string SanitizeTraceURL(const std::string& value) {
  if (base::StartsWith(value, "http") &&
      (base::EndsWith(value, ".json") || base::EndsWith(value, ".json.gz"))) {
    return value;
  }

  return std::string();
}

std::string SanitizeFrontendQueryParam(const std::string& key,
                                       const std::string& value) {
  // Convert boolean flags to true.
  if (key == "can_dock" || key == "debugFrontend" || key == "isSharedWorker" ||
      key == "v8only" || key == "remoteFrontend" || key == "nodeFrontend" ||
      key == "hasOtherClients" || key == "uiDevTools" ||
      key == "browserConnection") {
    return "true";
  }

  // Pass connection endpoints as is.
  if (key == "ws" || key == "service-backend") {
    return SanitizeEndpoint(value);
  }

  if (key == "panel" &&
      (value == "elements" || value == "console" || value == "sources" ||
       value == "network" || value == "resources" || value == "timeline" ||
       value == "chrome-recorder" || value == "heap-profiler" ||
         value == "lighthouse" || value == "security" )) {
    return value;
  }

  if (key == "remoteBase") {
    return SanitizeRemoteBase(value);
  }

  if (key == "remoteFrontendUrl") {
    return SanitizeRemoteFrontendURL(value);
  }

  if (key == "remoteVersion") {
    return SanitizeRemoteVersion(value);
  }

  if (key == "enabledExperiments") {
    return SanitizeEnabledExperiments(value);
  }

  if (key == "traceURL") {
    return SanitizeTraceURL(value);
  }

  if (key == "targetType" && value == "tab") {
    return value;
  }

  if (key == "noJavaScriptCompletion" && value == "true") {
    return value;
  }

  if (key == "veLogging" && value == "true") {
    return value;
  }

  if (key == "isChromeForTesting" && value == "true") {
    return value;
  }

  if (key == "disableSelfXssWarnings" && value == "true") {
    return value;
  }

  return std::string();
}

GURL SanitizeFrontendURL(const GURL& url,
                         const std::string& scheme,
                         const std::string& host,
                         const std::string& path,
                         bool allow_query_and_fragment) {
  std::vector<std::string> query_parts;
  std::string fragment;
  if (allow_query_and_fragment) {
    for (net::QueryIterator it(url); !it.IsAtEnd(); it.Advance()) {
      const std::string key = std::string(it.GetKey());
      std::string value =
          SanitizeFrontendQueryParam(key, std::string(it.GetValue()));
      if (!value.empty()) {
        query_parts.push_back(
            base::StringPrintf("%s=%s", key.c_str(), value.c_str()));
      }
    }
    if (url.has_ref() && url.ref().find('\'') == std::string_view::npos) {
      fragment = '#' + url.GetRef();
    }
  }
  std::string query =
      query_parts.empty() ? "" : "?" + base::JoinString(query_parts, "&");
  std::string constructed =
      base::StringPrintf("%s://%s%s%s%s", scheme.c_str(), host.c_str(),
                         path.c_str(), query.c_str(), fragment.c_str());
  GURL result = GURL(constructed);
  if (!result.is_valid()) {
    return GURL();
  }
  return result;
}

constexpr base::TimeDelta kInitialBackoffDelay = base::Milliseconds(250);
constexpr base::TimeDelta kMaxBackoffDelay = base::Seconds(10);

void StreamWrite(DevToolsUIBindings* bindings,
                 int stream_id,
                 std::string_view chunk) {
  base::Value chunkValue;
  // Chunks are individually inspected for UTF-8 validity. The DevTools
  // protocol requires all string data to be valid UTF-8 for transport.
  // Non-UTF-8 chunks are Base64-encoded to prevent data corruption or
  // serialization errors. The frontend compatibility layer
  // (devtools_compatibility.js) uses the `encoded` flag to transparently
  // decode these chunks. This ensures downstream consumers receive the
  // original byte stream as a string, allowing handling of mixed
  // content (e.g. binary resources) even within a single response.
  bool encoded = !base::IsStringUTF8AllowingNoncharacters(chunk);
  if (encoded) {
    chunkValue = base::Value(base::Base64Encode(chunk));
  } else {
    chunkValue = base::Value(chunk);
  }

  bindings->CallClientMethod("DevToolsAPI", "streamWrite",
                             base::Value(stream_id), std::move(chunkValue),
                             base::Value(encoded));
}

enum class DevToolsFrontendLocation {
  kLocal = 0,
  kRemote = 1,
  kMaxValue = kRemote,
};

bool IsLocalDevToolsFrontendURL(const GURL& url) {
  if (!url.is_valid() || url.IsAboutBlank() ||
      !url.SchemeIs(content::kChromeDevToolsScheme) ||
      url.host() != chrome::kChromeUIDevToolsHost) {
    // Host kChromeUIDevToolsRemoteHost immediately returns false here.
    return false;
  }
  std::string_view path = url.path();
  if (base::StartsWith(path, "/")) {
    path = path.substr(1);
  }
  return base::StartsWith(path, chrome::kChromeUIDevToolsBundledPath) ||
         base::StartsWith(path, chrome::kChromeUIDevToolsCustomPath) ||
         base::StartsWith(path, chrome::kChromeUIDevToolsBlankPath);
}

bool IsBundledDevToolsDebuggingFrontendURL(const GURL& url) {
  if (!url.is_valid() || !url.SchemeIs(content::kChromeDevToolsScheme) ||
      url.host() != chrome::kChromeUIDevToolsHost) {
    return false;
  }
  const std::string bundled_prefix =
      base::StrCat({"/", chrome::kChromeUIDevToolsBundledPath, "/"});
  if (!base::StartsWith(url.path(), bundled_prefix)) {
    return false;
  }
  std::string debug_frontend;
  return net::GetValueForKeyInQuery(url, "debugFrontend", &debug_frontend) &&
         debug_frontend == "true";
}

std::optional<url::Origin> GetAllowedAutomaticFileSystemOrigin(
    const content::WebContents* inspected_web_contents) {
  if (!inspected_web_contents) {
    return std::nullopt;
  }
  const content::RenderFrameHost* main_frame =
      inspected_web_contents->GetPrimaryMainFrame();
  if (!main_frame) {
    return std::nullopt;
  }
  const url::Origin& inspected_origin = main_frame->GetLastCommittedOrigin();
  if (inspected_origin.opaque()) {
    return std::nullopt;
  }
  if (IsBundledDevToolsDebuggingFrontendURL(
          main_frame->GetLastCommittedURL())) {
    return inspected_origin;
  }
  const GURL origin_url = inspected_origin.GetURL();
  if (origin_url.SchemeIsHTTPOrHTTPS() && net::IsLocalhost(origin_url)) {
    return inspected_origin;
  }
  return std::nullopt;
}

}  // namespace

class DevToolsUIBindings::NetworkResourceLoader
    : public network::SimpleURLLoaderStreamConsumer {
 public:
  class URLLoaderFactoryHolder {
   public:
    network::mojom::URLLoaderFactory* get() {
      return ptr_.get() ? ptr_.get() : refptr_.get();
    }
    void operator=(std::unique_ptr<network::mojom::URLLoaderFactory>&& ptr) {
      ptr_ = std::move(ptr);
    }
    void operator=(scoped_refptr<network::SharedURLLoaderFactory>&& refptr) {
      refptr_ = std::move(refptr);
    }

   private:
    std::unique_ptr<network::mojom::URLLoaderFactory> ptr_;
    scoped_refptr<network::SharedURLLoaderFactory> refptr_;
  };

  static void Create(int stream_id,
                     DevToolsUIBindings* bindings,
                     const network::ResourceRequest& resource_request,
                     const net::NetworkTrafficAnnotationTag& traffic_annotation,
                     URLLoaderFactoryHolder url_loader_factory,
                     DevToolsUIBindings::DispatchCallback callback,
                     base::TimeDelta retry_delay = base::TimeDelta(),
                     std::string post_body = "",
                     std::optional<base::TimeDelta> timeout = std::nullopt) {
    auto resource_loader =
        std::make_unique<DevToolsUIBindings::NetworkResourceLoader>(
            stream_id, bindings, resource_request, traffic_annotation,
            std::move(url_loader_factory), std::move(callback), retry_delay,
            post_body, timeout);
    bindings->loaders_.insert(std::move(resource_loader));
  }

  NetworkResourceLoader(
      int stream_id,
      DevToolsUIBindings* bindings,
      const network::ResourceRequest& resource_request,
      const net::NetworkTrafficAnnotationTag& traffic_annotation,
      URLLoaderFactoryHolder url_loader_factory,
      DispatchCallback callback,
      base::TimeDelta delay,
      std::string post_body,
      std::optional<base::TimeDelta> timeout)
      : stream_id_(stream_id),
        bindings_(bindings),
        resource_request_(resource_request),
        traffic_annotation_(traffic_annotation),
        loader_(network::SimpleURLLoader::Create(
            std::make_unique<network::ResourceRequest>(resource_request),
            traffic_annotation)),
        url_loader_factory_(std::move(url_loader_factory)),
        callback_(std::move(callback)),
        retry_delay_(delay) {
    if (timeout.has_value()) {
      loader_->SetTimeoutDuration(timeout.value());
    }
    if (!post_body.empty()) {
      loader_->AttachStringForUpload(std::move(post_body));
    }
    loader_->SetOnResponseStartedCallback(base::BindOnce(
        &NetworkResourceLoader::OnResponseStarted, base::Unretained(this)));
    timer_.Start(FROM_HERE, delay,
                 base::BindOnce(&NetworkResourceLoader::DownloadAsStream,
                                base::Unretained(this)));
  }

  NetworkResourceLoader(const NetworkResourceLoader&) = delete;
  NetworkResourceLoader& operator=(const NetworkResourceLoader&) = delete;

  static base::TimeDelta GetNextExponentialBackoffDelay(
      const base::TimeDelta& delta) {
    if (delta.is_zero()) {
      return kInitialBackoffDelay;
    } else {
      return delta * 1.3;
    }
  }

 private:
  void DownloadAsStream() {
    loader_->DownloadAsStream(url_loader_factory_.get(), this);
  }

  void OnResponseStarted(const GURL& final_url,
                         const network::mojom::URLResponseHead& response_head) {
    response_headers_ = response_head.headers;
  }

  void OnDataReceived(std::string_view chunk,
                      base::OnceClosure resume) override {
    StreamWrite(bindings_, stream_id_, chunk);
    std::move(resume).Run();
  }

  void OnComplete(bool success) override {
    if (!success && loader_->NetError() == net::ERR_INSUFFICIENT_RESOURCES &&
        retry_delay_ < kMaxBackoffDelay) {
      const base::TimeDelta delay =
          GetNextExponentialBackoffDelay(retry_delay_);
      LOG(WARNING) << "DevToolsUIBindings::NetworkResourceLoader id = "
                   << stream_id_
                   << " failed with insufficient resources, retrying in "
                   << delay << "." << std::endl;
      NetworkResourceLoader::Create(
          stream_id_, bindings_, resource_request_, traffic_annotation_,
          std::move(url_loader_factory_), std::move(callback_), delay);
    } else {
      auto response = base::Value(BuildObjectForResponse(
          response_headers_.get(), success, loader_->NetError()));
      std::move(callback_).Run(&response);
    }
    bindings_->loaders_.erase(bindings_->loaders_.find(this));
  }

  void OnRetry(base::OnceClosure start_retry) override { NOTREACHED(); }

  const int stream_id_;
  const raw_ptr<DevToolsUIBindings> bindings_;
  const network::ResourceRequest resource_request_;
  const net::NetworkTrafficAnnotationTag traffic_annotation_;
  std::unique_ptr<network::SimpleURLLoader> loader_;
  URLLoaderFactoryHolder url_loader_factory_;
  DispatchCallback callback_;
  scoped_refptr<net::HttpResponseHeaders> response_headers_;
  base::OneShotTimer timer_;
  base::TimeDelta retry_delay_;
};

// DevToolsUIBindings::FrontendWebContentsObserver ----------------------------

class DevToolsUIBindings::FrontendWebContentsObserver
    : public content::WebContentsObserver {
 public:
  explicit FrontendWebContentsObserver(DevToolsUIBindings* ui_bindings);

  FrontendWebContentsObserver(const FrontendWebContentsObserver&) = delete;
  FrontendWebContentsObserver& operator=(const FrontendWebContentsObserver&) =
      delete;

  ~FrontendWebContentsObserver() override;

 private:
  // contents::WebContentsObserver:
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;
  void ReadyToCommitNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DocumentOnLoadCompletedInPrimaryMainFrame() override;
  void PrimaryPageChanged(content::Page& page) override;
#if BUILDFLAG(IS_ANDROID)
  // On desktop, theme changes arrive via
  // ThemeServiceObserver::OnThemeChanged().
  void OnColorProviderChanged() override;
#endif

  raw_ptr<DevToolsUIBindings> devtools_bindings_;
};

DevToolsUIBindings::FrontendWebContentsObserver::FrontendWebContentsObserver(
    DevToolsUIBindings* devtools_ui_bindings)
    : WebContentsObserver(devtools_ui_bindings->web_contents()),
      devtools_bindings_(devtools_ui_bindings) {}

DevToolsUIBindings::FrontendWebContentsObserver::
    ~FrontendWebContentsObserver() = default;

// static
GURL DevToolsUIBindings::SanitizeFrontendURL(const GURL& url) {
  std::string host = chrome::kChromeUIDevToolsHost;
  if (url.GetHost() == chrome::kChromeUIDevToolsRemoteHost) {
    host = chrome::kChromeUIDevToolsRemoteHost;
  }
  return ::SanitizeFrontendURL(url, content::kChromeDevToolsScheme, host,
                               SanitizeFrontendPath(url.GetPath()), true);
}

// static
bool DevToolsUIBindings::IsValidFrontendURL(const GURL& url) {
  if (url.SchemeIs(content::kChromeUIScheme) &&
      url.GetHost() == content::kChromeUITracesHost && !url.has_ref()) {
    return true;
  }

  return SanitizeFrontendURL(url).spec() == url.spec();
}

bool DevToolsUIBindings::IsValidRemoteFrontendURL(const GURL& url) {
  return ::SanitizeFrontendURL(url, url::kHttpsScheme, kRemoteFrontendDomain,
                               url.GetPath(), true)
             .spec() == url.spec();
}

void DevToolsUIBindings::FrontendWebContentsObserver::
    PrimaryMainFrameRenderProcessGone(base::TerminationStatus status) {
  bool crashed = true;
  switch (status) {
    case base::TERMINATION_STATUS_ABNORMAL_TERMINATION:
    case base::TERMINATION_STATUS_PROCESS_WAS_KILLED:
#if BUILDFLAG(IS_CHROMEOS)
    case base::TERMINATION_STATUS_PROCESS_WAS_KILLED_BY_OOM:
#endif
    case base::TERMINATION_STATUS_PROCESS_CRASHED:
    case base::TERMINATION_STATUS_LAUNCH_FAILED:
    case base::TERMINATION_STATUS_OOM:
    case base::TERMINATION_STATUS_EVICTED_FOR_MEMORY:
#if BUILDFLAG(IS_WIN)
    case base::TERMINATION_STATUS_INTEGRITY_FAILURE:
#endif
      if (devtools_bindings_->agent_host_.get()) {
        devtools_bindings_->Detach();
      }
      break;
    case base::TERMINATION_STATUS_NORMAL_TERMINATION:
    case base::TERMINATION_STATUS_STILL_RUNNING:
#if BUILDFLAG(IS_ANDROID)
    case base::TERMINATION_STATUS_OOM_PROTECTED:
#endif
    case base::TERMINATION_STATUS_MAX_ENUM:
      crashed = false;
      break;
  }
  devtools_bindings_->delegate_->RenderProcessGone(crashed);
}

void DevToolsUIBindings::FrontendWebContentsObserver::ReadyToCommitNavigation(
    content::NavigationHandle* navigation_handle) {
  devtools_bindings_->ReadyToCommitNavigation(navigation_handle);
}

void DevToolsUIBindings::FrontendWebContentsObserver::
    DocumentOnLoadCompletedInPrimaryMainFrame() {
  devtools_bindings_->DocumentOnLoadCompletedInPrimaryMainFrame();
}

void DevToolsUIBindings::FrontendWebContentsObserver::PrimaryPageChanged(
    content::Page&) {
  devtools_bindings_->PrimaryPageChanged();
}

#if BUILDFLAG(IS_ANDROID)
void DevToolsUIBindings::FrontendWebContentsObserver::OnColorProviderChanged() {
  devtools_bindings_->OnColorProviderChanged();
}
#endif

// DevToolsUIBindings ---------------------------------------------------------

DevToolsUIBindings* DevToolsUIBindings::ForWebContents(
    content::WebContents* web_contents) {
  DevToolsUIBindingsList& instances =
      DevToolsUIBindings::GetDevToolsUIBindings();
  auto binding = std::find_if(
      instances.rbegin(), instances.rend(),
      [&](auto binding) { return binding->web_contents() == web_contents; });
  return binding == instances.rend() ? nullptr : *binding;
}

std::string DevToolsUIBindings::GetTypeForMetrics() {
  return "DevTools";
}

namespace {
bool IsAnyAidaPoweredFeatureEnabled() {
  return base::FeatureList::IsEnabled(::features::kDevToolsConsoleInsights) ||
         base::FeatureList::IsEnabled(::features::kDevToolsFreestyler) ||
         base::FeatureList::IsEnabled(
             ::features::kDevToolsAiAssistanceFileAgent) ||
         base::FeatureList::IsEnabled(
             ::features::kDevToolsAiAssistanceNetworkAgent) ||
         base::FeatureList::IsEnabled(
             ::features::kDevToolsAiAssistancePerformanceAgent) ||
         base::FeatureList::IsEnabled(::features::kDevToolsAiCodeCompletion) ||
         base::FeatureList::IsEnabled(::features::kDevToolsAiCodeGeneration) ||
         base::FeatureList::IsEnabled(
             ::features::kDevToolsAiCodeCompletionStyles) ||
         base::FeatureList::IsEnabled(
             ::features::kDevToolsAiAssistanceAccessibilityAgent) ||
         base::FeatureList::IsEnabled(
             ::features::kDevToolsAiAssistanceStorageAgent);
}
}  // namespace

DevToolsUIBindings::DevToolsUIBindings(content::WebContents* web_contents)
    : profile_(Profile::FromBrowserContext(web_contents->GetBrowserContext())),
      web_contents_(web_contents),
      delegate_(new DefaultBindingsDelegate(web_contents_)),
      file_storage_(web_contents),
      file_helper_(profile_, this, &file_storage_),
      devices_updates_enabled_(false),
      frontend_loaded_(false),
      settings_(profile_),
      http_service_registry_(std::make_unique<DevToolsHttpServiceRegistry>()) {
  DevToolsUIBindings* previous_bindings =
      DevToolsUIBindings::ForWebContents(web_contents_);
  DevToolsUIBindings::GetDevToolsUIBindings().push_back(this);
  frontend_contents_observer_ =
      std::make_unique<FrontendWebContentsObserver>(this);

  file_system_indexer_ = new DevToolsFileSystemIndexer();

  // Register on-load actions.
  embedder_message_dispatcher_ =
      DevToolsEmbedderMessageDispatcher::CreateForDevToolsFrontend(this);
#if !BUILDFLAG(IS_ANDROID)
  ThemeServiceFactory::GetForProfile(profile_->GetOriginalProfile())
      ->AddObserver(this);
#endif
  if (auto* template_url_service =
          TemplateURLServiceFactory::GetForProfile(
              profile_->GetOriginalProfile())) {
    template_url_service_observation_.Observe(template_url_service);
  }
  if (auto* native_theme = ui::NativeTheme::GetInstanceForNativeUi()) {
    native_theme_observation_.Observe(native_theme);
    last_sent_caret_blink_interval_ms_ = GetCaretBlinkIntervalMs(native_theme);
  }
  if (auto* identity_manager =
          IdentityManagerFactory::GetForProfile(profile_)) {
    identity_manager_observation_.Observe(identity_manager);
  }
  if (auto* prefs = profile_->GetPrefs()) {
    host_config_pref_change_registrar_.Init(prefs);
    host_config_pref_change_registrar_.Add(
        prefs::kDevToolsGenAiSettings,
        base::BindRepeating(&DevToolsUIBindings::NotifyHostConfigChanged,
                            base::Unretained(this)));
    host_config_pref_change_registrar_.Add(
        prefs::kDevToolsGoogleDeveloperProgramProfileAvailability,
        base::BindRepeating(&DevToolsUIBindings::NotifyHostConfigChanged,
                            base::Unretained(this)));
  }
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (auto* registry = extensions::ExtensionRegistry::Get(profile_)) {
    extension_registry_observation_.Observe(registry);
  }
#endif
  can_access_aida_ = IsAnyAidaPoweredFeatureEnabled();
  is_local_frontend_ =
      (!previous_bindings || previous_bindings->is_local_frontend_) &&
      !HasUntrustedOpenerChain(web_contents_);
  is_privileged_inspected_target_ =
      previous_bindings && previous_bindings->is_privileged_inspected_target_;
  has_previous_frontend_host_ =
      previous_bindings && (previous_bindings->frontend_host_ ||
                            previous_bindings->has_previous_frontend_host_);
}

DevToolsUIBindings::~DevToolsUIBindings() {
  identity_manager_observation_.Reset();
  host_config_pref_change_registrar_.RemoveAll();
  native_theme_observation_.Reset();
  if (!session_id_for_logging_.is_empty()) {
    metrics::structured::StructuredMetricsClient::Record(
        metrics::structured::events::v2::dev_tools::SessionEnd()
            .SetTrigger(delegate_->GetClosedByForLogging())
            .SetTimeSinceSessionStart(
                GetTimeSinceSessionStart().InMilliseconds())
            .SetSessionId(session_id_for_logging_.GetLowForSerialization()));
  }
#if !BUILDFLAG(IS_ANDROID)
  ThemeServiceFactory::GetForProfile(profile_->GetOriginalProfile())
      ->RemoveObserver(this);
#endif

  if (agent_host_.get()) {
    agent_host_->DetachClient(this);
  }

  for (IndexingJobsMap::const_iterator jobs_it(indexing_jobs_.begin());
       jobs_it != indexing_jobs_.end(); ++jobs_it) {
    jobs_it->second->Stop();
  }
  indexing_jobs_.clear();
  SetDevicesUpdatesEnabled(false);

  // Remove self from global list.
  DevToolsUIBindingsList& instances =
      DevToolsUIBindings::GetDevToolsUIBindings();
  auto it = std::ranges::find(instances, this);
  CHECK(it != instances.end());
  instances.erase(it);
}

// content::DevToolsFrontendHost::Delegate implementation ---------------------
void DevToolsUIBindings::HandleMessageFromDevToolsFrontend(
    base::DictValue message) {
  if (!frontend_host_) {
    return;
  }
  const std::string* method = message.FindString(kFrontendHostMethod);
  base::Value* params = message.Find(kFrontendHostParams);
  if (!method || (params && !params->is_list())) {
    LOG(ERROR) << "Invalid message was sent to embedder: " << message;
    return;
  }
  int id = message.FindInt(kFrontendHostId).value_or(0);
  base::ListValue params_list;
  if (params) {
    params_list = std::move(*params).TakeList();
  }
  embedder_message_dispatcher_->Dispatch(
      base::BindOnce(&DevToolsUIBindings::SendMessageAck,
                     weak_factory_.GetWeakPtr(), id),
      *method, params_list);
}

// content::DevToolsAgentHostClient implementation --------------------------
// There is a sibling implementation of DevToolsAgentHostClient in
//   content/shell/browser/shell_devtools_bindings.cc
// that is used in layout tests, which only use content_shell.
// The two implementations needs to be kept in sync wrt. the interface they
// provide to the DevTools front-end.

void DevToolsUIBindings::DispatchProtocolMessage(
    content::DevToolsAgentHost* agent_host,
    base::span<const uint8_t> message) {
  CHECK(agent_host == agent_host_.get(), base::NotFatalUntil::M161);
  if (!frontend_host_) {
    return;
  }

  std::string_view message_sp(reinterpret_cast<const char*>(message.data()),
                              message.size());
  if (message_sp.length() < kMaxMessageChunkSize) {
    CallClientMethod("DevToolsAPI", "dispatchMessage", base::Value(message_sp));
    return;
  }

  for (size_t pos = 0; pos < message_sp.length(); pos += kMaxMessageChunkSize) {
    base::Value message_value(message_sp.substr(pos, kMaxMessageChunkSize));
    if (pos == 0) {
      CallClientMethod("DevToolsAPI", "dispatchMessageChunk",
                       std::move(message_value),
                       base::Value(static_cast<int>(message_sp.length())));

    } else {
      CallClientMethod("DevToolsAPI", "dispatchMessageChunk",
                       std::move(message_value));
    }
  }
}

void DevToolsUIBindings::AgentHostClosed(
    content::DevToolsAgentHost* agent_host) {
  CHECK(agent_host == agent_host_.get(), base::NotFatalUntil::M161);
  agent_host_.reset();
  delegate_->InspectedContentsClosing();
}

bool DevToolsUIBindings::MayWriteLocalFiles() {
  // Do not allow local file system access via the front-end on Chrome OS.
#if BUILDFLAG(IS_CHROMEOS)
  return false;
#else
  return true;
#endif
}

void DevToolsUIBindings::SendMessageAck(int request_id,
                                        const base::Value* arg) {
  if (arg) {
    CallClientMethod("DevToolsAPI", "embedderMessageAck",
                     base::Value(request_id), arg->Clone());
  } else {
    CallClientMethod("DevToolsAPI", "embedderMessageAck",
                     base::Value(request_id));
  }
}

void DevToolsUIBindings::InnerAttach() {
  CHECK(agent_host_.get(), base::NotFatalUntil::M161);
  // TODO(dgozman): handle return value of AttachClient.
  agent_host_->AttachClient(this);
}

// DevToolsEmbedderMessageDispatcher::Delegate implementation -----------------

bool DevToolsUIBindings::IsLocalFrontend() const {
  return is_local_frontend_;
}

void DevToolsUIBindings::ActivateWindow() {
  delegate_->ActivateWindow();
}

void DevToolsUIBindings::CloseWindow() {
  delegate_->CloseWindow();
}

void DevToolsUIBindings::LoadCompleted() {
  FrontendLoaded();

#if BUILDFLAG(IS_ANDROID)
  // On Android we don't support showing menus with custom menu info provided
  // by blink::ContextMenuProvider. Use the soft menu to work around it.
  CallClientMethod("DevToolsAPI", "setUseSoftMenu", base::Value(true));
#endif  // BUILDFLAG(IS_ANDROID)
}

void DevToolsUIBindings::SetInspectedPageBounds(const gfx::Rect& rect) {
  delegate_->SetInspectedPageBounds(rect);
}

void DevToolsUIBindings::SetIsDocked(DispatchCallback callback,
                                     bool dock_requested) {
  delegate_->SetIsDocked(dock_requested);
  std::move(callback).Run(nullptr);
}

void DevToolsUIBindings::HandleAidaRequestError(
    DispatchCallback callback,
    std::variant<network::ResourceRequest, std::string>
        resource_request_or_error) {
  base::DictValue response_dict;
  response_dict.Set("response",
                    std::get<std::string>(resource_request_or_error));
  auto response_value = base::Value(std::move(response_dict));
  std::move(callback).Run(&response_value);
}

void DevToolsUIBindings::OnAidaConversationRequest(
    DispatchCallback callback,
    int stream_id,
    const std::string& request,
    base::TimeDelta delay,
    std::variant<network::ResourceRequest, std::string>
        resource_request_or_error) {
  if (std::holds_alternative<std::string>(resource_request_or_error)) {
    HandleAidaRequestError(std::move(callback),
                           std::move(resource_request_or_error));
    return;
  }
  DevToolsUIBindings::NetworkResourceLoader::URLLoaderFactoryHolder
      url_loader_factory;
  url_loader_factory = profile_->GetDefaultStoragePartition()
                           ->GetURLLoaderFactoryForBrowserProcess();
  auto resource_request =
      std::get<network::ResourceRequest>(resource_request_or_error);
  resource_request.url = GURL(AidaClient::kDoConversationUrl);
  // Set a maximum timeout value, individual features may send a shorter timeout
  // in the DevTools repo.
  base::TimeDelta timeout = base::Seconds(120);
  auto response_handler_callback = base::BindOnce(
      &DevToolsUIBindings::OnAidaConversationResponse, base::Unretained(this),
      std::move(callback), stream_id, request, delay, resource_request);
  NetworkResourceLoader::Create(
      stream_id, this, resource_request,
      AidaServiceHandler::TrafficAnnotation(), std::move(url_loader_factory),
      std::move(response_handler_callback), delay, std::move(request), timeout);
}

void DevToolsUIBindings::OnAidaRequest(
    const GURL& url,
    const std::string& response_histogram_name,
    DispatchCallback callback,
    const std::string& request,
    std::variant<network::ResourceRequest, std::string>
        resource_request_or_error) {
  if (std::holds_alternative<std::string>(resource_request_or_error)) {
    HandleAidaRequestError(std::move(callback),
                           std::move(resource_request_or_error));
    return;
  }
  auto url_loader_factory = profile_->GetDefaultStoragePartition()
                                ->GetURLLoaderFactoryForBrowserProcess();
  auto resource_request = std::make_unique<network::ResourceRequest>(
      std::get<network::ResourceRequest>(resource_request_or_error));
  resource_request->url = url;
  auto simple_url_loader = network::SimpleURLLoader::Create(
      std::move(resource_request), AidaServiceHandler::TrafficAnnotation());
  simple_url_loader->AttachStringForUpload(request);

  network::SimpleURLLoader* simple_url_loader_ptr = simple_url_loader.get();
  simple_url_loader_ptr->DownloadToString(
      url_loader_factory.get(),
      base::BindOnce(&DevToolsUIBindings::OnAidaResponse,
                     base::Unretained(this), response_histogram_name,
                     std::move(callback), std::move(simple_url_loader),
                     base::TimeTicks::Now()),
      network::SimpleURLLoader::kMaxBoundedStringDownloadSize);
}

void DevToolsUIBindings::OnAidaConversationResponse(
    DispatchCallback callback,
    int stream_id,
    const std::string request,
    base::TimeDelta delay,
    std::variant<network::ResourceRequest, std::string>
        resource_request_or_error,
    const base::Value* response) {
  int response_code =
      response->is_dict()
          ? response->GetDict().FindInt("statusCode").value_or(0)
          : 0;

  if (response_code >= 500 || response_code == net::HTTP_TOO_MANY_REQUESTS) {
    OnAidaConversationRequest(
        std::move(callback), stream_id, request,
        NetworkResourceLoader::GetNextExponentialBackoffDelay(delay),
        resource_request_or_error);
  } else if (response_code == net::HTTP_UNAUTHORIZED) {
    aida_client_->RemoveAccessToken();
    aida_client_->PrepareRequestOrFail(base::BindOnce(
        &DevToolsUIBindings::OnAidaConversationRequest, base::Unretained(this),
        std::move(callback), stream_id, request,
        NetworkResourceLoader::GetNextExponentialBackoffDelay(delay)));
  } else {
    std::move(callback).Run(response);
  }
}

void DevToolsUIBindings::OnAidaResponse(
    const std::string& histogram_name,
    DispatchCallback callback,
    std::unique_ptr<network::SimpleURLLoader> simple_url_loader,
    base::TimeTicks start_time,
    std::optional<std::string> response_body) {
  int response_code = -1;
  if (simple_url_loader->ResponseInfo() &&
      simple_url_loader->ResponseInfo()->headers) {
    response_code = simple_url_loader->ResponseInfo()->headers->response_code();
  }
  if (response_code != net::HTTP_OK) {
    base::DictValue error_dict;
    error_dict.Set("error", "Got error response from AIDA");
    error_dict.Set("detail", response_body.value_or(""));
    auto error = base::Value(std::move(error_dict));
    std::move(callback).Run(&error);
    return;
  }

  base::DictValue response_dict;
  response_dict.Set("response", response_body.value_or(""));
  auto response = base::Value(std::move(response_dict));
  base::UmaHistogramTimes(histogram_name, base::TimeTicks::Now() - start_time);
  std::move(callback).Run(&response);
}

void DevToolsUIBindings::DispatchHttpRequest(
    DispatchCallback callback,
    const DevToolsDispatchHttpRequestParams& params) {
  if (params.stream_id.has_value()) {
    int stream_id = *params.stream_id;
    auto stream_writer = base::BindRepeating(
        [](base::WeakPtr<DevToolsUIBindings> bindings, int stream_id,
           std::string_view chunk) {
          if (!bindings) {
            return;
          }
          StreamWrite(bindings.get(), stream_id, chunk);
        },
        weak_factory_.GetWeakPtr(), stream_id);

    http_service_registry_->RequestAsStream(
        profile_, params, std::move(stream_writer),
        base::BindOnce(&DevToolsUIBindings::OnHttpRequestPerformed,
                       weak_factory_.GetWeakPtr(), std::move(callback)));
    return;
  }

  http_service_registry_->Request(
      profile_, params,
      base::BindOnce(&DevToolsUIBindings::OnHttpRequestPerformed,
                     weak_factory_.GetWeakPtr(), std::move(callback)));
}

void DevToolsUIBindings::OnHttpRequestPerformed(
    DispatchCallback callback,
    std::unique_ptr<DevToolsHttpServiceHandler::Result> result) {
  base::DictValue response_dict;
  using Error = DevToolsHttpServiceHandler::Result::Error;
  switch (result->error) {
    case Error::kNone:
      response_dict.Set("response", result->response_body.value_or(""));
      response_dict.Set("statusCode", result->http_status);
      break;
    case Error::kServiceNotFound:
      response_dict.Set("error", "Service not found");
      break;
    case Error::kAccessDenied:
      response_dict.Set("error", "Disallowed path, method, or header");
      break;
    case Error::kValidationFailed:
      response_dict.Set("error", "Request validation failed");
      break;
    case Error::kTokenFetchFailed:
      response_dict.Set("error", "Token fetch error");
      response_dict.Set("detail", result->error_detail);
      break;
    case Error::kNetworkError:
    case Error::kHttpError:
      response_dict.Set("error", "Request failed");
      response_dict.Set("detail", result->response_body.value_or(""));
      response_dict.Set("netError", result->net_error);
      response_dict.Set("netErrorName", net::ErrorToString(result->net_error));
      response_dict.Set("statusCode", result->http_status);
      break;
  }
  auto response = base::Value(std::move(response_dict));
  std::move(callback).Run(&response);
}

void DevToolsUIBindings::InspectElementCompleted() {
  delegate_->InspectElementCompleted();
}

void DevToolsUIBindings::InspectedURLChanged(const std::string& url) {
  content::NavigationController& controller = web_contents()->GetController();
  content::NavigationEntry* entry = controller.GetActiveEntry();

  const std::string kHttpPrefix = "http://";
  const std::string kHttpsPrefix = "https://";
  const std::string simplified_url =
      base::StartsWith(url, kHttpsPrefix, base::CompareCase::SENSITIVE)
          ? url.substr(kHttpsPrefix.length())
      : base::StartsWith(url, kHttpPrefix, base::CompareCase::SENSITIVE)
          ? url.substr(kHttpPrefix.length())
          : url;
  // DevTools UI is not localized.
  web_contents()->UpdateTitleForEntry(
      entry, base::UTF8ToUTF16(
                 base::StringPrintf(kTitleFormat, simplified_url.c_str())));
}

void DevToolsUIBindings::LoadNetworkResource(DispatchCallback callback,
                                             const std::string& url,
                                             const std::string& headers,
                                             int stream_id) {
  GURL gurl(url);
  if (!gurl.is_valid()) {
    base::DictValue response_dict;
    response_dict.Set("statusCode", 404);
    response_dict.Set("urlValid", false);
    auto response = base::Value(std::move(response_dict));
    std::move(callback).Run(&response);
    return;
  }
  // Create traffic annotation tag.
  net::NetworkTrafficAnnotationTag traffic_annotation =
      net::DefineNetworkTrafficAnnotation("devtools_network_resource", R"(
        semantics {
          sender: "Developer Tools"
          description:
            "When user opens Developer Tools, the browser may fetch additional "
            "resources from the network to enrich the debugging experience "
            "(e.g. source map resources)."
          trigger: "User opens Developer Tools to debug a web page."
          data: "Any resources requested by Developer Tools."
          destination: WEBSITE
          internal {
            contacts {
              email: "chrome-devtools@google.com"
            }
          }
          user_data {
            type: WEB_CONTENT
          }
          last_reviewed: "2024-02-09"
        }
        policy {
          cookies_allowed: YES
          cookies_store: "user"
          setting:
            "It's not possible to disable this feature from settings."
          chrome_policy {
            DeveloperToolsAvailability {
              policy_options {mode: MANDATORY}
              DeveloperToolsAvailability: 2
            }
          }
        })");

  network::ResourceRequest resource_request;
  resource_request.url = gurl;
  resource_request.headers.AddHeadersFromString(headers);

  content::WebContents* target_tab = delegate_->GetInspectedWebContents();
  if (target_tab) {
    const url::Origin& inspected_origin =
        target_tab->GetPrimaryMainFrame()->GetLastCommittedOrigin();
    resource_request.request_initiator = inspected_origin;
    resource_request.site_for_cookies =
        net::SiteForCookies::FromOrigin(inspected_origin);
  }

  NetworkResourceLoader::URLLoaderFactoryHolder url_loader_factory;
  if (gurl.SchemeIsFile()) {
    if (!is_local_frontend_) {
      if (!base::CommandLine::ForCurrentProcess()->HasSwitch(
              switches::kAllowUnsafeDevToolsRemoteFileLoading)) {
        base::DictValue response_dict;
        response_dict.Set("statusCode", 403);
        response_dict.Set("netError", net::ERR_ACCESS_DENIED);
        response_dict.Set("netErrorName",
                          net::ErrorToString(net::ERR_ACCESS_DENIED));
        response_dict.Set(
            "messageOverride",
            "Local file loading is restricted for remote DevTools. Use "
            "--allow-unsafe-devtools-remote-file-loading to enable it.");
        auto response = base::Value(std::move(response_dict));
        std::move(callback).Run(&response);
        return;
      }
    }

    mojo::PendingRemote<network::mojom::URLLoaderFactory> pending_remote =
        content::CreateFileURLLoaderFactory(
            profile_->GetPath(), nullptr /* shared_cors_origin_access_list */);
    url_loader_factory = network::SharedURLLoaderFactory::Create(
        std::make_unique<network::WrapperPendingSharedURLLoaderFactory>(
            std::move(pending_remote)));
  } else if (content::HasWebUIScheme(gurl)) {
#if defined(NDEBUG)
    // In release builds, allow files from the chrome://, devtools:// and
    // chrome-untrusted:// schemes if a custom devtools front-end was specified.
    const base::CommandLine* cmd_line = base::CommandLine::ForCurrentProcess();
    const bool allow_web_ui_scheme =
        cmd_line->HasSwitch(switches::kCustomDevtoolsFrontend);
#else
    // In debug builds, always allow retrieving files from the chrome://,
    // devtools:// and chrome-untrusted:// schemes.
    const bool allow_web_ui_scheme = true;
#endif
    // Only allow retrieval if the scheme of the file is the same as the
    // top-level frame of the inspected page.
    // TODO(sigurds): Track which frame triggered the load, match schemes to the
    // committed URL of that frame, and use the loader associated with that
    // frame to allow nested frames with different schemes to load files.
    if (allow_web_ui_scheme && target_tab &&
        target_tab->GetLastCommittedURL().GetScheme() == gurl.GetScheme()) {
      std::vector<std::string> allowed_webui_hosts;
      content::RenderFrameHost* frame_host =
          web_contents()->GetPrimaryMainFrame();

      mojo::PendingRemote<network::mojom::URLLoaderFactory> pending_remote =
          content::CreateWebUIURLLoaderFactoryWithoutOriginLock(
              content::WebUIURLLoaderFactoryPasskey::GetPassKey(), frame_host,
              target_tab->GetLastCommittedURL().GetScheme(),
              std::move(allowed_webui_hosts));
      url_loader_factory = network::SharedURLLoaderFactory::Create(
          std::make_unique<network::WrapperPendingSharedURLLoaderFactory>(
              std::move(pending_remote)));
    } else {
      base::DictValue response_dict;
      response_dict.Set("schemeSupported", false);
      response_dict.Set("statusCode", 403);
      auto response = base::Value(std::move(response_dict));
      std::move(callback).Run(&response);
      return;
    }
  } else {
    if (target_tab) {
      auto* partition =
          target_tab->GetPrimaryMainFrame()->GetStoragePartition();
      url_loader_factory = partition->GetURLLoaderFactoryForBrowserProcess();
    } else {
      base::DictValue response_dict;
      response_dict.Set("statusCode", 409);
      auto response = base::Value(std::move(response_dict));
      std::move(callback).Run(&response);
      return;
    }
  }

  NetworkResourceLoader::Create(
      stream_id, this, resource_request, traffic_annotation,
      std::move(url_loader_factory), std::move(callback));
}

void DevToolsUIBindings::OpenInNewTab(
    const std::string& url,
    const std::optional<std::string>& initiator_id) {
  GURL gurl(url);
  // Hardening: Verify that the frontend renderer is allowed to request this URL.
  content::ChildProcessSecurityPolicy* policy =
      content::ChildProcessSecurityPolicy::GetInstance();
  bool can_request =
      web_contents_ && web_contents_->GetPrimaryMainFrame() &&
      policy->CanRequestURL(
          web_contents_->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID(),
          gurl);

  if (can_request && !gurl.SchemeIsHTTPOrHTTPS() &&
      !policy->IsWebSafeScheme(gurl.GetScheme()) &&
      !blink::IsValidCustomHandlerScheme(
          gurl.scheme(), blink::ProtocolHandlerSecurityLevel::kStrict)) {
    can_request = false;
  }

  if (!can_request) {
    gurl = GURL(url::kAboutBlankURL);
  }

  delegate_->OpenInNewTab(gurl.spec(), initiator_id);
}

void DevToolsUIBindings::OpenSearchResultsInNewTab(const std::string& query) {
  delegate_->OpenSearchResultsInNewTab(query);
}

void DevToolsUIBindings::ShowItemInFolder(const std::string& file_system_path) {
  CHECK(IsValidFrontendURL(web_contents_->GetLastCommittedURL()) &&
        frontend_host_);
  if (!file_helper_.IsFileInFileSystem(file_system_path)) {
    return;
  }
  file_helper_.ShowItemInFolder(file_system_path);
}

void DevToolsUIBindings::SaveToFile(const std::string& url,
                                    const std::string& content,
                                    bool save_as,
                                    bool is_base64) {
  const bool is_remote = !is_local_frontend_;
  if (is_remote) {
    if (pending_remote_save_dialog_) {
      CanceledFileSaveAs(url, /*is_remote=*/false);
      return;
    }
    // Remote frontends may only write to files the user picks in a Save As
    // dialog shown for this save.
    file_helper_.RestrictToUserMediatedSaves();
    pending_remote_save_dialog_ = true;
  }
  file_helper_.Save(
      url, content, save_as, is_base64,
      base::BindOnce(&DevToolsSelectFileDialog::SelectFile, web_contents_,
                     ui::SelectFileDialog::SELECT_SAVEAS_FILE),
      base::BindOnce(&DevToolsUIBindings::FileSavedAs,
                     weak_factory_.GetWeakPtr(), url, is_remote),
      base::BindOnce(&DevToolsUIBindings::CanceledFileSaveAs,
                     weak_factory_.GetWeakPtr(), url, is_remote));
}

void DevToolsUIBindings::AppendToFile(const std::string& url,
                                      const std::string& content) {
  if (!is_local_frontend_) {
    // Drops files saved while the frontend was still local, so that a remote
    // frontend can only append to files the user picked for it.
    file_helper_.RestrictToUserMediatedSaves();
  }
  file_helper_.Append(url, content,
                      base::BindOnce(&DevToolsUIBindings::AppendedTo,
                                     weak_factory_.GetWeakPtr(), url));
}

void DevToolsUIBindings::RequestFileSystems() {
  CHECK(IsValidFrontendURL(web_contents_->GetLastCommittedURL()) &&
        frontend_host_);
  if (!is_local_frontend_) {
    base::ListValue empty_file_systems_value;
    CallClientMethod("DevToolsAPI", "fileSystemsLoaded",
                     base::Value(std::move(empty_file_systems_value)));
    return;
  }
  base::ListValue file_systems_value;
  for (auto const& file_system : file_helper_.GetFileSystems()) {
    file_systems_value.Append(CreateFileSystemValue(file_system));
  }
  CallClientMethod("DevToolsAPI", "fileSystemsLoaded",
                   base::Value(std::move(file_systems_value)));
}

void DevToolsUIBindings::AddFileSystem(const std::string& type) {
  CHECK(IsValidFrontendURL(web_contents_->GetLastCommittedURL()) &&
        frontend_host_);
  if (!is_local_frontend_) {
    FileSystemAdded("Restricted to local DevTools", nullptr);
    return;
  }
  file_helper_.AddFileSystem(
      type,
      base::BindOnce(&DevToolsSelectFileDialog::SelectFile, web_contents_,
                     ui::SelectFileDialog::SELECT_FOLDER),
      base::BindRepeating(&DevToolsUIBindings::HandleDirectoryPermissions,
                          weak_factory_.GetWeakPtr()));
}

void DevToolsUIBindings::RemoveFileSystem(const std::string& file_system_path) {
  CHECK(IsValidFrontendURL(web_contents_->GetLastCommittedURL()) &&
        frontend_host_);
  file_helper_.RemoveFileSystem(file_system_path);
}

void DevToolsUIBindings::UpgradeDraggedFileSystemPermissions(
    const std::string& file_system_url) {
  CHECK(IsValidFrontendURL(web_contents_->GetLastCommittedURL()) &&
        frontend_host_);
  file_helper_.UpgradeDraggedFileSystemPermissions(
      file_system_url,
      base::BindRepeating(&DevToolsUIBindings::HandleDirectoryPermissions,
                          weak_factory_.GetWeakPtr()));
}

void DevToolsUIBindings::ConnectAutomaticFileSystem(
    DispatchCallback callback,
    const std::string& file_system_path,
    const std::string& file_system_uuid,
    bool add_if_missing) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  CHECK(IsValidFrontendURL(web_contents_->GetLastCommittedURL()) &&
        frontend_host_);
  // Ensure that the |file_system_uuid| is indeed a valid UUID.
  base::Uuid uuid = base::Uuid::ParseCaseInsensitive(file_system_uuid);
  if (!uuid.is_valid()) {
    LOG(ERROR) << "Rejecting automatic file system " << file_system_path
               << " with invalid UUID " << file_system_uuid << ".";
    ConnectAutomaticFileSystemDone(std::move(callback), false);
    return;
  }

  // Connecting is asynchronous, so the frontend or inspected page can navigate
  // mid-flight; a different page must not inherit the connection.
  auto can_connect_callback = base::BindRepeating(
      [](base::WeakPtr<DevToolsUIBindings> bindings,
         const std::optional<url::Origin>& expected_origin) {
        return bindings && expected_origin &&
               bindings->IsTrustedLocalFrontend() &&
               GetAllowedAutomaticFileSystemOrigin(
                   bindings->delegate_->GetInspectedWebContents()) ==
                   expected_origin;
      },
      weak_factory_.GetWeakPtr(),
      GetAllowedAutomaticFileSystemOrigin(
          delegate_->GetInspectedWebContents()));

  file_helper_.ConnectAutomaticFileSystem(
      file_system_path, uuid, add_if_missing,
      BindRepeating(&DevToolsUIBindings::HandleDirectoryPermissions,
                    weak_factory_.GetWeakPtr()),
      std::move(can_connect_callback),
      BindOnce(&DevToolsUIBindings::ConnectAutomaticFileSystemDone,
               weak_factory_.GetWeakPtr(), std::move(callback)));
}

void DevToolsUIBindings::ConnectAutomaticFileSystemDone(
    DispatchCallback callback,
    bool success) {
  base::DictValue result_dict;
  result_dict.Set("success", success);
  base::Value result(std::move(result_dict));
  std::move(callback).Run(&result);
}

void DevToolsUIBindings::DisconnectAutomaticFileSystem(
    const std::string& file_system_path) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  CHECK(IsValidFrontendURL(web_contents_->GetLastCommittedURL()) &&
        frontend_host_);
  file_helper_.DisconnectAutomaticFileSystem(file_system_path);
}

void DevToolsUIBindings::IndexPath(
    int index_request_id,
    const std::string& file_system_path,
    const std::string& excluded_folders_message) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  CHECK(IsValidFrontendURL(web_contents_->GetLastCommittedURL()) &&
        frontend_host_);
  if (!is_local_frontend_) {
    IndexingDone(index_request_id, file_system_path);
    return;
  }
  if (!file_helper_.IsFileSystemAdded(file_system_path)) {
    IndexingDone(index_request_id, file_system_path);
    return;
  }
  if (indexing_jobs_.count(index_request_id) != 0) {
    return;
  }
  std::vector<std::string> excluded_folders;
  std::optional<base::Value> parsed_excluded_folders = base::JSONReader::Read(
      excluded_folders_message, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  if (parsed_excluded_folders && parsed_excluded_folders->is_list()) {
    for (const base::Value& folder_path : parsed_excluded_folders->GetList()) {
      if (folder_path.is_string()) {
        excluded_folders.push_back(folder_path.GetString());
      }
    }
  }

  indexing_jobs_[index_request_id] =
      scoped_refptr<DevToolsFileSystemIndexer::FileSystemIndexingJob>(
          file_system_indexer_->IndexPath(
              file_system_path, excluded_folders,
              BindOnce(&DevToolsUIBindings::IndexingTotalWorkCalculated,
                       weak_factory_.GetWeakPtr(), index_request_id,
                       file_system_path),
              BindRepeating(&DevToolsUIBindings::IndexingWorked,
                            weak_factory_.GetWeakPtr(), index_request_id,
                            file_system_path),
              BindOnce(&DevToolsUIBindings::IndexingDone,
                       weak_factory_.GetWeakPtr(), index_request_id,
                       file_system_path)));
}

void DevToolsUIBindings::StopIndexing(int index_request_id) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  auto it = indexing_jobs_.find(index_request_id);
  if (it == indexing_jobs_.end()) {
    return;
  }
  it->second->Stop();
  indexing_jobs_.erase(it);
}

void DevToolsUIBindings::SearchInPath(int search_request_id,
                                      const std::string& file_system_path,
                                      const std::string& query) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  CHECK(IsValidFrontendURL(web_contents_->GetLastCommittedURL()) &&
        frontend_host_);
  if (!is_local_frontend_) {
    SearchCompleted(search_request_id, file_system_path,
                    std::vector<std::string>());
    return;
  }
  if (!file_helper_.IsFileSystemAdded(file_system_path)) {
    SearchCompleted(search_request_id, file_system_path,
                    std::vector<std::string>());
    return;
  }
  file_system_indexer_->SearchInPath(
      file_system_path, query,
      BindOnce(&DevToolsUIBindings::SearchCompleted, weak_factory_.GetWeakPtr(),
               search_request_id, file_system_path));
}

void DevToolsUIBindings::SetWhitelistedShortcuts(const std::string& message) {
  delegate_->SetWhitelistedShortcuts(message);
}

void DevToolsUIBindings::SetEyeDropperActive(bool active) {
  delegate_->SetEyeDropperActive(active);
}

void DevToolsUIBindings::ShowCertificateViewer(const std::string& cert_chain) {
  delegate_->ShowCertificateViewer(cert_chain);
}

void DevToolsUIBindings::ZoomIn() {
  zoom::PageZoom::Zoom(web_contents(), content::PAGE_ZOOM_IN);
}

void DevToolsUIBindings::ZoomOut() {
  zoom::PageZoom::Zoom(web_contents(), content::PAGE_ZOOM_OUT);
}

void DevToolsUIBindings::ResetZoom() {
  zoom::PageZoom::Zoom(web_contents(), content::PAGE_ZOOM_RESET);
}

void DevToolsUIBindings::SetDevicesDiscoveryConfig(
    bool discover_usb_devices,
    bool port_forwarding_enabled,
    const std::string& port_forwarding_config,
    bool network_discovery_enabled,
    const std::string& network_discovery_config) {
  std::optional<base::DictValue> parsed_port_forwarding =
      base::JSONReader::ReadDict(port_forwarding_config,
                                 base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  if (!parsed_port_forwarding) {
    return;
  }
  std::optional<base::ListValue> parsed_network = base::JSONReader::ReadList(
      network_discovery_config, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  if (!parsed_network) {
    return;
  }
  profile_->GetPrefs()->SetBoolean(prefs::kDevToolsDiscoverUsbDevicesEnabled,
                                   discover_usb_devices);
  profile_->GetPrefs()->SetBoolean(prefs::kDevToolsPortForwardingEnabled,
                                   port_forwarding_enabled);
  profile_->GetPrefs()->SetDict(prefs::kDevToolsPortForwardingConfig,
                                *std::move(parsed_port_forwarding));
  profile_->GetPrefs()->SetBoolean(prefs::kDevToolsDiscoverTCPTargetsEnabled,
                                   network_discovery_enabled);
  profile_->GetPrefs()->SetList(prefs::kDevToolsTCPDiscoveryConfig,
                                *std::move(parsed_network));
}

void DevToolsUIBindings::DevicesDiscoveryConfigUpdated() {
  base::DictValue config;
  config.Set(kConfigDiscoverUsbDevices,
             profile_->GetPrefs()
                 ->FindPreference(prefs::kDevToolsDiscoverUsbDevicesEnabled)
                 ->GetValue()
                 ->Clone());
  config.Set(kConfigPortForwardingEnabled,
             profile_->GetPrefs()
                 ->FindPreference(prefs::kDevToolsPortForwardingEnabled)
                 ->GetValue()
                 ->Clone());
  config.Set(kConfigPortForwardingConfig,
             profile_->GetPrefs()
                 ->FindPreference(prefs::kDevToolsPortForwardingConfig)
                 ->GetValue()
                 ->Clone());
  config.Set(kConfigNetworkDiscoveryEnabled,
             profile_->GetPrefs()
                 ->FindPreference(prefs::kDevToolsDiscoverTCPTargetsEnabled)
                 ->GetValue()
                 ->Clone());
  config.Set(kConfigNetworkDiscoveryConfig,
             profile_->GetPrefs()
                 ->FindPreference(prefs::kDevToolsTCPDiscoveryConfig)
                 ->GetValue()
                 ->Clone());
  CallClientMethod("DevToolsAPI", "devicesDiscoveryConfigChanged",
                   base::Value(std::move(config)));
}

void DevToolsUIBindings::SendPortForwardingStatus(base::Value status) {
  CallClientMethod("DevToolsAPI", "devicesPortForwardingStatusChanged",
                   std::move(status));
}

void DevToolsUIBindings::SetDevicesUpdatesEnabled(bool enabled) {
#if BUILDFLAG(IS_ANDROID)
  NOTIMPLEMENTED();
#else
  if (devices_updates_enabled_ == enabled) {
    return;
  }
  devices_updates_enabled_ = enabled;
  if (enabled) {
    remote_targets_handler_ = DevToolsTargetsUIHandler::CreateForAdb(
        base::BindRepeating(&DevToolsUIBindings::DevicesUpdated,
                            base::Unretained(this)),
        profile_);
    pref_change_registrar_.Init(profile_->GetPrefs());
    pref_change_registrar_.Add(
        prefs::kDevToolsDiscoverUsbDevicesEnabled,
        base::BindRepeating(&DevToolsUIBindings::DevicesDiscoveryConfigUpdated,
                            base::Unretained(this)));
    pref_change_registrar_.Add(
        prefs::kDevToolsPortForwardingEnabled,
        base::BindRepeating(&DevToolsUIBindings::DevicesDiscoveryConfigUpdated,
                            base::Unretained(this)));
    pref_change_registrar_.Add(
        prefs::kDevToolsPortForwardingConfig,
        base::BindRepeating(&DevToolsUIBindings::DevicesDiscoveryConfigUpdated,
                            base::Unretained(this)));
    pref_change_registrar_.Add(
        prefs::kDevToolsDiscoverTCPTargetsEnabled,
        base::BindRepeating(&DevToolsUIBindings::DevicesDiscoveryConfigUpdated,
                            base::Unretained(this)));
    pref_change_registrar_.Add(
        prefs::kDevToolsTCPDiscoveryConfig,
        base::BindRepeating(&DevToolsUIBindings::DevicesDiscoveryConfigUpdated,
                            base::Unretained(this)));
    port_status_serializer_ = std::make_unique<PortForwardingStatusSerializer>(
        base::BindRepeating(&DevToolsUIBindings::SendPortForwardingStatus,
                            base::Unretained(this)),
        profile_);
    DevicesDiscoveryConfigUpdated();
  } else {
    remote_targets_handler_.reset();
    port_status_serializer_.reset();
    pref_change_registrar_.RemoveAll();
    SendPortForwardingStatus(base::Value());
  }
#endif
}

void DevToolsUIBindings::OpenRemotePage(const std::string& browser_id,
                                        const std::string& url) {
  if (!remote_targets_handler_) {
    return;
  }
  remote_targets_handler_->Open(browser_id, url);
}

void DevToolsUIBindings::OpenNodeFrontend() {
  delegate_->OpenNodeFrontend();
}

void DevToolsUIBindings::RegisterPreference(const std::string& name,
                                            const RegisterOptions& options) {
  settings_.Register(name, options);
}

void DevToolsUIBindings::GetPreferences(DispatchCallback callback) {
  base::Value settings = base::Value(settings_.Get());
  std::move(callback).Run(&settings);
}

void DevToolsUIBindings::GetPreference(DispatchCallback callback,
                                       const std::string& name) {
  base::Value pref = settings_.Get(name).value_or(base::Value());
  std::move(callback).Run(&pref);
}

void DevToolsUIBindings::SetPreference(const std::string& name,
                                       const std::string& value) {
  settings_.Set(name, value);
}

void DevToolsUIBindings::RemovePreference(const std::string& name) {
  settings_.Remove(name);
}

void DevToolsUIBindings::ClearPreferences() {
  settings_.Clear();
}

void DevToolsUIBindings::GetSyncInformation(DispatchCallback callback) {
  auto result =
      base::Value(DevToolsUIBindings::GetSyncInformationForProfile(profile_));
  std::move(callback).Run(&result);
}

base::DictValue DevToolsUIBindings::GetSyncInformationForProfile(
    Profile* profile) {
  base::DictValue result;
  syncer::SyncService* sync_service =
      SyncServiceFactory::GetForProfile(profile);
  if (!sync_service) {
    result.Set("isSyncActive", false);
    return result;
  }

  result.Set("isSyncActive", true);
  result.Set("arePreferencesSynced", sync_service->GetActiveDataTypes().Has(
                                         syncer::DataType::PREFERENCES));
  result.Set("isSyncPaused", sync_service->GetTransportState() ==
                                 syncer::SyncService::TransportState::PAUSED);

  CoreAccountInfo account_info = sync_service->GetAccountInfo();
  if (account_info.IsEmpty()) {
    return result;
  }

  result.Set("accountEmail", account_info.email);

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  AccountInfo extended_info =
      identity_manager->FindExtendedAccountInfo(account_info);
  gfx::Image account_image = extended_info.GetAvatarImage().value_or(
      ui::ResourceBundle::GetSharedInstance().GetImageNamed(
          profiles::GetPlaceholderAvatarIconResourceID()));
  scoped_refptr<base::RefCountedMemory> png_bytes =
      account_image.As1xPNGBytes();
  if (png_bytes->size() > 0) {
    result.Set("accountImage", base::Base64Encode(*png_bytes));
  }

  if (extended_info.GetFullName().has_value()) {
    result.Set("accountFullName", *extended_info.GetFullName());
  }
  if (extended_info.GetGivenName().has_value()) {
    result.Set("accountGivenName", *extended_info.GetGivenName());
  }

  return result;
}

bool DevToolsUIBindings::GetFeatureStateForDevTools(
    const base::Feature& feature,
    std::string enabled_by_flags,
    std::string disabled_by_flags) {
  bool enabled = base::FeatureList::IsEnabled(feature);
  if (enabled_by_flags.find(feature.name) != std::string::npos) {
    enabled = true;
  }
  if (disabled_by_flags.find(feature.name) != std::string::npos) {
    enabled = false;
  }
  return enabled;
}

// static
base::DictValue DevToolsUIBindings::GetHostConfigDictionary(Profile* profile) {
  base::CommandLine command_line(base::CommandLine::NO_PROGRAM);
#if BUILDFLAG(IS_CHROMEOS)
  PrefService* prefs = profile->GetPrefs();
#else
  PrefService* prefs = g_browser_process->local_state();
#endif
  auto flags_storage =
      std::make_unique<flags_ui::PrefServiceFlagsStorage>(prefs);

  // Read from flags storage and create strings which list enabled and disabled
  // features.
  about_flags::GetCurrentFlagsState()->ConvertFlagsToSwitches(
      flags_storage.get(), &command_line, flags_ui::kAddSentinels,
      "enable-features", "disable-features");
  std::string enabled_by_flags =
      command_line.GetSwitchValueASCII("enable-features");
  std::string disabled_by_flags =
      command_line.GetSwitchValueASCII("disable-features");

  base::DictValue response_dict;

  AidaClient::Availability availability = AidaClient::CanUseAida(profile);

  base::DictValue aida_availability;
  aida_availability.Set("enabled", availability.available);
  aida_availability.Set("blockedByAge", availability.blocked_by_age);
  aida_availability.Set("blockedByEnterprisePolicy",
                        availability.blocked_by_enterprise_policy);
  aida_availability.Set("blockedByGeo", availability.blocked_by_geo);
  aida_availability.Set("disallowLogging", availability.disallow_logging);
  aida_availability.Set("enterprisePolicyValue",
                        static_cast<int>(availability.enterprise_policy_value));
  response_dict.Set("aidaAvailability", std::move(aida_availability));

  version_info::Channel channel = chrome::GetChannel();
  if (channel != version_info::Channel::UNKNOWN) {
    response_dict.Set("channel", version_info::GetChannelString(channel));
  }

  base::DictValue console_insights_dict;
  console_insights_dict.Set(
      "enabled",
      base::FeatureList::IsEnabled(::features::kDevToolsConsoleInsights));
  console_insights_dict.Set("modelId",
                            features::kDevToolsConsoleInsightsModelId.Get());
  console_insights_dict.Set(
      "temperature", features::kDevToolsConsoleInsightsTemperature.Get());
  response_dict.Set("devToolsConsoleInsights",
                    std::move(console_insights_dict));

  if (base::FeatureList::IsEnabled(::features::kDevToolsFreestyler)) {
    base::DictValue freestyler_dict;
    freestyler_dict.Set("enabled", base::FeatureList::IsEnabled(
                                       ::features::kDevToolsFreestyler));
    freestyler_dict.Set("modelId", features::kDevToolsFreestylerModelId.Get());
    freestyler_dict.Set("temperature",
                        features::kDevToolsFreestylerTemperature.Get());
    freestyler_dict.Set("userTier",
                        features::kDevToolsFreestylerUserTier.GetName(
                            features::kDevToolsFreestylerUserTier.Get()));
    freestyler_dict.Set("executionMode",
                        features::kDevToolsFreestylerExecutionMode.GetName(
                            features::kDevToolsFreestylerExecutionMode.Get()));
    freestyler_dict.Set("patching",
                        features::kDevToolsFreestylerPatching.Get());
    freestyler_dict.Set("multimodal",
                        features::kDevToolsFreestylerMultimodal.Get());
    freestyler_dict.Set(
        "multimodalUploadInput",
        features::kDevToolsFreestylerMultimodalUploadInput.Get());
    freestyler_dict.Set("functionCalling",
                        features::kDevToolsFreestylerFunctionCalling.Get());
    response_dict.Set("devToolsFreestyler", std::move(freestyler_dict));
  }

  if (base::FeatureList::IsEnabled(
          ::features::kDevToolsAiAssistanceNetworkAgent)) {
    base::DictValue network_agent_dict;
    network_agent_dict.Set("enabled",
                           base::FeatureList::IsEnabled(
                               ::features::kDevToolsAiAssistanceNetworkAgent));
    network_agent_dict.Set(
        "modelId", features::kDevToolsAiAssistanceNetworkAgentModelId.Get());
    network_agent_dict.Set(
        "temperature",
        features::kDevToolsAiAssistanceNetworkAgentTemperature.Get());
    network_agent_dict.Set(
        "userTier",
        features::kDevToolsAiAssistanceNetworkAgentUserTier.GetName(
            features::kDevToolsAiAssistanceNetworkAgentUserTier.Get()));
    response_dict.Set("devToolsAiAssistanceNetworkAgent",
                      std::move(network_agent_dict));
  }

  if (base::FeatureList::IsEnabled(
          ::features::kDevToolsAiAssistanceAccessibilityAgent)) {
    base::DictValue accessibility_agent_dict;
    accessibility_agent_dict.Set(
        "enabled", base::FeatureList::IsEnabled(
                       ::features::kDevToolsAiAssistanceAccessibilityAgent));
    response_dict.Set("devToolsAiAssistanceAccessibilityAgent",
                      std::move(accessibility_agent_dict));
  }

  response_dict.Set(
      "devToolsAiAssistanceStorageAgent",
      base::DictValue().Set(
          "enabled", base::FeatureList::IsEnabled(
                         ::features::kDevToolsAiAssistanceStorageAgent)));

  if (base::FeatureList::IsEnabled(
          ::features::kDevToolsAiAssistancePerformanceAgent)) {
    base::DictValue ai_assistance_performance_agent_dict;
    ai_assistance_performance_agent_dict.Set(
        "enabled", base::FeatureList::IsEnabled(
                       ::features::kDevToolsAiAssistancePerformanceAgent));
    ai_assistance_performance_agent_dict.Set(
        "modelId",
        features::kDevToolsAiAssistancePerformanceAgentModelId.Get());
    ai_assistance_performance_agent_dict.Set(
        "temperature",
        features::kDevToolsAiAssistancePerformanceAgentTemperature.Get());
    ai_assistance_performance_agent_dict.Set(
        "userTier",
        features::kDevToolsAiAssistancePerformanceAgentUserTier.GetName(
            features::kDevToolsAiAssistancePerformanceAgentUserTier.Get()));
    ai_assistance_performance_agent_dict.Set(
        "insightsEnabled",
        features::kDevToolsAiAssistancePerformanceAgentInsightsEnabled.Get());
    response_dict.Set("devToolsAiAssistancePerformanceAgent",
                      std::move(ai_assistance_performance_agent_dict));
  }

  if (base::FeatureList::IsEnabled(
          ::features::kDevToolsAiAssistanceFileAgent)) {
    base::DictValue ai_assistance_file_agent_dict;
    ai_assistance_file_agent_dict.Set(
        "enabled", base::FeatureList::IsEnabled(
                       ::features::kDevToolsAiAssistanceFileAgent));
    ai_assistance_file_agent_dict.Set(
        "modelId", features::kDevToolsAiAssistanceFileAgentModelId.Get());
    ai_assistance_file_agent_dict.Set(
        "temperature",
        features::kDevToolsAiAssistanceFileAgentTemperature.Get());
    ai_assistance_file_agent_dict.Set(
        "userTier",
        features::kDevToolsAiAssistanceFileAgentUserTier.GetName(
            features::kDevToolsAiAssistanceFileAgentUserTier.Get()));
    response_dict.Set("devToolsAiAssistanceFileAgent",
                      std::move(ai_assistance_file_agent_dict));
  }

  if (base::FeatureList::IsEnabled(::features::kDevToolsAiV2Architecture)) {
    base::DictValue ai_v2_architecture_dict;
    ai_v2_architecture_dict.Set(
        "enabled",
        base::FeatureList::IsEnabled(::features::kDevToolsAiV2Architecture));
    ai_v2_architecture_dict.Set(
        "userTier", features::kDevToolsAiV2ArchitectureUserTier.GetName(
                        features::kDevToolsAiV2ArchitectureUserTier.Get()));
    response_dict.Set("devToolsAiV2Architecture",
                      std::move(ai_v2_architecture_dict));
  } else {
    response_dict.Set("devToolsAiV2Architecture",
                      base::DictValue().Set("enabled", false));
  }

  response_dict.Set(
      "devToolsComments",
      base::DictValue().Set("enabled", base::FeatureList::IsEnabled(
                                           ::features::kDevToolsComments)));

  if (base::FeatureList::IsEnabled(::features::kDevToolsAiCodeCompletion)) {
    base::DictValue ai_code_completion_dict;
    ai_code_completion_dict.Set(
        "enabled",
        base::FeatureList::IsEnabled(::features::kDevToolsAiCodeCompletion));
    ai_code_completion_dict.Set(
        "modelId", features::kDevToolsAiCodeCompletionModelId.Get());
    ai_code_completion_dict.Set(
        "temperature", features::kDevToolsAiCodeCompletionTemperature.Get());
    ai_code_completion_dict.Set(
        "userTier", features::kDevToolsAiCodeCompletionUserTier.GetName(
                        features::kDevToolsAiCodeCompletionUserTier.Get()));
    response_dict.Set("devToolsAiCodeCompletion",
                      std::move(ai_code_completion_dict));
  }

  if (base::FeatureList::IsEnabled(::features::kDevToolsAiCodeGeneration)) {
    base::DictValue ai_code_generation_dict;
    ai_code_generation_dict.Set(
        "enabled",
        base::FeatureList::IsEnabled(::features::kDevToolsAiCodeGeneration));
    ai_code_generation_dict.Set(
        "modelId", features::kDevToolsAiCodeGenerationModelId.Get());
    ai_code_generation_dict.Set(
        "temperature", features::kDevToolsAiCodeGenerationTemperature.Get());
    ai_code_generation_dict.Set(
        "userTier", features::kDevToolsAiCodeGenerationUserTier.GetName(
                        features::kDevToolsAiCodeGenerationUserTier.Get()));
    response_dict.Set("devToolsAiCodeGeneration",
                      std::move(ai_code_generation_dict));
  }

  if (base::FeatureList::IsEnabled(
          ::features::kDevToolsAiCodeCompletionStyles)) {
    base::DictValue ai_code_completion_styles_dict;
    ai_code_completion_styles_dict.Set(
        "enabled", base::FeatureList::IsEnabled(
                       ::features::kDevToolsAiCodeCompletionStyles));
    ai_code_completion_styles_dict.Set(
        "modelId", features::kDevToolsAiCodeCompletionStylesModelId.Get());
    ai_code_completion_styles_dict.Set(
        "temperature",
        features::kDevToolsAiCodeCompletionStylesTemperature.Get());
    ai_code_completion_styles_dict.Set(
        "userTier",
        features::kDevToolsAiCodeCompletionStylesUserTier.GetName(
            features::kDevToolsAiCodeCompletionStylesUserTier.Get()));
    response_dict.Set("devToolsAiCodeCompletionStyles",
                      std::move(ai_code_completion_styles_dict));
  }

  response_dict.Set(
      "devToolsEnableDurableMessages",
      base::DictValue().Set(
          "enabled",
          GetFeatureStateForDevTools(::features::kDevToolsEnableDurableMessages,
                                     enabled_by_flags, disabled_by_flags)));

  base::DictValue devtools_well_known_dict;
  devtools_well_known_dict.Set("enabled", true);
  response_dict.Set("devToolsWellKnown", std::move(devtools_well_known_dict));

  base::DictValue ve_logging_dict;
  ve_logging_dict.Set("enabled", true);
  ve_logging_dict.Set("testing", false);
  response_dict.Set("devToolsVeLogging", std::move(ve_logging_dict));

  response_dict.Set("isOffTheRecord", profile->IsOffTheRecord());
  response_dict.Set("userColorSource", GetUserColorSource(profile));
  if (const std::optional<int> caret_blink_interval_ms =
          GetCaretBlinkIntervalMs(ui::NativeTheme::GetInstanceForNativeUi());
      caret_blink_interval_ms.has_value()) {
    response_dict.Set("caretBlinkInterval", *caret_blink_interval_ms);
  }

  base::DictValue origin_bound_cookies_dict;
  origin_bound_cookies_dict.Set(
      "portBindingEnabled",
      base::FeatureList::IsEnabled(net::features::kEnablePortBoundCookies));
  origin_bound_cookies_dict.Set(
      "schemeBindingEnabled",
      base::FeatureList::IsEnabled(net::features::kEnableSchemeBoundCookies));
  response_dict.Set("devToolsEnableOriginBoundCookies",
                    std::move(origin_bound_cookies_dict));

  if (base::FeatureList::IsEnabled(
          ::features::kDevToolsAnimationStylesInStylesTab)) {
    base::DictValue devtools_animation_styles_in_styles_tab_dict;
    devtools_animation_styles_in_styles_tab_dict.Set(
        "enabled", base::FeatureList::IsEnabled(
                       ::features::kDevToolsAnimationStylesInStylesTab));
    response_dict.Set("devToolsAnimationStylesInStylesTab",
                      std::move(devtools_animation_styles_in_styles_tab_dict));
  }

#if BUILDFLAG(ENABLE_JXL_DECODER)
  const bool jpeg_xl_image_format_enabled =
      base::FeatureList::IsEnabled(blink::features::kJXLImageFormat);
#else
  const bool jpeg_xl_image_format_enabled = false;
#endif
  response_dict.Set(
      "devToolsJpegXlImageFormat",
      base::DictValue().Set("enabled", jpeg_xl_image_format_enabled));

  base::DictValue deep_links_via_extensibility_api_dict;
  deep_links_via_extensibility_api_dict.Set(
      "enabled",
      base::FeatureList::IsEnabled(
          ::blink::features::kEnableDevtoolsDeepLinkViaExtensibilityApi));
  response_dict.Set("devToolsDeepLinksViaExtensibilityApi",
                    std::move(deep_links_via_extensibility_api_dict));

  base::DictValue ai_generated_timeline_labels_dict;
  ai_generated_timeline_labels_dict.Set(
      "enabled", base::FeatureList::IsEnabled(
                     ::features::kDevToolsAiGeneratedTimelineLabels));
  response_dict.Set("devToolsAiGeneratedTimelineLabels",
                    std::move(ai_generated_timeline_labels_dict));

  base::DictValue devtools_force_interest_dict;
  devtools_force_interest_dict.Set(
      "enabled", base::FeatureList::IsEnabled(
                     blink::features::kDevToolsAllowInterestForcing));
  response_dict.Set("devToolsAllowInterestForcing",
                    std::move(devtools_force_interest_dict));

  base::DictValue flexible_layout_dict;
  flexible_layout_dict.Set(
      "verticalDrawerEnabled",
      base::FeatureList::IsEnabled(::features::kDevToolsVerticalDrawer));
  response_dict.Set("devToolsFlexibleLayout", std::move(flexible_layout_dict));

  if (base::FeatureList::IsEnabled(::features::kDevToolsGlobalAiButton)) {
    base::DictValue global_ai_button_dict;
    global_ai_button_dict.Set(
        "enabled",
        base::FeatureList::IsEnabled(::features::kDevToolsGlobalAiButton));
    global_ai_button_dict.Set(
        "promotionEnabled",
        features::kDevToolsGlobalAiButtonPromotionEnabled.Get());
    response_dict.Set("devToolsGlobalAiButton",
                      std::move(global_ai_button_dict));
  }

  // Once the feature is fully launched and the base::Features are enabled by
  // default, this dict can be removed.
  if (base::FeatureList::IsEnabled(::features::kDevToolsGdpProfiles)) {
    base::DictValue gdp_profiles_dict;
    gdp_profiles_dict.Set("enabled", IsDevToolsGdpProfilesSupported());
    gdp_profiles_dict.Set("badgesEnabled",
                          features::kDevToolsGdpProfilesBadgesEnabled.Get());
    gdp_profiles_dict.Set(
        "starterBadgeEnabled",
        features::kDevToolsGdpProfilesStarterBadgeEnabled.Get());
    response_dict.Set("devToolsGdpProfiles", std::move(gdp_profiles_dict));
  }

  response_dict.Set(
      "devToolsUseGcaApi",
      base::DictValue().Set("enabled", base::FeatureList::IsEnabled(
                                           ::features::kDevToolsUseGcaApi)));

  base::DictValue gdp_profiles_availability_dict;
#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  gdp_profiles_availability_dict.Set("enabled",
                                     IsDevToolsGdpProfilesSupported());
#else
  gdp_profiles_availability_dict.Set("enabled", false);
#endif
  gdp_profiles_availability_dict.Set(
      "enterprisePolicyValue",
      profile->GetPrefs()->GetInteger(
          prefs::kDevToolsGoogleDeveloperProgramProfileAvailability));
  response_dict.Set("devToolsGdpProfilesAvailability",
                    std::move(gdp_profiles_availability_dict));

  base::DictValue device_bound_sessions_debugging;
  device_bound_sessions_debugging.Set(
      "enabled",
      base::FeatureList::IsEnabled(features::kDeviceBoundSessionsDevTools));
  response_dict.Set("deviceBoundSessionsDebugging",
                    std::move(device_bound_sessions_debugging));

  if (base::FeatureList::IsEnabled(
          ::features::kDevToolsAiAssistanceContextSelectionAgent)) {
    base::DictValue devtools_context_selection_agent;
    devtools_context_selection_agent.Set(
        "enabled", base::FeatureList::IsEnabled(
                       ::features::kDevToolsAiAssistanceContextSelectionAgent));
    response_dict.Set("devToolsAiAssistanceContextSelectionAgent",
                      std::move(devtools_context_selection_agent));
  }

  base::DictValue console_insights_teasers_dict;
  console_insights_teasers_dict.Set(
      "enabled", base::FeatureList::IsEnabled(
                     ::features::kDevToolsConsoleInsightsTeasers));
  console_insights_teasers_dict.Set(
      "allowWithoutGpu",
      features::kDevToolsConsoleInsightsTeasersAllowWithoutGpu.Get());
  response_dict.Set("devToolsConsoleInsightsTeasers",
                    std::move(console_insights_teasers_dict));

  response_dict.Set("devToolsProtocolMonitor",
                    base::DictValue().Set(
                        "enabled", GetFeatureStateForDevTools(
                                       ::features::kDevToolsProtocolMonitor,
                                       enabled_by_flags, disabled_by_flags)));

  response_dict.Set("devToolsGeminiRebranding",
                    base::DictValue().Set(
                        "enabled", base::FeatureList::IsEnabled(
                                       ::features::kDevToolsGeminiRebranding)));

  response_dict.Set("devToolsAdsPanel",
                    base::DictValue().Set(
                        "enabled", base::FeatureList::IsEnabled(
                                       blink::features::kDevToolsAdsPanel)));

  response_dict.Set("devToolsPlusButton",
                    base::DictValue().Set(
                        "enabled", GetFeatureStateForDevTools(
                                       ::features::kDevToolsPlusButton,
                                       enabled_by_flags, disabled_by_flags)));

  response_dict.Set(
      "devToolsInstrumentationBreakpoints",
      base::DictValue().Set(
          "enabled", GetFeatureStateForDevTools(
                         ::features::kDevToolsInstrumentationBreakpoints,
                         enabled_by_flags, disabled_by_flags)));

  response_dict.Set(
      "devToolsSourceMapScopesInSourcesPanel",
      base::DictValue().Set(
          "enabled",
          GetFeatureStateForDevTools(
              ::features::kDevToolsSourceMapScopesInSourcesPanel,
              enabled_by_flags, disabled_by_flags)));

  response_dict.Set("devToolsAriaLiveRecording",
                    base::DictValue().Set(
                        "enabled", GetFeatureStateForDevTools(
                                       ::features::kDevToolsAriaLiveRecording,
                                       enabled_by_flags, disabled_by_flags)));

  response_dict.Set(
      "devToolsMobileSafeAreaEmulation",
      base::DictValue().Set("enabled",
                            GetFeatureStateForDevTools(
                                ::features::kDevToolsMobileSafeAreaEmulation,
                                enabled_by_flags, disabled_by_flags)));

  response_dict.Set(
      "devToolsNetworkBackendLinking",
      base::DictValue().Set(
          "enabled",
          GetFeatureStateForDevTools(::features::kDevToolsNetworkBackendLinking,
                                     enabled_by_flags, disabled_by_flags)));

  response_dict.Set(
      "devToolsPrivateVerificationTokens",
      base::DictValue().Set(
          "enabled", base::FeatureList::IsEnabled(
                         net::features::kEnablePrivateVerificationTokens)));

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  // We check AreExtensionsOnExtensionURLsAllowed() here because this is used to
  // restrict access to chrome-extension:// URLs, and that helper covers both
  // --extensions-on-extension-urls and the legacy --extensions-on-chrome-urls
  // behavior.
  response_dict.Set(
      "extensionsOnChromeUrls",
      base::DictValue().Set(
          "enabled",
          extensions::switches::AreExtensionsOnExtensionURLsAllowed()));
#endif

  response_dict.Set(
      "devToolsAiNaturalLanguageInterface",
      base::DictValue().Set(
          "enabled", base::FeatureList::IsEnabled(
                         ::features::kDevToolsAiNaturalLanguageInterface)));

  response_dict.Set(
      "devToolsAiAssistanceFirstPromptConsent",
      base::DictValue().Set(
          "enabled", base::FeatureList::IsEnabled(
                         ::features::kDevToolsAiAssistanceFirstPromptConsent)));

  response_dict.Set(
      "devToolsAiAssistanceWebMcp",
      base::DictValue().Set("enabled",
                            base::FeatureList::IsEnabled(
                                ::features::kDevToolsAiAssistanceWebMcp)));

  return response_dict;
}

void DevToolsUIBindings::GetHostConfig(DispatchCallback callback) {
  base::DictValue config = GetHostConfigDictionary(profile_);
  if (std::optional<int> caret_blink_interval_ms =
          config.FindInt("caretBlinkInterval")) {
    last_sent_caret_blink_interval_ms_ = *caret_blink_interval_ms;
  }
  last_sent_host_config_ = config.Clone();
  base::Value response(std::move(config));
  std::move(callback).Run(&response);
}

void DevToolsUIBindings::Reattach(DispatchCallback callback) {
  if (agent_host_.get()) {
    agent_host_->DetachClient(this);
    InnerAttach();
  }
  std::move(callback).Run(nullptr);
}

void DevToolsUIBindings::ReadyForTest() {
  delegate_->ReadyForTest();
}

void DevToolsUIBindings::ConnectionReady() {
  delegate_->ConnectionReady();
}

void DevToolsUIBindings::SetOpenNewWindowForPopups(bool value) {
  delegate_->SetOpenNewWindowForPopups(value);
}

void DevToolsUIBindings::DispatchProtocolMessageFromDevToolsFrontend(
    const std::string& message) {
  if (!agent_host_) {
    return;
  }
  agent_host_->DispatchProtocolMessage(this, base::as_byte_span(message));
}

void DevToolsUIBindings::SetHttpServiceRegistryForTesting(
    std::unique_ptr<DevToolsHttpServiceRegistry> service_registry) {
  http_service_registry_ = std::move(service_registry);
}

void DevToolsUIBindings::RecordCountHistogram(const std::string& name,
                                              int sample,
                                              int min,
                                              int exclusive_max,
                                              int buckets) {
  if (!frontend_host_) {
    return;
  }

  // DevTools previously would crash if histogram counts didn't make sense.
  // We've changed this to a DCHECK and instead clamp the value for counts,
  // because it doesn't really make sense to crash if the histogram is out
  // of range.
  CHECK_GE(sample, min, base::NotFatalUntil::M161);
  // TODO(crbug.com/572218538): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK_LT(sample, exclusive_max);

  if (sample < min) {
    sample = 0;
  } else if (sample >= exclusive_max) {
    sample = exclusive_max - 1;
  }

  base::UmaHistogramCustomCounts(name, sample, min, exclusive_max, buckets);
}

void DevToolsUIBindings::RecordEnumeratedHistogram(const std::string& name,
                                                   int sample,
                                                   int boundary_value) {
  if (!frontend_host_) {
    return;
  }

  CHECK_GE(boundary_value, 0, base::NotFatalUntil::M161);
  CHECK_LT(boundary_value, 1000, base::NotFatalUntil::M161);
  CHECK_GE(sample, 0, base::NotFatalUntil::M161);
  CHECK_LT(sample, boundary_value, base::NotFatalUntil::M161);
  if (!(boundary_value >= 0 && boundary_value <= 1000 && sample >= 0 &&
        sample < boundary_value)) {
    // We should have DCHECK'd in debug builds; for release builds, if we're
    // out of range, just omit the histogram
    return;
  }

  const std::string kDevToolsHistogramPrefix = "DevTools.";
  CHECK_EQ(name.compare(0, kDevToolsHistogramPrefix.size(),
                        kDevToolsHistogramPrefix),
           0, base::NotFatalUntil::M161);
  base::UmaHistogramExactLinear(name, sample, boundary_value);
}

void DevToolsUIBindings::RecordPerformanceHistogram(const std::string& name,
                                                    double duration) {
  if (!frontend_host_) {
    return;
  }
  if (duration < 0) {
    return;
  }
  // Use histogram_functions.h instead of macros as the name comes from the
  // DevTools frontend javascript and so will always have the same call site.
  base::TimeDelta delta = base::Milliseconds(duration);
  base::UmaHistogramTimes(name, delta);
}

void DevToolsUIBindings::RecordPerformanceHistogramMedium(
    const std::string& name,
    double duration) {
  if (!frontend_host_) {
    return;
  }
  if (duration < 0) {
    return;
  }
  // Use histogram_functions.h instead of macros as the name comes from the
  // DevTools frontend javascript and so will always have the same call site.
  base::TimeDelta delta = base::Milliseconds(duration);
  base::UmaHistogramMediumTimes(name, delta);
}

void DevToolsUIBindings::RecordUserMetricsAction(const std::string& name) {
  if (!frontend_host_) {
    return;
  }
  // Use RecordComputedAction instead of RecordAction as the name comes from
  // DevTools frontend javascript and so will always have the same call site.
  base::RecordComputedAction(name);
}

void DevToolsUIBindings::RecordNewBadgeUsage(const std::string& feature_name) {
#if BUILDFLAG(IS_ANDROID)
  NOTIMPLEMENTED();
#else

  auto* user_education_service =
      UserEducationServiceFactory::GetForBrowserContext(profile_);
  if (!user_education_service ||
      !user_education_service->new_badge_registry()) {
    return;
  }

  const base::Feature* feature_to_register = nullptr;
  for (const auto& [feature, spec] :
       user_education_service->new_badge_registry()->feature_data()) {
    if (feature_name == feature->name) {
      feature_to_register = feature;
      break;
    }
  }

  if (feature_to_register) {
    UserEducationService::MaybeNotifyNewBadgeFeatureUsed(
        web_contents()->GetBrowserContext(), *feature_to_register);
  }
#endif
}

// static
void DevToolsUIBindings::SetChromeFlagInternal(Profile* profile,
                                               const std::string& flag_name,
                                               bool value) {
#if BUILDFLAG(IS_CHROMEOS)
  PrefService* prefs = profile->GetPrefs();
#else
  PrefService* prefs = g_browser_process->local_state();
#endif
  auto flags_storage =
      std::make_unique<flags_ui::PrefServiceFlagsStorage>(prefs);

  if (!about_flags::GetCurrentFlagsState()->FindFeatureEntryByName(flag_name)) {
    return;
  }

  // The feature entry for a base::Feature has 3 states:
  // Default (0), Enabled (1), and Disabled (2).
  // Its internal name is constructed as:
  // name-of-experiment + kMultiSeparator + state.
  // See also the documentation in components/webui/flags/feature_entry.h.
  const std::string internal_flag_name =
      flag_name + flags_ui::kMultiSeparatorChar + (value ? "1" : "2");
  about_flags::SetFeatureEntryEnabled(flags_storage.get(), internal_flag_name,
                                      true);
}

void DevToolsUIBindings::SetChromeFlag(const std::string& flag_name,
                                       bool value) {
  SetChromeFlagInternal(profile_, flag_name, value);
}

void DevToolsUIBindings::RequestRestart() {
  chrome::AttemptRestart(chrome::RestartReason::kConfigurationChanged);
}

void DevToolsUIBindings::MaybeStartLogging() {
  if (session_id_for_logging_.is_empty()) {
    session_id_for_logging_ = base::UnguessableToken::Create();
    session_start_time_ = base::TimeTicks::Now();
    base::DictValue sync_info = GetSyncInformationForProfile(profile_);
    int64_t session_tags = 0;
    bool is_signed_in = sync_info.FindStr("accountEmail").has_value() &&
                        !sync_info.FindBool("isSyncPaused").value_or(false);
    if (is_signed_in) {
      session_tags |= SessionTags::kUserSignedIn;
    }
    int gen_ai_settings =
        profile_->GetPrefs()->GetInteger(prefs::kDevToolsGenAiSettings);
    if (gen_ai_settings ==
        static_cast<int>(DevToolsGenAiEnterprisePolicyValue::kDisable)) {
      session_tags |= SessionTags::kDevToolsGetAiEnterprisePolicyDisabled;
    }
    if (gen_ai_settings ==
        static_cast<int>(
            DevToolsGenAiEnterprisePolicyValue::kAllowWithoutLogging)) {
      session_tags |=
          SessionTags::kDevToolsGetAiEnterprisePolicyAllowWithoutLogging;
    }
    bool remote_debugging_enabled =
        g_browser_process->local_state()->GetBoolean(
            prefs::kDevToolsRemoteDebuggingAllowed);
    if (!remote_debugging_enabled) {
      session_tags |= SessionTags::kDevToolsRemoteDebuggingDisabled;
    }

    // Log the frontend location explicitly
    GURL frontend_url = web_contents_->GetVisibleURL();
    DevToolsFrontendLocation location =
        IsLocalDevToolsFrontendURL(frontend_url)
            ? DevToolsFrontendLocation::kLocal
            : DevToolsFrontendLocation::kRemote;
    base::UmaHistogramEnumeration("DevTools.FrontendLocation", location);

    metrics::structured::StructuredMetricsClient::Record(
        metrics::structured::events::v2::dev_tools::SessionStart()
            .SetTags(session_tags)
            .SetTrigger(delegate_->GetOpenedByForLogging())
            .SetDockSide(delegate_->GetDockStateForLogging())
            .SetSessionId(session_id_for_logging_.GetLowForSerialization())
            .SetIsSignedIn(is_signed_in));
  }
}

base::TimeDelta DevToolsUIBindings::GetTimeSinceSessionStart() {
  return base::TimeTicks::Now() - session_start_time_;
}

void DevToolsUIBindings::RecordImpression(const ImpressionEvent& event) {
  MaybeStartLogging();
  for (const auto& ve : event.impressions) {
    metrics::structured::StructuredMetricsClient::Record(
        metrics::structured::events::v2::dev_tools::Impression()
            .SetVeId(ve.id)
            .SetVeType(ve.type)
            .SetVeParent(ve.parent)
            .SetVeContext(ve.context)
            .SetWidth(ve.width)
            .SetHeight(ve.height)
            .SetTimeSinceSessionStart(
                GetTimeSinceSessionStart().InMilliseconds())
            .SetSessionId(session_id_for_logging_.GetLowForSerialization()));
  }
}

void DevToolsUIBindings::RecordResize(const ResizeEvent& event) {
  MaybeStartLogging();
  metrics::structured::StructuredMetricsClient::Record(
      metrics::structured::events::v2::dev_tools::Resize()
          .SetVeId(event.veid)
          .SetWidth(event.width)
          .SetHeight(event.height)
          .SetTimeSinceSessionStart(GetTimeSinceSessionStart().InMilliseconds())
          .SetSessionId(session_id_for_logging_.GetLowForSerialization()));
}

void DevToolsUIBindings::RecordClick(const ClickEvent& event) {
  MaybeStartLogging();
  metrics::structured::StructuredMetricsClient::Record(
      metrics::structured::events::v2::dev_tools::Click()
          .SetVeId(event.veid)
          .SetMouseButton(event.mouse_button)
          .SetDoubleClick(event.double_click)
          .SetContext(event.context)
          .SetTimeSinceSessionStart(GetTimeSinceSessionStart().InMilliseconds())
          .SetSessionId(session_id_for_logging_.GetLowForSerialization()));
}

void DevToolsUIBindings::RecordHover(const HoverEvent& event) {
  MaybeStartLogging();
  metrics::structured::StructuredMetricsClient::Record(
      metrics::structured::events::v2::dev_tools::Hover()
          .SetVeId(event.veid)
          .SetTime(event.time)
          .SetContext(event.context)
          .SetTimeSinceSessionStart(GetTimeSinceSessionStart().InMilliseconds())
          .SetSessionId(session_id_for_logging_.GetLowForSerialization()));
}

void DevToolsUIBindings::RecordDrag(const DragEvent& event) {
  MaybeStartLogging();
  metrics::structured::StructuredMetricsClient::Record(
      metrics::structured::events::v2::dev_tools::Drag()
          .SetVeId(event.veid)
          .SetDistance(event.distance)
          .SetContext(event.context)
          .SetTimeSinceSessionStart(GetTimeSinceSessionStart().InMilliseconds())
          .SetSessionId(session_id_for_logging_.GetLowForSerialization()));
}

void DevToolsUIBindings::RecordChange(const ChangeEvent& event) {
  MaybeStartLogging();
  metrics::structured::StructuredMetricsClient::Record(
      metrics::structured::events::v2::dev_tools::Change()
          .SetVeId(event.veid)
          .SetContext(event.context)
          .SetTimeSinceSessionStart(GetTimeSinceSessionStart().InMilliseconds())
          .SetSessionId(session_id_for_logging_.GetLowForSerialization()));
}

void DevToolsUIBindings::RecordKeyDown(const KeyDownEvent& event) {
  MaybeStartLogging();
  metrics::structured::StructuredMetricsClient::Record(
      metrics::structured::events::v2::dev_tools::KeyDown()
          .SetVeId(event.veid)
          .SetContext(event.context)
          .SetTimeSinceSessionStart(GetTimeSinceSessionStart().InMilliseconds())
          .SetSessionId(session_id_for_logging_.GetLowForSerialization()));
}

void DevToolsUIBindings::RecordSettingAccess(const SettingAccessEvent& event) {
  MaybeStartLogging();
  metrics::structured::StructuredMetricsClient::Record(
      metrics::structured::events::v2::dev_tools::SettingAccess()
          .SetName(event.name)
          .SetNumericValue(event.numeric_value)
          .SetStringValue(event.string_value)
          .SetTimeSinceSessionStart(GetTimeSinceSessionStart().InMilliseconds())
          .SetSessionId(session_id_for_logging_.GetLowForSerialization()));
}

void DevToolsUIBindings::RecordFunctionCall(const FunctionCallEvent& event) {
  MaybeStartLogging();
  metrics::structured::StructuredMetricsClient::Record(
      metrics::structured::events::v2::dev_tools::FunctionCall()
          .SetName(event.name)
          .SetContext(event.context)
          .SetTimeSinceSessionStart(GetTimeSinceSessionStart().InMilliseconds())
          .SetSessionId(session_id_for_logging_.GetLowForSerialization()));
}

#if !BUILDFLAG(IS_ANDROID)
// TODO(crbug.com/566012856, crbug.com/566012865): Enable on Android once
// device/ADB discovery is supported.
void DevToolsUIBindings::DeviceCountChanged(int count) {
  CallClientMethod("DevToolsAPI", "deviceCountUpdated", base::Value(count));
}
#endif  // !BUILDFLAG(IS_ANDROID)

void DevToolsUIBindings::DevicesUpdated(const std::string& source,
                                        const base::Value& targets) {
  CallClientMethod("DevToolsAPI", "devicesUpdated", targets.Clone());
}

void DevToolsUIBindings::FileSavedAs(const std::string& url,
                                     bool is_remote,
                                     const std::string& file_system_path) {
  if (is_remote) {
    pending_remote_save_dialog_ = false;
  }
  // Do not expose local filesystem paths to remote frontends.
  CallClientMethod("DevToolsAPI", "savedURL", base::Value(url),
                   base::Value(is_local_frontend_ ? file_system_path : ""));
}

void DevToolsUIBindings::CanceledFileSaveAs(const std::string& url,
                                            bool is_remote) {
  if (is_remote) {
    pending_remote_save_dialog_ = false;
  }
  CallClientMethod("DevToolsAPI", "canceledSaveURL", base::Value(url));
}

void DevToolsUIBindings::AppendedTo(const std::string& url) {
  CallClientMethod("DevToolsAPI", "appendedToURL", base::Value(url));
}

void DevToolsUIBindings::FileSystemAdded(
    const std::string& error,
    const DevToolsFileHelper::FileSystem* file_system) {
  if (file_system) {
    CallClientMethod("DevToolsAPI", "fileSystemAdded", base::Value(error),
                     base::Value(CreateFileSystemValue(*file_system)));
  } else {
    CallClientMethod("DevToolsAPI", "fileSystemAdded", base::Value(error));
  }
}

void DevToolsUIBindings::FileSystemRemoved(
    const std::string& file_system_path) {
  CallClientMethod("DevToolsAPI", "fileSystemRemoved",
                   base::Value(file_system_path));
}

void DevToolsUIBindings::FilePathsChanged(
    const std::vector<std::string>& changed_paths,
    const std::vector<std::string>& added_paths,
    const std::vector<std::string>& removed_paths) {
  const int kMaxPathsPerMessage = 1000;
  size_t changed_index = 0;
  size_t added_index = 0;
  size_t removed_index = 0;
  // Dispatch limited amount of file paths in a time to avoid
  // IPC max message size limit. See https://crbug.com/41362454.
  while (changed_index < changed_paths.size() ||
         added_index < added_paths.size() ||
         removed_index < removed_paths.size()) {
    int budget = kMaxPathsPerMessage;
    base::ListValue changed, added, removed;
    while (budget > 0 && changed_index < changed_paths.size()) {
      changed.Append(changed_paths[changed_index++]);
      --budget;
    }
    while (budget > 0 && added_index < added_paths.size()) {
      added.Append(added_paths[added_index++]);
      --budget;
    }
    while (budget > 0 && removed_index < removed_paths.size()) {
      removed.Append(removed_paths[removed_index++]);
      --budget;
    }
    CallClientMethod("DevToolsAPI", "fileSystemFilesChangedAddedRemoved",
                     base::Value(std::move(changed)),
                     base::Value(std::move(added)),
                     base::Value(std::move(removed)));
  }
}

void DevToolsUIBindings::IndexingTotalWorkCalculated(
    int request_id,
    const std::string& file_system_path,
    int total_work) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  CallClientMethod("DevToolsAPI", "indexingTotalWorkCalculated",
                   base::Value(request_id), base::Value(file_system_path),
                   base::Value(total_work));
}

void DevToolsUIBindings::IndexingWorked(int request_id,
                                        const std::string& file_system_path,
                                        int worked) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  CallClientMethod("DevToolsAPI", "indexingWorked", base::Value(request_id),
                   base::Value(file_system_path), base::Value(worked));
}

void DevToolsUIBindings::IndexingDone(int request_id,
                                      const std::string& file_system_path) {
  indexing_jobs_.erase(request_id);
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  CallClientMethod("DevToolsAPI", "indexingDone", base::Value(request_id),
                   base::Value(file_system_path));
}

void DevToolsUIBindings::SearchCompleted(
    int request_id,
    const std::string& file_system_path,
    const std::vector<std::string>& file_paths) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  base::ListValue file_paths_value;
  for (auto const& file_path : file_paths) {
    file_paths_value.Append(file_path);
  }
  CallClientMethod("DevToolsAPI", "searchCompleted", base::Value(request_id),
                   base::Value(file_system_path),
                   base::Value(std::move(file_paths_value)));
}

void DevToolsUIBindings::HandleDirectoryPermissions(
    const std::string& directory_path,
    const std::u16string& message,
    DevToolsInfoBarDelegate::Callback callback) {
  if (base::FeatureList::IsEnabled(::features::kDevToolsNewPermissionDialog)) {
    ShowDirectoryPermissionDialog(directory_path, std::move(callback));
  } else {
    ShowDevToolsInfoBar(message, std::move(callback));
  }
}

void DevToolsUIBindings::ShowDevToolsInfoBar(
    const std::u16string& message,
    DevToolsInfoBarDelegate::Callback callback) {
#if BUILDFLAG(IS_ANDROID)
  NOTIMPLEMENTED();
#else
  if (infobars::IsInfoBarMigrated(
          infobars::InfoBarDelegate::DEV_TOOLS_INFOBAR_DELEGATE)) {
    auto* browser_infobar_manager =
        infobars::BrowserInfoBarManager::From(g_browser_process);
    CHECK(browser_infobar_manager);
    auto split = base::SplitOnceCallback(std::move(callback));
    infobars::InfoBarShowParams params;
    params.message_text = message;
    // Allow maps to kAccepted; every other terminal result is a deny.
    params.result_callback = base::BindRepeating(
        [](DevToolsInfoBarDelegate::Callback& callback, content::WebContents*,
           infobars::InfoBarResult result) {
          if (callback) {
            std::move(callback).Run(result ==
                                    infobars::InfoBarResult::kAccepted);
          }
        },
        base::OwnedRef(std::move(split.first)));
    if (!browser_infobar_manager->ShowGlobally(
            infobars::InfoBarDelegate::DEV_TOOLS_INFOBAR_DELEGATE,
            std::move(params))) {
      // Nothing was shown (another confirmation is already up). Answer
      // the caller with deny rather than hang.
      std::move(split.second).Run(false);
    }
    return;
  }
  if (!delegate_->GetInfoBarManager()) {
    std::move(callback).Run(false);
    return;
  }
  DevToolsInfoBarDelegate::Create(message, std::move(callback));
#endif
}

std::unique_ptr<ui::DialogModel>
DevToolsUIBindings::CreateDirectoryPermissionDialog(
    const std::string& directory_path,
    DevToolsInfoBarDelegate::Callback callback) {
  DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kCancelButtonId);
  auto split_callback = base::SplitOnceCallback(std::move(callback));
  auto accept_callback = base::BindOnce(std::move(split_callback.first), true);
  auto cancel_callbacks = base::SplitOnceCallback(
      base::BindOnce(std::move(split_callback.second), false));
  std::u16string origin_identity_name = u"DevTools";
  return ui::DialogModel::Builder()
      .SetTitle(l10n_util::GetStringUTF16(
          IDS_DEV_TOOLS_EDIT_DIRECTORY_PERMISSION_TITLE))
      .AddParagraph(ui::DialogModelLabel::CreateWithReplacements(
          IDS_FILE_SYSTEM_ACCESS_WRITE_PERMISSION_DIRECTORY_TEXT,
          {ui::DialogModelLabel::CreateEmphasizedText(origin_identity_name),
           ui::DialogModelLabel::CreateEmphasizedText(
               base::FilePath::FromUTF8Unsafe(directory_path)
                   .LossyDisplayName())}))
      .AddOkButton(
          std::move(accept_callback),
          ui::DialogModel::Button::Params().SetLabel(l10n_util::GetStringUTF16(
              IDS_FILE_SYSTEM_ACCESS_EDIT_DIRECTORY_PERMISSION_ALLOW_TEXT)))
      .AddCancelButton(std::move(cancel_callbacks.first),
                       ui::DialogModel::Button::Params().SetId(kCancelButtonId))
      .SetCloseActionCallback(std::move(cancel_callbacks.second))
      .SetInitiallyFocusedField(kCancelButtonId)
      .OverrideDefaultButton(ui::mojom::DialogButton::kNone)
      .SetEnableInputProtection(true)
      .Build();
}

std::unique_ptr<ui::DialogModel>
DevToolsUIBindings::CreateDirectoryPermissionDialogForTesting(
    const std::string& directory_path,
    DevToolsInfoBarDelegate::Callback callback) {
  return CreateDirectoryPermissionDialog(directory_path, std::move(callback));
}

void DevToolsUIBindings::ShowDirectoryPermissionDialog(
    const std::string& directory_path,
    DevToolsInfoBarDelegate::Callback callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  chrome::ShowTabModal(
      CreateDirectoryPermissionDialog(directory_path, std::move(callback)),
      web_contents_);
}

void DevToolsUIBindings::OnPermissionDialogResult(
    DevToolsInfoBarDelegate::Callback callback,
    permissions::PermissionAction result) {
  std::move(callback).Run(result == permissions::PermissionAction::GRANTED);
}

void DevToolsUIBindings::UpdateIsPrivilegedInspectedTarget(
    content::DevToolsAgentHost* target) {
  if (is_privileged_inspected_target_) {
    return;
  }
  auto is_privileged_web_contents = [](content::WebContents* wc) {
    return wc && (wc->IsPrivileged() ||
                  wc->GetOutermostWebContents()->IsPrivileged());
  };
  auto is_privileged_agent_host = [&](content::DevToolsAgentHost* host) {
    if (!host) {
      return false;
    }
    if (is_privileged_web_contents(host->GetWebContents())) {
      return true;
    }
    content::RenderProcessHost* process_host = host->GetProcessHost();
    return process_host && process_host->IsPrivileged();
  };

  if (is_privileged_web_contents(delegate_->GetInspectedWebContents()) ||
      is_privileged_agent_host(target ? target : agent_host_.get())) {
    is_privileged_inspected_target_ = true;
    return;
  }
  if (!initial_target_id_.empty()) {
    scoped_refptr<content::DevToolsAgentHost> initial_target =
        content::DevToolsAgentHost::GetForId(initial_target_id_);
    if (is_privileged_agent_host(initial_target.get())) {
      is_privileged_inspected_target_ = true;
    }
  }
}

bool DevToolsUIBindings::IsInspectingPrivilegedTarget() {
  UpdateIsPrivilegedInspectedTarget();
  return is_privileged_inspected_target_;
}

void DevToolsUIBindings::AddDevToolsExtensionsToClient() {
  // Remote frontends are untrusted: do not expose the installed extension
  // inventory/policies or grant extension origins to their process.
  if (!is_local_frontend_) {
    return;
  }
  // Privileged WebContents (and frames/workers hosted in their processes) must
  // be invisible to extensions, matching the invariant in
  // chrome/browser/extensions/api/debugger/debugger_api.cc.
  if (IsInspectingPrivilegedTarget()) {
    return;
  }
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  const extensions::ExtensionRegistry* registry =
      extensions::ExtensionRegistry::Get(profile_->GetOriginalProfile());
  if (!registry) {
    return;
  }

  base::ListValue results;
  extensions::ExtensionManagement* management =
      extensions::ExtensionManagementFactory::GetForBrowserContext(
          web_contents_->GetBrowserContext());

  for (const scoped_refptr<const extensions::Extension>& extension :
       registry->enabled_extensions()) {
    if (extensions::chrome_manifest_urls::GetDevToolsPage(extension.get())
            .is_empty()) {
      continue;
    }
    GURL url =
        extensions::chrome_manifest_urls::GetDevToolsPage(extension.get());
    const bool is_extension_url = url.SchemeIs(extensions::kExtensionScheme) &&
                                  url.host() == extension->id();
    CHECK(is_extension_url || url.SchemeIsHTTPOrHTTPS());

    // Each devtools extension will need to be able to run in the devtools
    // process. Grant the devtools process the ability to request URLs from the
    // extension.
    content::ChildProcessSecurityPolicy::GetInstance()->GrantRequestOrigin(
        web_contents_->GetPrimaryMainFrame()->GetProcess()->GetDeprecatedID(),
        url::Origin::Create(extension->url()));

    base::ListValue runtime_allowed_hosts;
    std::vector<std::string> allowed_hosts =
        management->GetPolicyAllowedHosts(extension.get()).ToStringVector();
    for (auto& host : allowed_hosts) {
      runtime_allowed_hosts.Append(std::move(host));
    }
    base::ListValue runtime_blocked_hosts;
    std::vector<std::string> blocked_hosts =
        management->GetPolicyBlockedHosts(extension.get()).ToStringVector();
    for (auto& host : blocked_hosts) {
      runtime_blocked_hosts.Append(std::move(host));
    }

    base::DictValue extension_info;
    extension_info.Set("startPage", url.spec());
    extension_info.Set("name", extension->name());
    extension_info.Set("exposeExperimentalAPIs",
                       extension->permissions_data()->HasAPIPermission(
                           extensions::mojom::APIPermissionID::kExperimental));
    extension_info.Set("allowFileAccess", extensions::util::AllowFileAccess(
                                              extension->id(), profile_));
    extension_info.Set(
        "hostsPolicy",
        base::DictValue()
            .Set("runtimeAllowedHosts", std::move(runtime_allowed_hosts))
            .Set("runtimeBlockedHosts", std::move(runtime_blocked_hosts)));
    results.Append(std::move(extension_info));
    devtools_extension_ids_.insert(extension->id());
  }

  UpdateOriginsForbiddenForExtensions();
  CallClientMethod("DevToolsAPI", "addExtensions",
                   base::Value(std::move(results)));
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)
}

void DevToolsUIBindings::UpdateOriginsForbiddenForExtensions() {
  if (!is_local_frontend_ || IsInspectingPrivilegedTarget()) {
    return;
  }
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  const extensions::ExtensionRegistry* registry =
      extensions::ExtensionRegistry::Get(profile_->GetOriginalProfile());
  if (!registry) {
    return;
  }

  base::ListValue forbidden_origins;
  // NOTE: on Android, GetNewTabPageURL may return invalid URL. This is short
  // work around.
  // TODO(crbug.com/505013947): Fix the root cause.
  auto origin = url::Origin::Create(search::GetNewTabPageURL(profile_));
  if (!origin.opaque()) {
    forbidden_origins.Append(origin.Serialize());
  }
  for (const scoped_refptr<const extensions::Extension>& extension :
       registry->enabled_extensions()) {
    if (extensions::Manifest::IsComponentLocation(extension->location())) {
      forbidden_origins.Append(extension->origin().Serialize());
    }
  }

  CallClientMethod("DevToolsAPI", "setOriginsForbiddenForExtensions",
                   base::Value(std::move(forbidden_origins)));
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)
}

void DevToolsUIBindings::OnTemplateURLServiceChanged() {
  if (!frontend_loaded_ || !is_local_frontend_) {
    return;
  }
  UpdateOriginsForbiddenForExtensions();
}

void DevToolsUIBindings::OnTemplateURLServiceShuttingDown() {
  template_url_service_observation_.Reset();
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
void DevToolsUIBindings::OnExtensionUnloaded(
    content::BrowserContext* browser_context,
    const extensions::Extension* extension,
    extensions::UnloadedExtensionReason reason) {
  // If an extension that had devtools bindings was unloaded, we just close the
  // devtools window.
  // This is important, because extensions might be reloaded with different
  // privileges, and we need to ensure we clear out any old state or bindings.
  // This is also inline with our behavior for other extension pages, like
  // tabs, popups, etc.
  // Extensions aren't unloaded that often (and should only be so when they're
  // idle or via a direct signal, e.g. from the user), so this shouldn't be too
  // disruptive.
  if (devtools_extension_ids_.contains(extension->id())) {
    CloseWindow();
  }
}

void DevToolsUIBindings::OnShutdown(extensions::ExtensionRegistry* registry) {
  extension_registry_observation_.Reset();
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

void DevToolsUIBindings::RegisterExtensionsAPI(const std::string& origin,
                                               const std::string& script) {
  if (!is_local_frontend_ || IsInspectingPrivilegedTarget()) {
    return;
  }
  extensions_api_[origin + "/"] = script;
}

namespace {

void ShowSurveyCallback(DevToolsUIBindings::DispatchCallback callback,
                        bool survey_shown) {
  base::DictValue response_dict;
  response_dict.Set("surveyShown", survey_shown);
  base::Value response = base::Value(std::move(response_dict));
  std::move(callback).Run(&response);
}

}  // namespace

void DevToolsUIBindings::ShowSurvey(DispatchCallback callback,
                                    const std::string& trigger) {
  HatsService* hats_service =
      HatsServiceFactory::GetForProfile(profile_->GetOriginalProfile(), true);
  if (!hats_service) {
    ShowSurveyCallback(std::move(callback), false);
    return;
  }
  auto split_callback = base::SplitOnceCallback(std::move(callback));
  hats_service->LaunchSurvey(
      trigger,
      base::BindOnce(ShowSurveyCallback, std::move(split_callback.first), true),
      base::BindOnce(ShowSurveyCallback, std::move(split_callback.second),
                     false));
}

void DevToolsUIBindings::CanShowSurvey(DispatchCallback callback,
                                       const std::string& trigger) {
  HatsService* hats_service =
      HatsServiceFactory::GetForProfile(profile_->GetOriginalProfile(), true);
  bool can_show = hats_service ? hats_service->CanShowSurvey(trigger) : false;
  base::DictValue response_dict;
  response_dict.Set("canShowSurvey", can_show);
  base::Value response = base::Value(std::move(response_dict));
  std::move(callback).Run(&response);
}

bool DevToolsUIBindings::EnsureAidaClientAvailable() {
  if (!can_access_aida_ || AidaClient::CanUseAida(profile_).blocked) {
    return false;
  }
  if (!aida_client_) {
    aida_client_ = std::make_unique<AidaClient>(profile_);
  }
  return true;
}

void DevToolsUIBindings::HandleAidaClientUnavailable(
    DispatchCallback callback) {
  base::DictValue response_dict;
  response_dict.Set("error", "AIDA request was blocked");
  base::Value response = base::Value(std::move(response_dict));
  std::move(callback).Run(&response);
}

void DevToolsUIBindings::DoAidaConversation(DispatchCallback callback,
                                            const std::string& request,
                                            int stream_id) {
  if (!EnsureAidaClientAvailable()) {
    HandleAidaClientUnavailable(std::move(callback));
    return;
  }
  aida_client_->PrepareRequestOrFail(base::BindOnce(
      &DevToolsUIBindings::OnAidaConversationRequest, base::Unretained(this),
      std::move(callback), stream_id, request, base::TimeDelta()));
}

void DevToolsUIBindings::AidaCodeComplete(DispatchCallback callback,
                                          const std::string& request) {
  if (!EnsureAidaClientAvailable()) {
    HandleAidaClientUnavailable(std::move(callback));
    return;
  }
  aida_client_->PrepareRequestOrFail(base::BindOnce(
      &DevToolsUIBindings::OnAidaRequest, base::Unretained(this),
      GURL(AidaClient::kCompleteCodeUrl),
      "DevTools.AidaCodeCompleteResponseTime", std::move(callback), request));
}

void DevToolsUIBindings::RegisterAidaClientEvent(DispatchCallback callback,
                                                 const std::string& request) {
  if (!EnsureAidaClientAvailable()) {
    HandleAidaClientUnavailable(std::move(callback));
    return;
  }
  aida_client_->PrepareRequestOrFail(
      base::BindOnce(&DevToolsUIBindings::OnAidaRequest, base::Unretained(this),
                     GURL(AidaClient::kRegisterClientEventUrl),
                     "DevTools.RegisterAidaClientEventResponseTime",
                     std::move(callback), request));
}

void DevToolsUIBindings::SetDelegate(Delegate* delegate) {
  delegate_.reset(delegate);
  UpdateIsPrivilegedInspectedTarget();
  MaybeStartLogging();
}

void DevToolsUIBindings::TransferDelegate(DevToolsUIBindings& other) {
  std::swap(delegate_, other.delegate_);
  other.is_privileged_inspected_target_ |= is_privileged_inspected_target_;
  other.UpdateIsPrivilegedInspectedTarget();
  if (auto agent_host = agent_host_) {
    Detach();
    other.AttachTo(agent_host);
  }
}

void DevToolsUIBindings::AttachTo(
    const scoped_refptr<content::DevToolsAgentHost>& agent_host) {
  if (agent_host_.get()) {
    Detach();
  }
  agent_host_ = agent_host;
  UpdateIsPrivilegedInspectedTarget(agent_host_.get());
  InnerAttach();
}

void DevToolsUIBindings::AttachViaBrowserTarget(
    const scoped_refptr<content::DevToolsAgentHost>& agent_host) {
  CHECK(!agent_host_ ||
            agent_host->GetType() == content::DevToolsAgentHost::kTypeBrowser,
        base::NotFatalUntil::M161);
  UpdateIsPrivilegedInspectedTarget(agent_host.get());
  if (!agent_host_) {
    agent_host_ = content::DevToolsAgentHost::CreateForBrowser(
        nullptr /* tethering_task_runner */,
        content::DevToolsAgentHost::CreateServerSocketCallback());
  }
  initial_target_id_ = agent_host->GetId();
  InnerAttach();
}

void DevToolsUIBindings::Detach() {
  if (agent_host_.get()) {
    agent_host_->DetachClient(this);
  }
  agent_host_.reset();
}

bool DevToolsUIBindings::IsAttachedTo(content::DevToolsAgentHost* agent_host) {
  // TODO(caseq): find better way to track attached targets.
  return initial_target_id_.empty() ? agent_host_.get() == agent_host
                                    : initial_target_id_ == agent_host->GetId();
}

#if !BUILDFLAG(IS_ANDROID)
void DevToolsUIBindings::OnThemeChanged() {
  const std::string_view user_color_source = GetUserColorSource(profile_);
  if (last_sent_host_config_) {
    last_sent_host_config_->Set("userColorSource", user_color_source);
  }
  CallClientMethod("DevToolsAPI", "colorThemeChanged",
                   base::Value(user_color_source));
}
#endif

void DevToolsUIBindings::OnPrimaryAccountChanged(
    const signin::PrimaryAccountChangeEvent& event_details) {
  NotifyHostConfigChanged();
}

void DevToolsUIBindings::OnExtendedAccountInfoUpdated(const AccountInfo& info) {
  NotifyHostConfigChanged();
}

void DevToolsUIBindings::OnExtendedAccountInfoRemoved(const AccountInfo& info) {
  NotifyHostConfigChanged();
}

void DevToolsUIBindings::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  identity_manager_observation_.Reset();
}

void DevToolsUIBindings::NotifyHostConfigChanged() {
  if (!frontend_host_ ||
      !web_contents_->GetPrimaryMainFrame()->IsRenderFrameLive() ||
      !last_sent_host_config_) {
    return;
  }
  base::DictValue config = GetHostConfigDictionary(profile_);
  if (*last_sent_host_config_ == config) {
    return;
  }
  if (std::optional<int> caret_blink_interval_ms =
          config.FindInt("caretBlinkInterval")) {
    last_sent_caret_blink_interval_ms_ = *caret_blink_interval_ms;
  }
  last_sent_host_config_ = config.Clone();
  CallClientMethod("DevToolsAPI", "hostConfigChanged",
                   base::Value(std::move(config)));
}

void DevToolsUIBindings::OnNativeThemeUpdated(ui::NativeTheme* observed_theme) {
  if (!frontend_host_ ||
      !web_contents_->GetPrimaryMainFrame()->IsRenderFrameLive()) {
    return;
  }
  const std::optional<int> caret_blink_interval_ms =
      GetCaretBlinkIntervalMs(observed_theme);
  if (!caret_blink_interval_ms.has_value() ||
      last_sent_caret_blink_interval_ms_ == caret_blink_interval_ms) {
    return;
  }
  last_sent_caret_blink_interval_ms_ = caret_blink_interval_ms;
  if (last_sent_host_config_) {
    last_sent_host_config_->Set("caretBlinkInterval", *caret_blink_interval_ms);
  }
  CallClientMethod("DevToolsAPI", "caretBlinkIntervalChanged",
                   base::Value(*caret_blink_interval_ms));
}

void DevToolsUIBindings::CallClientMethod(
    const std::string& object_name,
    const std::string& method_name,
    base::Value arg1,
    base::Value arg2,
    base::Value arg3,
    base::OnceCallback<void(base::Value)> completion_callback) {
  CallClientMethodImpl(object_name, method_name, std::move(arg1),
                       std::move(arg2), std::move(arg3),
                       std::move(completion_callback));
}

void DevToolsUIBindings::CallClientMethodImpl(
    const std::string& object_name,
    const std::string& method_name,
    base::Value arg1,
    base::Value arg2,
    base::Value arg3,
    base::OnceCallback<void(base::Value)> completion_callback) {
  // If we're not exposing bindings, we shouldn't call functions either.
  if (!frontend_host_) {
    return;
  }
  // If the client renderer is gone (e.g., the window was closed with both the
  // inspector and client being destroyed), the message can not be sent.
  if (!web_contents_->GetPrimaryMainFrame()->IsRenderFrameLive()) {
    return;
  }
  base::ListValue arguments;
  if (!arg1.is_none()) {
    arguments.Append(std::move(arg1));
    if (!arg2.is_none()) {
      arguments.Append(std::move(arg2));
      if (!arg3.is_none()) {
        arguments.Append(std::move(arg3));
      }
    }
  }
  web_contents_->GetPrimaryMainFrame()->ExecuteJavaScriptMethod(
      base::ASCIIToUTF16(object_name), base::ASCIIToUTF16(method_name),
      std::move(arguments), std::move(completion_callback));
}

void DevToolsUIBindings::ReadyToCommitNavigation(
    content::NavigationHandle* navigation_handle) {
  if (navigation_handle->IsInPrimaryMainFrame()) {
    if (frontend_loaded_ && agent_host_.get()) {
      agent_host_->DetachClient(this);
      InnerAttach();
    }
    if (!IsValidFrontendURL(navigation_handle->GetURL())) {
      LOG(ERROR) << "Attempt to navigate to an invalid DevTools front-end URL: "
                 << navigation_handle->GetURL().spec();
      frontend_host_.reset();
      extensions_api_.clear();
      return;
    }
    // Under RenderDocument, a new WebUI (and `DevToolsUIBindings`) is created
    // before the previous `RenderFrameHost`'s `DevToolsUIBindings` is
    // destroyed, so both instances observe `ReadyToCommitNavigation`. Only the
    // latest bindings for `web_contents_` should handle the navigation.
    if (DevToolsUIBindings::ForWebContents(web_contents_) != this) {
      return;
    }
    if (frontend_host_) {
      if (!IsLocalDevToolsFrontendURL(navigation_handle->GetURL())) {
        is_local_frontend_ = false;
      }
      return;
    }
    // If the window was opened by another window, `is_local_frontend_` is
    // already cleared in the constructor unless every live opener in the
    // original opener chain is a *local* (trusted) DevTools frontend with
    // active frontend bindings. A remote frontend must not be able to obtain
    // a frontend host for a popup that would be classified as local (e.g.
    // devtools://devtools/blank), because the opener can script the popup
    // (same origin). This also covers cases where `window.opener` was severed
    // (e.g. via `window.opener = null` or `rel="noopener"`).
    // If there is no live opener chain (e.g. the root opener was closed before
    // the popup navigated), only allow renderer-initiated navigations when the
    // window already had active DevTools frontend bindings before a
    // RenderDocument swap, and never upgrade `is_local_frontend_` once the
    // WebContents has loaded a non-local frontend or had an untrusted opener.
    if (!has_previous_frontend_host_ &&
        (!is_local_frontend_ ||
         (!web_contents_->HasLiveOriginalOpenerChain() &&
          (navigation_handle->IsRendererInitiated() ||
           navigation_handle->GetInitiatorFrameToken().has_value() ||
           navigation_handle->GetInitiatorOrigin().has_value())))) {
      is_local_frontend_ = false;
      return;
    }
    if (!IsLocalDevToolsFrontendURL(navigation_handle->GetURL())) {
      is_local_frontend_ = false;
    }
    frontend_host_ = content::DevToolsFrontendHost::Create(
        navigation_handle->GetRenderFrameHost(),
        base::BindRepeating(
            &DevToolsUIBindings::HandleMessageFromDevToolsFrontend,
            base::Unretained(this)));
    return;
  }

  if (!frontend_host_ || !is_local_frontend_ ||
      IsInspectingPrivilegedTarget()) {
    return;
  }

  content::RenderFrameHost* frame = navigation_handle->GetRenderFrameHost();
  std::string origin =
      navigation_handle->GetURL().DeprecatedGetOriginAsURL().spec();
  auto it = extensions_api_.find(origin);
  if (it == extensions_api_.end()) {
    return;
  }
  std::string script = base::StringPrintf(
      "%s(\"%s\")", it->second.c_str(),
      base::Uuid::GenerateRandomV4().AsLowercaseString().c_str());
  content::DevToolsFrontendHost::SetupExtensionsAPI(frame, script);
}

void DevToolsUIBindings::DocumentOnLoadCompletedInPrimaryMainFrame() {
  FrontendLoaded();
}

void DevToolsUIBindings::PrimaryPageChanged() {
  frontend_loaded_ = false;
  last_sent_host_config_.reset();
  if (!IsLocalDevToolsFrontendURL(web_contents_->GetLastCommittedURL())) {
    is_local_frontend_ = false;
  }
  if (!is_local_frontend_) {
    extensions_api_.clear();
    SetDevicesUpdatesEnabled(false);
  }
}

#if BUILDFLAG(IS_ANDROID)
void DevToolsUIBindings::OnColorProviderChanged() {
  const std::string_view user_color_source = GetUserColorSource(profile_);
  if (last_sent_host_config_) {
    last_sent_host_config_->Set("userColorSource", user_color_source);
  }
  CallClientMethod("DevToolsAPI", "colorThemeChanged",
                   base::Value(user_color_source));
}
#endif

void DevToolsUIBindings::FrontendLoaded() {
  if (frontend_loaded_) {
    return;
  }
  frontend_loaded_ = true;

  // Call delegate first - it seeds importants bit of information.
  delegate_->OnLoadCompleted();

  if (!initial_target_id_.empty()) {
    CallClientMethod("DevToolsAPI", "setInitialTargetId",
                     base::Value(initial_target_id_));
  }
  AddDevToolsExtensionsToClient();
}

// static
bool DevToolsUIBindings::HasUntrustedOpenerChain(
    content::WebContents* web_contents) {
  if (!web_contents->HasLiveOriginalOpenerChain()) {
    return false;
  }
  for (content::WebContents* opener_wc =
           web_contents->GetFirstWebContentsInLiveOriginalOpenerChain();
       opener_wc;
       opener_wc =
           opener_wc->GetFirstWebContentsInLiveOriginalOpenerChain()) {
    DevToolsUIBindings* opener_bindings =
        DevToolsUIBindings::ForWebContents(opener_wc);
    if (!opener_bindings || !opener_bindings->IsTrustedLocalFrontend()) {
      return true;
    }
  }
  return false;
}

DevToolsUIBindings::DevToolsUIBindingsList&
DevToolsUIBindings::GetDevToolsUIBindings() {
  static base::NoDestructor<DevToolsUIBindings::DevToolsUIBindingsList>
      bindings;
  return *bindings;
}
