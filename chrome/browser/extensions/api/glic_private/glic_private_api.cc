// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/extensions/api/glic_private/glic_private_api.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/values.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_utils.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_tab_sharing_event_router.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_util.h"
#include "chrome/browser/extensions/glic_util.h"
#include "chrome/browser/glic/actor/glic_actor_policy_checker.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/glic/public/service/glic_web_document_session.h"
#include "chrome/browser/metrics/chrome_metrics_service_accessor.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/extensions/extension_constants.h"
#include "chrome/common/extensions/glic_tab_picker_features.h"
#include "chrome/common/webui_url_constants.h"
#include "components/contextual_tasks/public/account_utils.h"
#include "components/endpoint_fetcher/endpoint_fetcher.h"
#include "components/google/core/common/google_util.h"
#include "components/optimization_guide/core/model_quality/model_quality_util.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/oauth_consumer_id.h"
#include "components/signin/public/identity_manager/access_token_fetcher.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/tabs/public/tab_interface.h"
#include "components/variations/synthetic_trials.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/extension_api_frame_id_map.h"
#include "extensions/browser/guest_view/web_view/web_view_guest.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension_features.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace extensions {

namespace {

// Convert invocation source to string to match the endpoint format.
std::string InvocationSourceToString(
    api::glic_private::InvocationSource source) {
  switch (source) {
    case api::glic_private::InvocationSource::kUniversalCart:
      return "INVOCATION_SOURCE_UNIVERSAL_CART";
    case api::glic_private::InvocationSource::kPromotionPage:
      return "INVOCATION_SOURCE_PROMOTION_PAGE";
    case api::glic_private::InvocationSource::kWebContinuity:
      return "INVOCATION_SOURCE_WEB_CONTINUITY";
    case api::glic_private::InvocationSource::kUnknown:
      return "INVOCATION_SOURCE_UNKNOWN";
    case api::glic_private::InvocationSource::kNone:
      return "INVOCATION_SOURCE_UNKNOWN";
  }
}

constexpr char kPromptId[] = "promptId";
constexpr char kInvocationSource[] = "invocationSource";
constexpr char kPrompt[] = "prompt";
constexpr char kMetadata[] = "metadata";
constexpr char kGlicApiInvokeSyntheticFieldTrialName[] =
    "GlicApiInvokeSyntheticFieldTrial";
constexpr char kUniversalCartGroupName[] = "UniversalCart";
constexpr char kGlicServiceNotAvailable[] = "Glic service not available";
constexpr char kLockedFullscreen[] = "Browser is in locked fullscreen mode";
// Bounds web-continuity handoff destination URLs (matching the 1024-character
// web-continuity URL limit).
constexpr size_t kMaxTargetUrlLength = 1024;

using PromptCallback =
    base::OnceCallback<void(extensions::api::glic_private::ErrorCode,
                            std::optional<std::string>,
                            std::optional<std::vector<uint8_t>>)>;

// Parse metadata from the response dictionary.
std::optional<std::vector<uint8_t>> ParseMetadata(
    const base::Value& response_dict) {
  const std::string* b64_value = response_dict.GetDict().FindString(kMetadata);
  if (!b64_value) {
    return std::nullopt;
  }
  std::string raw_value_bytes;
  if (!base::Base64Decode(*b64_value, &raw_value_bytes)) {
    return std::nullopt;
  }
  return std::vector<uint8_t>(raw_value_bytes.begin(), raw_value_bytes.end());
}

// LINT.IfChange(GlicPrivateApiStatusCodeHistogramValue)
enum class GlicPrivateApiStatusCodeHistogramValue {
  kSuccess = 0,
  kLocalInvalidInvocationSource = 1,
  kLocalMissingPromptId = 2,
  kServerMissingPrompt = 3,
  kHttpError = 4,
  kParseError = 5,
  kLocalNoActiveTab = 6,
  kLocalGlicNotEnabled = 7,
  kLocalGlicNotReady = 8,
  kLocalGlicActuationNotAllowed = 9,
  kLocalGlicNotEnabledAndConsented = 10,
  kLocalAccountMismatch = 11,
  kLocalInvalidDocumentId = 12,
  kLocalConversationNotFound = 13,
  kLocalNoBoundTabs = 14,
  kLocalTabNotInWindow = 15,
  kLocalGlicAccessFromPageDisabled = 16,
  kLocalMissingUserGesture = 17,
  kLocalInvalidTargetUrl = 18,
  kMaxValue = kLocalInvalidTargetUrl,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicPrivateApiStatusCodeHistogramValue)

GlicPrivateApiStatusCodeHistogramValue ConvertStatusCodeToHistogramValue(
    extensions::api::glic_private::ErrorCode status) {
  switch (status) {
    case extensions::api::glic_private::ErrorCode::kNone:
      return GlicPrivateApiStatusCodeHistogramValue::kSuccess;
    case extensions::api::glic_private::ErrorCode::
        kLocalInvalidInvocationSource:
      return GlicPrivateApiStatusCodeHistogramValue::
          kLocalInvalidInvocationSource;
    case extensions::api::glic_private::ErrorCode::kLocalMissingPromptId:
      return GlicPrivateApiStatusCodeHistogramValue::kLocalMissingPromptId;
    case extensions::api::glic_private::ErrorCode::kServerMissingPrompt:
      return GlicPrivateApiStatusCodeHistogramValue::kServerMissingPrompt;
    case extensions::api::glic_private::ErrorCode::kHttpError:
      return GlicPrivateApiStatusCodeHistogramValue::kHttpError;
    case extensions::api::glic_private::ErrorCode::kParseError:
      return GlicPrivateApiStatusCodeHistogramValue::kParseError;
    case extensions::api::glic_private::ErrorCode::kLocalNoActiveTab:
      return GlicPrivateApiStatusCodeHistogramValue::kLocalNoActiveTab;
    case extensions::api::glic_private::ErrorCode::kLocalGlicNotEnabled:
      return GlicPrivateApiStatusCodeHistogramValue::kLocalGlicNotEnabled;
    case extensions::api::glic_private::ErrorCode::kLocalGlicNotReady:
      return GlicPrivateApiStatusCodeHistogramValue::kLocalGlicNotReady;
    case extensions::api::glic_private::ErrorCode::
        kLocalGlicActuationNotAllowed:
      return GlicPrivateApiStatusCodeHistogramValue::
          kLocalGlicActuationNotAllowed;
    case extensions::api::glic_private::ErrorCode::
        kLocalGlicNotEnabledAndConsented:
      return GlicPrivateApiStatusCodeHistogramValue::
          kLocalGlicNotEnabledAndConsented;
    case extensions::api::glic_private::ErrorCode::kLocalAccountMismatch:
      return GlicPrivateApiStatusCodeHistogramValue::kLocalAccountMismatch;
    case extensions::api::glic_private::ErrorCode::kLocalInvalidDocumentId:
      return GlicPrivateApiStatusCodeHistogramValue::kLocalInvalidDocumentId;
    case extensions::api::glic_private::ErrorCode::kLocalConversationNotFound:
      return GlicPrivateApiStatusCodeHistogramValue::kLocalConversationNotFound;
    case extensions::api::glic_private::ErrorCode::kLocalNoBoundTabs:
      return GlicPrivateApiStatusCodeHistogramValue::kLocalNoBoundTabs;
    case extensions::api::glic_private::ErrorCode::kLocalTabNotInWindow:
      return GlicPrivateApiStatusCodeHistogramValue::kLocalTabNotInWindow;
    case extensions::api::glic_private::ErrorCode::
        kLocalGlicAccessFromPageDisabled:
      return GlicPrivateApiStatusCodeHistogramValue::
          kLocalGlicAccessFromPageDisabled;
    case extensions::api::glic_private::ErrorCode::kLocalMissingUserGesture:
      return GlicPrivateApiStatusCodeHistogramValue::kLocalMissingUserGesture;
    case extensions::api::glic_private::ErrorCode::kLocalInvalidTargetUrl:
      return GlicPrivateApiStatusCodeHistogramValue::kLocalInvalidTargetUrl;
    // Tab-sharing error codes are not emitted by `glicPrivate.invoke`.
    case extensions::api::glic_private::ErrorCode::kTabNotPinned:
    case extensions::api::glic_private::ErrorCode::kTabNotEligible:
    case extensions::api::glic_private::ErrorCode::kTabEligibilityUnknown:
    case extensions::api::glic_private::ErrorCode::kLocalTabPickerModalDisabled:
    case extensions::api::glic_private::ErrorCode::
        kLocalTabPickerIframeDisabled:
    case extensions::api::glic_private::ErrorCode::
        kLocalInvalidTabPickerSubframe:
    case extensions::api::glic_private::ErrorCode::kLocalInvalidTabPickerCaller:
    case extensions::api::glic_private::ErrorCode::kLocalServiceWorkerRequired:
    case extensions::api::glic_private::ErrorCode::kLocalRateLimited:
      NOTREACHED();
  }
}

api::glic_private::ProfileReadyState ConvertProfileReadyState(
    glic::mojom::ProfileReadyState state) {
  switch (state) {
    case glic::mojom::ProfileReadyState::kUnknownError:
      return api::glic_private::ProfileReadyState::kError;
    case glic::mojom::ProfileReadyState::kSignInRequired:
      return api::glic_private::ProfileReadyState::kSignInRequired;
    case glic::mojom::ProfileReadyState::kReady:
      return api::glic_private::ProfileReadyState::kReady;
    case glic::mojom::ProfileReadyState::kIneligible:
      return api::glic_private::ProfileReadyState::kIneligible;
    case glic::mojom::ProfileReadyState::kDisabledByAdmin:
      return api::glic_private::ProfileReadyState::kDisabledByAdmin;
    case glic::mojom::ProfileReadyState::kLocationMismatch:
      return api::glic_private::ProfileReadyState::kLocationMismatch;
    case glic::mojom::ProfileReadyState::kIneligibleAccount:
      return api::glic_private::ProfileReadyState::kIneligibleAccount;
  }
}

api::glic_private::TabPickerMode ConvertTabPickerMode(GlicTabPickerMode mode) {
  switch (mode) {
    case GlicTabPickerMode::kModal:
      return api::glic_private::TabPickerMode::kModal;
    case GlicTabPickerMode::kIframe:
      return api::glic_private::TabPickerMode::kIframe;
    case GlicTabPickerMode::kWeb:
      return api::glic_private::TabPickerMode::kWeb;
  }
}

api::glic_private::ProfileState CreateProfileState(
    Profile* profile,
    api::glic_private::InvocationSource invocation_source) {
  api::glic_private::ProfileState state;

  glic::GlicEnabling::ProfileEnablement enablement =
      glic::GlicEnabling::EnablementForProfile(profile);

  state.is_enabled = enablement.IsEnabled();
  state.is_enabled_and_consented = enablement.IsEnabledAndConsented();
  state.ready_state = ConvertProfileReadyState(
      glic::GlicEnabling::GetProfileReadyState(profile));

  state.live_allowed = enablement.EligibleForLive();
  state.share_image_allowed = enablement.EligibleForShareImage();

  glic::GlicKeyedService* glic_service = glic::GlicKeyedService::Get(profile);

  state.actuation_allowed =
      base::FeatureList::IsEnabled(features::kGlicActor) && glic_service &&
      glic_service->actor_policy_checker().GlicApiCanActOnWeb();

  state.user_enable_actuation_on_web =
      glic_service && glic_service->enabling().GetUserEnabledActuationOnWeb();

  state.tab_sharing_allowed = false;
  // Always populate `tab_picker_mode` with the safe `"modal"` default even when
  // `!tab_sharing_allowed` so callers on builds supporting this field do not
  // need to branch on unset values.
  state.tab_picker_mode = api::glic_private::TabPickerMode::kModal;

  if (!glic::GetGlicProviderSpec(profile).SupportsFeature(
          glic::GlicFeature::kGooglePageInvocation)) {
    return state;
  }

  // TODO(b/594410449): Gate `tab_sharing_allowed` on tab-sharing-specific
  // consent once the consent showing and acceptance flow is defined.
  state.tab_sharing_allowed =
      base::FeatureList::IsEnabled(
          extensions_features::kApiGlicPrivateTabSharing) &&
      enablement.IsEnabledAndConsented() &&
      state.ready_state == api::glic_private::ProfileReadyState::kReady;
  if (state.tab_sharing_allowed) {
    const GlicTabPickerMode configured_mode =
        kGlicTabSharingPickerModeParam.Get();
    if (configured_mode == GlicTabPickerMode::kIframe &&
        !base::FeatureList::IsEnabled(blink::features::kUnboundedElement)) {
      LOG(WARNING) << "Glic tab_picker_mode=iframe requires "
                      "blink::features::kUnboundedElement; disabling "
                      "tabSharingAllowed.";
      state.tab_sharing_allowed = false;
    } else {
      state.tab_picker_mode = ConvertTabPickerMode(configured_mode);
    }
  }

  switch (invocation_source) {
    case api::glic_private::InvocationSource::kUniversalCart:
      state.invocation_source_enabled = base::FeatureList::IsEnabled(
          extensions_features::kApiGlicAccessFromGoogleWebpage);
      break;
    case api::glic_private::InvocationSource::kPromotionPage:
      state.invocation_source_enabled = base::FeatureList::IsEnabled(
          extensions_features::kApiGlicAccessFromPromotionPage);
      break;
    case api::glic_private::InvocationSource::kWebContinuity:
      state.invocation_source_enabled = base::FeatureList::IsEnabled(
          extensions_features::kApiGlicAccessFromWebContinuity);
      break;
    case api::glic_private::InvocationSource::kUnknown:
    case api::glic_private::InvocationSource::kNone:
      state.invocation_source_enabled = false;
      break;
  }

  return state;
}

void OnEndpointFetcherResponse(
    PromptCallback callback,
    std::unique_ptr<endpoint_fetcher::EndpointFetcher> fetcher,
    std::unique_ptr<endpoint_fetcher::EndpointResponse> response) {
  if (response->error_type || response->http_status_code != 200) {
    std::move(callback).Run(
        extensions::api::glic_private::ErrorCode::kHttpError, std::nullopt,
        std::nullopt);
    return;
  }

  std::optional<base::Value> value =
      base::JSONReader::Read(response->response, 0);
  if (!value || !value->is_dict()) {
    std::move(callback).Run(
        extensions::api::glic_private::ErrorCode::kParseError, std::nullopt,
        std::nullopt);
    return;
  }

  const std::string* prompt = value->GetDict().FindString(kPrompt);

  extensions::api::glic_private::ErrorCode result =
      extensions::api::glic_private::ErrorCode::kNone;

  if (!prompt || prompt->empty()) {
    result = extensions::api::glic_private::ErrorCode::kServerMissingPrompt;
  }

  std::move(callback).Run(result,
                          prompt ? std::make_optional(*prompt) : std::nullopt,
                          ParseMetadata(value.value()));
}

void GetPromptFromId(Profile& profile,
                     const std::string& prompt_id,
                     const std::string& invocation_source,
                     PromptCallback callback) {
  // Prompt fetching is not supported in incognito profiles.
  CHECK(!profile.IsOffTheRecord());

  base::Value request_dict(base::Value::Type::DICT);
  request_dict.GetDict().Set(kPromptId, prompt_id);
  request_dict.GetDict().Set(kInvocationSource, invocation_source);

  std::string post_data;
  base::JSONWriter::Write(request_dict, &post_data);

  net::NetworkTrafficAnnotationTag traffic_annotation =
      net::DefineNetworkTrafficAnnotation("glic_private_api_prompt_fetcher", R"(
        semantics {
          sender: "Gemini in Chrome Private API"
          description:
            "Fetches prompts from the server endpoint by prompt ID."
            "The prompts are used by Google websites."
          trigger:
            "When glicPrivate.invoke is called by the Gemini in Chrome"
            "internal extension triggered by Google websites."
          data: "Prompt ID and invocation source."
          destination: GOOGLE_OWNED_SERVICE
          api_service_name: "confection.pa.googleapis.com"
          internal {
            contacts {
              email: "chrome-intelligence-core@google.com"
            }
          }
          user_data {
            type: NONE
          }
          last_reviewed: "2026-04-10"
        }
        policy {
          cookies_allowed: NO
          setting: "Can be disabled by disabling Gemini in Chrome settings."
          policy_exception_justification: "Not implemented"
        }
      )");

  auto fetcher = std::make_unique<endpoint_fetcher::EndpointFetcher>(
      profile.GetDefaultStoragePartition()
          ->GetURLLoaderFactoryForBrowserProcess(),
      IdentityManagerFactory::GetForProfile(&profile),
      endpoint_fetcher::EndpointFetcher::RequestParams::Builder(
          endpoint_fetcher::HttpMethod::kPost, traffic_annotation)
          .SetUrl(GURL(extensions_features::kProdPromptEndpointUrlParam.Get()))
          .SetAuthType(endpoint_fetcher::AuthType::OAUTH)
          .SetOAuthConsumerId(signin::OAuthConsumerId::kGlicInvokeApi)
          .SetContentType("application/json")
          .SetConsentLevel(signin::ConsentLevel::kSignin)
          .SetPostData(post_data)
          .Build());

  auto* fetcher_ptr = fetcher.get();
  fetcher_ptr->Fetch(base::BindOnce(&OnEndpointFetcherResponse,
                                    std::move(callback), std::move(fetcher)));
}

bool IsAccountConsistent(signin::IdentityManager* identity_manager,
                         content::RenderFrameHost& rfh) {
  const GURL& target_url = rfh.GetLastCommittedURL();

  // Skip check for extension URLs.
  if (target_url.SchemeIs(kExtensionScheme)) {
    return true;
  }

  // We only check account consistency for Google domains.
  bool is_google =
      google_util::IsGoogleDomainUrl(target_url, google_util::ALLOW_SUBDOMAIN,
                                     google_util::ALLOW_NON_STANDARD_PORTS);

  if (!is_google) {
    return true;
  }

  if (identity_manager &&
      identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin) &&
      !contextual_tasks::IsUrlForPrimaryAccount(identity_manager, target_url)) {
    return false;
  }
  return true;
}

content::RenderFrameHost* GetRfhForDocumentId(
    const std::string& document_id_str) {
  ExtensionApiFrameIdMap::DocumentId document_id =
      ExtensionApiFrameIdMap::DocumentIdFromString(document_id_str);
  return ExtensionApiFrameIdMap::Get()->GetRenderFrameHostByDocumentId(
      document_id);
}

std::optional<extensions::api::glic_private::ErrorCode> ValidateRenderFrameHost(
    Profile* profile,
    content::RenderFrameHost* rfh) {
  if (!profile || profile->IsOffTheRecord() || profile->ShutdownStarted()) {
    return api::glic_private::ErrorCode::kLocalGlicNotEnabled;
  }
  // Reject documents outside the primary page, e.g. in prerendered,
  // back/forward cached or fenced frame pages, or belonging to another profile.
  if (!rfh || !rfh->GetMainFrame()->IsInPrimaryMainFrame() ||
      Profile::FromBrowserContext(rfh->GetBrowserContext()) != profile) {
    return api::glic_private::ErrorCode::kLocalInvalidDocumentId;
  }
  // Subframes (e.g. Universal Cart embedded in gemini.google.com) are only
  // allowed if every ancestor is a Gemini Web frame. Otherwise another page
  // could embed a Google subframe to make Glic act on that page.
  for (content::RenderFrameHost* ancestor = rfh->GetParent(); ancestor;
       ancestor = ancestor->GetParent()) {
    if (!glic::IsGeminiOrigin(ancestor->GetLastCommittedOrigin())) {
      return api::glic_private::ErrorCode::kLocalInvalidDocumentId;
    }
  }
  if (!IsAccountConsistent(IdentityManagerFactory::GetForProfile(profile),
                           *rfh)) {
    return api::glic_private::ErrorCode::kLocalAccountMismatch;
  }
  return std::nullopt;
}

bool IsWebContinuityOriginAllowed(Profile* profile, const url::Origin& origin) {
  if (origin.opaque() || origin.scheme() != url::kHttpsScheme) {
    return false;
  }
  if (glic::IsGeminiOrigin(origin) ||
      glic::GetGuestOrigin(profile).IsSameOriginWith(origin)) {
    return true;
  }
  if (g_browser_process && g_browser_process->local_state()) {
    const std::string& preset_str = g_browser_process->local_state()->GetString(
        glic::prefs::kGlicWebContinuityOriginatingHostUrlPreset);
    if (!preset_str.empty()) {
      GURL preset_url(preset_str);
      if (preset_url.is_valid() && preset_url.SchemeIs(url::kHttpsScheme) &&
          origin.IsSameOriginWith(url::Origin::Create(preset_url))) {
        return true;
      }
    }
  }
  return false;
}

std::optional<extensions::api::glic_private::ErrorCode>
ValidateWebContinuityCaller(Profile* profile, content::RenderFrameHost* rfh) {
  // Web continuity handoff may only be initiated by a top-level Gemini Web tab,
  // never a subframe, `<webview>` guest, or non-Gemini `*.google.com` page that
  // also matches the component extension's `externally_connectable` list.
  if (!rfh || !rfh->IsInPrimaryMainFrame() ||
      WebViewGuest::FromRenderFrameHost(rfh) ||
      !IsWebContinuityOriginAllowed(profile, rfh->GetLastCommittedOrigin())) {
    return api::glic_private::ErrorCode::kLocalInvalidDocumentId;
  }
  return std::nullopt;
}

bool IsValidContextUploadUrl(const GURL& url) {
  if (!url.is_valid() || !url.SchemeIs(url::kHttpsScheme) ||
      url.has_username() || url.has_password()) {
    return false;
  }
  // LINT.IfChange(GlicContextUploadHosts)
  static constexpr std::array<std::string_view, 10> kAllowedUploadHosts = {
      "geminiweb-pa.googleapis.com",
      "preprod-geminiweb-pa.sandbox.googleapis.com",
      "autopush-geminiweb-pa-googleapis.sandbox.google.com",
      "staging-geminiweb-pa-googleapis.sandbox.google.com",
      "preprod-geminiweb-pa-googleapis.sandbox.google.com",
      "geminiweb-pa.clients6.google.com",
      "preprod-geminiweb-pa.clients6.google.com",
      "push.clients6.google.com",
      "contribution-qw.usercontent.google.com",
      "contribution-rt.usercontent.google.com",
  };
  // LINT.ThenChange(//chrome/browser/resources/glic/extension/manifest.json:GlicContextUploadHosts)
  return std::ranges::contains(kAllowedUploadHosts, url.host());
}
}  // namespace

GlicPrivateFunction::GlicPrivateFunction() = default;
GlicPrivateFunction::~GlicPrivateFunction() = default;

bool GlicPrivateFunction::AllowsTabPickerSubframe() const {
  return false;
}

bool GlicPrivateFunction::PreRunValidation(std::string* error) {
  if (!ExtensionFunction::PreRunValidation(error)) {
    return false;
  }
  if (!IsApiGlicPrivateEnabled()) {
    *error = "glicPrivate API is not enabled.";
    return false;
  }
  // Reject frame callers from the Glic component extension unless the function
  // explicitly opts into `tab_picker.html` subframe calls. (Legacy
  // `glic_private_apitest` runs non-Glic test extension pages, whereas
  // `GlicPrivateTabSharingFeatureFunction` enforces SW-only for all
  // extensions.)
  if (!AllowsTabPickerSubframe() && render_frame_host() != nullptr &&
      extension_id() == extension_misc::kGlicExtensionId) {
    *error = extensions::api::glic_private::ToString(
        extensions::api::glic_private::ErrorCode::kLocalServiceWorkerRequired);
    return false;
  }
  return true;
}

GlicPrivateGetStateFunction::GlicPrivateGetStateFunction() = default;
GlicPrivateGetStateFunction::~GlicPrivateGetStateFunction() = default;

ExtensionFunction::ResponseAction GlicPrivateGetStateFunction::Run() {
  std::optional<api::glic_private::GetState::Params> params =
      api::glic_private::GetState::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  Profile* profile = Profile::FromBrowserContext(browser_context());

  content::RenderFrameHost* rfh = GetRfhForDocumentId(params->document_id);
  std::optional<extensions::api::glic_private::ErrorCode> validation_error =
      ValidateRenderFrameHost(profile, rfh);
  if (validation_error.has_value()) {
    return RespondNow(Error(api::glic_private::ToString(*validation_error)));
  }

  api::glic_private::InvocationSource invocation_source =
      api::glic_private::InvocationSource::kNone;
  if (params->params) {
    invocation_source = params->params->invocation_source;
  }

  return RespondNow(ArgumentList(api::glic_private::GetState::Results::Create(
      CreateProfileState(profile, invocation_source))));
}

GlicPrivateInvokeFunction::GlicPrivateInvokeFunction() = default;
GlicPrivateInvokeFunction::~GlicPrivateInvokeFunction() = default;

ExtensionFunction::ResponseValue
GlicPrivateInvokeFunction::GetPromptResponseValueAndLog(
    extensions::api::glic_private::ErrorCode result) {
  GlicPrivateApiStatusCodeHistogramValue histogram_value =
      ConvertStatusCodeToHistogramValue(result);

  base::UmaHistogramEnumeration("Glic.PrivateApi.PromptRetrievalResult",
                                histogram_value);

  if (result != extensions::api::glic_private::ErrorCode::kNone) {
    return Error(api::glic_private::ToString(result));
  }

  return NoArguments();
}

ExtensionFunction::ResponseAction GlicPrivateInvokeFunction::Run() {
  std::optional<api::glic_private::Invoke::Params> params =
      api::glic_private::Invoke::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  if (params->details.invocation_source ==
      api::glic_private::InvocationSource::kUniversalCart) {
    ChromeMetricsServiceAccessor::RegisterSyntheticFieldTrial(
        kGlicApiInvokeSyntheticFieldTrialName, kUniversalCartGroupName,
        variations::SyntheticTrialAnnotationMode::kCurrentLog);
  }

  Profile* profile = Profile::FromBrowserContext(browser_context());

  api::glic_private::ProfileState profile_state =
      CreateProfileState(profile, params->details.invocation_source);
  if (!profile_state.is_enabled) {
    return RespondNow(GetPromptResponseValueAndLog(
        extensions::api::glic_private::ErrorCode::kLocalGlicNotEnabled));
  }
  if (!profile_state.invocation_source_enabled) {
    return RespondNow(
        GetPromptResponseValueAndLog(extensions::api::glic_private::ErrorCode::
                                         kLocalGlicAccessFromPageDisabled));
  }
  if (profile_state.ready_state !=
      api::glic_private::ProfileReadyState::kReady) {
    return RespondNow(GetPromptResponseValueAndLog(
        extensions::api::glic_private::ErrorCode::kLocalGlicNotReady));
  }
  if (extensions_features::kGlicRequireConsentForInvokeParam.Get() &&
      !profile_state.is_enabled_and_consented) {
    return RespondNow(
        GetPromptResponseValueAndLog(extensions::api::glic_private::ErrorCode::
                                         kLocalGlicNotEnabledAndConsented));
  }
  content::RenderFrameHost* rfh =
      GetRfhForDocumentId(params->details.document_id);
  std::optional<extensions::api::glic_private::ErrorCode> validation_error =
      ValidateRenderFrameHost(profile, rfh);
  if (validation_error.has_value()) {
    return RespondNow(GetPromptResponseValueAndLog(*validation_error));
  }

  if (params->details.invocation_source ==
      api::glic_private::InvocationSource::kWebContinuity) {
    if (!user_gesture()) {
      return RespondNow(GetPromptResponseValueAndLog(
          extensions::api::glic_private::ErrorCode::kLocalMissingUserGesture));
    }
    std::optional<extensions::api::glic_private::ErrorCode> continuity_error =
        ValidateWebContinuityCaller(profile, rfh);
    if (continuity_error.has_value()) {
      return RespondNow(GetPromptResponseValueAndLog(*continuity_error));
    }
  }

  const bool has_prompt_id =
      params->details.prompt_id && !params->details.prompt_id->empty();

  std::optional<GURL> target_url;
  if (params->details.target_url.has_value()) {
    // `targetUrl` is strictly for promptless `web-continuity` link-out
    // continuation: handle-targeted attachment (`is_new = false`) skips
    // `WaitForNavigationTask` and `GetPromptFromId` is asynchronous, so
    // combining `targetUrl` with `promptId` is rejected.
    if (params->details.invocation_source !=
            api::glic_private::InvocationSource::kWebContinuity ||
        has_prompt_id || params->details.target_url->empty() ||
        params->details.target_url->length() > kMaxTargetUrlLength) {
      return RespondNow(GetPromptResponseValueAndLog(
          extensions::api::glic_private::ErrorCode::kLocalInvalidTargetUrl));
    }
    GURL parsed_target_url(*params->details.target_url);
    if (!parsed_target_url.is_valid() ||
        !parsed_target_url.SchemeIs(url::kHttpsScheme) ||
        parsed_target_url.spec().size() > kMaxTargetUrlLength) {
      return RespondNow(GetPromptResponseValueAndLog(
          extensions::api::glic_private::ErrorCode::kLocalInvalidTargetUrl));
    }
    target_url = std::move(parsed_target_url);
  }

  glic::mojom::InvocationSource source =
      glic::mojom::InvocationSource::kUnsupported;
  std::optional<glic::mojom::FeatureMode> feature_mode;
  switch (params->details.invocation_source) {
    case api::glic_private::InvocationSource::kUniversalCart:
      source = glic::mojom::InvocationSource::kUniversalCart;
      feature_mode = glic::mojom::FeatureMode::kUniversalCart;
      break;
    case api::glic_private::InvocationSource::kPromotionPage:
      source = glic::mojom::InvocationSource::kPromotionPage;
      feature_mode = glic::mojom::FeatureMode::kPromotionPage;
      break;
    case api::glic_private::InvocationSource::kWebContinuity:
      source = glic::mojom::InvocationSource::kWebContinuity;
      // Leave `feature_mode` unset on promptless link-out so
      // `GlicInvokeHandler::RequiresClientInvoke` stays false instead of
      // sending an empty client invoke payload.
      if (has_prompt_id) {
        feature_mode = glic::mojom::FeatureMode::kWebContinuity;
      }
      break;
    default:
      return RespondNow(GetPromptResponseValueAndLog(
          extensions::api::glic_private::ErrorCode::
              kLocalInvalidInvocationSource));
  }

  glic::GlicInvokeOptions options{source};

  options.feature_mode = feature_mode;
  if (params->details.invocation_source ==
      api::glic_private::InvocationSource::kWebContinuity) {
    // Only bypass FRE blocking on promptless link-out continuation; keep
    // `kDefault` when a prompt is present so auto-submit cannot reach the web
    // client before FRE consent.
    if (!has_prompt_id) {
      options.fre_completion_wait_mode = glic::FreCompletionWaitMode::kNever;
    }
    options.supersede_if_in_progress = true;
  }
  if (params->details.conversation_id &&
      !params->details.conversation_id->empty()) {
    options.target.conversation = glic::ConversationId(
        *params->details.conversation_id, params->details.turn_id);
  } else if (params->details.invocation_source ==
             api::glic_private::InvocationSource::kWebContinuity) {
    options.target.conversation = glic::DefaultConversation();
  } else {
    options.target.conversation = glic::NewConversation();
  }

  bool in_new_tab = params->details.in_new_tab.value_or(false);

  if (!has_prompt_id) {
    if (params->details.invocation_source !=
            api::glic_private::InvocationSource::kPromotionPage &&
        params->details.invocation_source !=
            api::glic_private::InvocationSource::kWebContinuity) {
      return RespondNow(GetPromptResponseValueAndLog(
          extensions::api::glic_private::ErrorCode::kLocalMissingPromptId));
    }
  } else if (!profile_state.actuation_allowed) {
    return RespondNow(
        GetPromptResponseValueAndLog(extensions::api::glic_private::ErrorCode::
                                         kLocalGlicActuationNotAllowed));
  }

  if (params->details.invocation_source ==
          api::glic_private::InvocationSource::kWebContinuity &&
      !rfh->ConsumeTransientUserActivation()) {
    return RespondNow(GetPromptResponseValueAndLog(
        extensions::api::glic_private::ErrorCode::kLocalMissingUserGesture));
  }

  if (!has_prompt_id) {
    // Promotion page and Web Continuity invocations do not require a prompt ID.
    // We skip fetching the prompt from the server and proceed directly, passing
    // nullopt for the prompt.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&GlicPrivateInvokeFunction::OnPromptRetrieved, this,
                       std::move(options), params->details.invocation_source,
                       in_new_tab, std::move(target_url),
                       params->details.document_id,
                       extensions::api::glic_private::ErrorCode::kNone,
                       /*prompt=*/std::nullopt,
                       /*serialized_metadata=*/std::nullopt));
    return RespondLater();
  }

  GetPromptFromId(
      *profile, *params->details.prompt_id,
      InvocationSourceToString(params->details.invocation_source),
      base::BindOnce(&GlicPrivateInvokeFunction::OnPromptRetrieved, this,
                     std::move(options), params->details.invocation_source,
                     in_new_tab, std::move(target_url),
                     params->details.document_id));

  return RespondLater();
}

void GlicPrivateInvokeFunction::OnPromptRetrieved(
    glic::GlicInvokeOptions options,
    api::glic_private::InvocationSource invocation_source,
    bool in_new_tab,
    std::optional<GURL> target_url,
    const std::string& document_id,
    extensions::api::glic_private::ErrorCode result,
    std::optional<std::string> prompt,
    std::optional<std::vector<uint8_t>> serialized_metadata) {
  if (!browser_context()) {
    return;
  }

  if (result != extensions::api::glic_private::ErrorCode::kNone) {
    Respond(GetPromptResponseValueAndLog(result));
    return;
  }

  if (prompt && !prompt->empty()) {
    options.prompts.push_back(std::move(*prompt));
  }

  if (invocation_source ==
      api::glic_private::InvocationSource::kUniversalCart) {
    auto payload = glic::mojom::InvocationPayload::NewUniversalCart(
        glic::mojom::UniversalCartPayload::New(
            serialized_metadata ? std::move(*serialized_metadata)
                                : std::vector<uint8_t>()));
    options.source_or_payload = std::move(payload);
  }

  Profile* profile = Profile::FromBrowserContext(browser_context());

  content::RenderFrameHost* rfh = GetRfhForDocumentId(document_id);
  std::optional<extensions::api::glic_private::ErrorCode> validation_error =
      ValidateRenderFrameHost(profile, rfh);
  if (!validation_error.has_value() &&
      invocation_source ==
          api::glic_private::InvocationSource::kWebContinuity) {
    validation_error = ValidateWebContinuityCaller(profile, rfh);
  }
  if (validation_error.has_value()) {
    Respond(GetPromptResponseValueAndLog(*validation_error));
    return;
  }

  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(rfh);
  WebViewGuest* guest_view = WebViewGuest::FromRenderFrameHost(rfh);
  // Support invocations from a webview if it's inside ContextualTasks WebUI.
  if (guest_view && contextual_tasks::GetWebUiInterface(
                        guest_view->embedder_web_contents())) {
    web_contents = guest_view->embedder_web_contents();
  }
  tabs::TabInterface* tab_interface =
      tabs::TabInterface::MaybeGetFromContents(web_contents);

  glic::GlicKeyedService* glic_service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile,
                                                         /*create=*/true);
  if (!glic_service) {
    Respond(Error(kGlicServiceNotAvailable));
    return;
  }

  if (target_url.has_value()) {
    if (!tab_interface) {
      Respond(GetPromptResponseValueAndLog(
          extensions::api::glic_private::ErrorCode::kLocalNoActiveTab));
      return;
    }
    BrowserWindowInterface* browser_window =
        tab_interface->GetBrowserWindowInterface();
    NavigateParams nav_params =
        browser_window
            ? NavigateParams(browser_window, *target_url,
                             ui::PAGE_TRANSITION_LINK)
            : NavigateParams(profile, *target_url, ui::PAGE_TRANSITION_LINK);
    // Web continuity handoff always opens new tabs in the foreground so the
    // destination page and attached Glic panel are immediately visible
    // regardless of consent state.
    nav_params.disposition =
        in_new_tab ? ui::mojom::WindowOpenDisposition::kNewForegroundTab
                   : ui::mojom::WindowOpenDisposition::kCurrentTab;
    nav_params.window_action = NavigateParams::WindowAction::kShowWindow;
    nav_params.source_contents = web_contents;
    nav_params.initiator_origin = rfh->GetLastCommittedOrigin();
    nav_params.initiator_frame_token = rfh->GetFrameToken();
    nav_params.initiator_process_id = rfh->GetProcess()->GetDeprecatedID();
    nav_params.source_site_instance = rfh->GetSiteInstance();
    nav_params.is_renderer_initiated = true;
    nav_params.user_gesture = user_gesture();
    nav_params.original_user_gesture = user_gesture();
    rfh = nullptr;
    web_contents = nullptr;
    Navigate(&nav_params);

    tabs::TabInterface* target_tab =
        nav_params.navigated_or_inserted_contents
            ? tabs::TabInterface::MaybeGetFromContents(
                  nav_params.navigated_or_inserted_contents.get())
            : nullptr;
    if (!target_tab) {
      Respond(GetPromptResponseValueAndLog(
          extensions::api::glic_private::ErrorCode::kLocalNoActiveTab));
      return;
    }
    // Target the navigated tab by handle (`is_new = false`) rather than
    // `glic::NewTab` so `GlicInvokeHandler` opens the side panel immediately
    // instead of stalling on `WaitForNavigationTask` until the external
    // destination finishes loading.
    options.target.surface = glic::ExistingTab{target_tab->GetHandle()};
  } else if (in_new_tab) {
    BrowserWindowInterface* browser_window = nullptr;
    if (tab_interface) {
      browser_window = tab_interface->GetBrowserWindowInterface();
    } else if (contextual_tasks::ContextualTasksPanelController::
                   IsWebContentsInPanel(web_contents)) {
      browser_window = webui::GetBrowserWindowInterface(web_contents);
    }
    if (!browser_window) {
      Respond(GetPromptResponseValueAndLog(
          extensions::api::glic_private::ErrorCode::kLocalNoActiveTab));
      return;
    }
    bool open_in_foreground = true;
    if (invocation_source !=
        api::glic_private::InvocationSource::kWebContinuity) {
      extensions_features::GlicOpenNewTabDisposition disposition =
          extensions_features::kGlicOpenNewTabDispositionParam.Get();
      if (disposition ==
          extensions_features::GlicOpenNewTabDisposition::kBackground) {
        open_in_foreground = false;
      } else if (disposition == extensions_features::GlicOpenNewTabDisposition::
                                    kForegroundIfNotConsented) {
        api::glic_private::ProfileState profile_state =
            CreateProfileState(profile, invocation_source);
        open_in_foreground = !profile_state.is_enabled_and_consented ||
                             !profile_state.user_enable_actuation_on_web;
      }
    }
    options.target.surface = glic::NewTab(browser_window, open_in_foreground);
  } else {
    if (!tab_interface) {
      Respond(GetPromptResponseValueAndLog(
          extensions::api::glic_private::ErrorCode::kLocalNoActiveTab));
      return;
    }
    options.target.surface = glic::ExistingTab{tab_interface->GetHandle()};
  }

  if (invocation_source ==
          api::glic_private::InvocationSource::kWebContinuity &&
      options.prompts.empty()) {
    // Promptless web continuity only opens and binds the conversation; calling
    // `InvokeWithAutoSubmit` without a prompt would send an empty auto-submit
    // payload to the client.
    glic_service->Invoke(std::move(options));
  } else {
    glic_service->InvokeWithAutoSubmit(
        glic::InvokeWithAutoSubmitPasskeyProvider::GetPassKey(),
        std::move(options));
  }

  Respond(GetPromptResponseValueAndLog(
      extensions::api::glic_private::ErrorCode::kNone));
}

GlicPrivateHasConversationFunction::GlicPrivateHasConversationFunction() =
    default;
GlicPrivateHasConversationFunction::~GlicPrivateHasConversationFunction() =
    default;

ExtensionFunction::ResponseAction GlicPrivateHasConversationFunction::Run() {
  std::optional<api::glic_private::HasConversation::Params> params =
      api::glic_private::HasConversation::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  Profile* profile = Profile::FromBrowserContext(browser_context());
  glic::GlicKeyedService* glic_service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile,
                                                         /*create=*/true);
  if (!glic_service) {
    return RespondNow(Error(kGlicServiceNotAvailable));
  }

  return RespondNow(
      ArgumentList(api::glic_private::HasConversation::Results::Create(
          glic_service->instance_coordinator().IsConversationPresent(
              params->conversation_id))));
}

GlicPrivateHasActiveActuationTabFunction::
    GlicPrivateHasActiveActuationTabFunction() = default;
GlicPrivateHasActiveActuationTabFunction::
    ~GlicPrivateHasActiveActuationTabFunction() = default;

ExtensionFunction::ResponseAction
GlicPrivateHasActiveActuationTabFunction::Run() {
  std::optional<api::glic_private::HasActiveActuationTab::Params> params =
      api::glic_private::HasActiveActuationTab::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  Profile* profile = Profile::FromBrowserContext(browser_context());
  glic::GlicKeyedService* glic_service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile,
                                                         /*create=*/true);
  if (!glic_service) {
    return RespondNow(Error(kGlicServiceNotAvailable));
  }

  return RespondNow(
      ArgumentList(api::glic_private::HasActiveActuationTab::Results::Create(
          glic_service->instance_coordinator().HasActiveActuationTab(
              params->conversation_id))));
}

GlicPrivateActivateTabWithConversationFunction::
    GlicPrivateActivateTabWithConversationFunction() = default;
GlicPrivateActivateTabWithConversationFunction::
    ~GlicPrivateActivateTabWithConversationFunction() = default;

ExtensionFunction::ResponseAction
GlicPrivateActivateTabWithConversationFunction::Run() {
  std::optional<api::glic_private::ActivateTabWithConversation::Params> params =
      api::glic_private::ActivateTabWithConversation::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  Profile* profile = Profile::FromBrowserContext(browser_context());
  glic::GlicKeyedService* glic_service =
      glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile,
                                                         /*create=*/true);
  // Can be null if the service cannot be created for the profile (e.g.,
  // incognito).
  if (!glic_service) {
    return RespondNow(Error(kGlicServiceNotAvailable));
  }

  glic::GlicInstanceCoordinator::ActivateTabResult cxx_result =
      glic_service->instance_coordinator().ActivateTabWithConversation(
          params->conversation_id);

  switch (cxx_result) {
    case glic::GlicInstanceCoordinator::ActivateTabResult::kSuccess:
      return RespondNow(NoArguments());
    case glic::GlicInstanceCoordinator::ActivateTabResult::
        kConversationNotFound:
      return RespondNow(Error(api::glic_private::ToString(
          api::glic_private::ErrorCode::kLocalConversationNotFound)));
    case glic::GlicInstanceCoordinator::ActivateTabResult::kNoBoundTabs:
      return RespondNow(Error(api::glic_private::ToString(
          api::glic_private::ErrorCode::kLocalNoBoundTabs)));
    case glic::GlicInstanceCoordinator::ActivateTabResult::kTabNotInWindow:
      return RespondNow(Error(api::glic_private::ToString(
          api::glic_private::ErrorCode::kLocalTabNotInWindow)));
    case glic::GlicInstanceCoordinator::ActivateTabResult::kLockedFullscreen:
      return RespondNow(Error(kLockedFullscreen));
  }
}

GlicPrivateTabSharingFeatureFunction::GlicPrivateTabSharingFeatureFunction() =
    default;
GlicPrivateTabSharingFeatureFunction::~GlicPrivateTabSharingFeatureFunction() =
    default;

bool GlicPrivateTabSharingFeatureFunction::PreRunValidation(
    std::string* error) {
  if (!GlicPrivateFunction::PreRunValidation(error)) {
    return false;
  }
  if (!base::FeatureList::IsEnabled(
          extensions_features::kApiGlicPrivateTabSharing)) {
    *error = "glicPrivate tab sharing is not enabled.";
    return false;
  }
  if (!AllowsTabPickerSubframe() && render_frame_host() != nullptr) {
    *error = extensions::api::glic_private::ToString(
        extensions::api::glic_private::ErrorCode::kLocalServiceWorkerRequired);
    return false;
  }
  return true;
}

GlicPrivateSwitchConversationFunction::GlicPrivateSwitchConversationFunction() =
    default;
GlicPrivateSwitchConversationFunction::
    ~GlicPrivateSwitchConversationFunction() = default;

ExtensionFunction::ResponseAction GlicPrivateSwitchConversationFunction::Run() {
  std::optional<api::glic_private::SwitchConversation::Params> params =
      api::glic_private::SwitchConversation::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  std::optional<std::string> conversation_id;
  std::optional<std::string> conversation_title;
  std::optional<std::string> turn_id;
  if (params->info) {
    conversation_id = std::move(params->info->conversation_id);
    conversation_title = std::move(params->info->conversation_title);
    turn_id = std::move(params->info->turn_id);
  }

  Profile* profile = Profile::FromBrowserContext(browser_context());
  auto validated_rfh =
      ValidateGeminiWebRenderFrameHost(profile, params->document_id);
  if (!validated_rfh.has_value()) {
    return RespondNow(Error(validated_rfh.error()));
  }

  const glic::GlicWebDocumentSession* existing_session =
      glic::GlicWebDocumentSession::GetForCurrentDocument(*validated_rfh);
  const bool was_attached = existing_session && existing_session->IsAttached();
  const std::optional<glic::InstanceId> prev_instance_id =
      was_attached ? existing_session->instance_id() : std::nullopt;
  const std::optional<std::string> prev_conversation_id =
      was_attached ? existing_session->conversation_id() : std::nullopt;

  auto session = EnsureValidatedGeminiWebSession(profile, params->document_id,
                                                 conversation_id);
  if (!session.has_value()) {
    return RespondNow(Error(session.error()));
  }

  if (!was_attached &&
      (!conversation_id.has_value() || conversation_id->empty()) &&
      !conversation_title.has_value() && !turn_id.has_value() &&
      !(*session)->conversation_id().has_value()) {
    return RespondNow(NoArguments());
  }

  if (!(*session)->SwitchConversation(std::move(conversation_id),
                                      std::move(conversation_title),
                                      std::move(turn_id))) {
    return RespondNow(Error("Failed to switch conversation."));
  }

  // When switching from a blank zero-state instance to a conversation without
  // an existing `GlicInstance`, `SwitchWebTabConversation` reuses the instance
  // in-place without firing `OnSessionInstanceChanged`. Rotate opaque tab IDs
  // and clear `kWeb` picker state here so zero-state tokens/surfaced handles
  // do not carry over into the named conversation.
  if (was_attached && (*session)->IsAttached() &&
      (*session)->instance_id() == prev_instance_id &&
      (*session)->conversation_id() != prev_conversation_id) {
    if (GlicPrivateTabSharingEventRouter* event_router =
            GlicPrivateTabSharingEventRouter::Get(profile)) {
      event_router->OnConversationSwitchedInPlace(params->document_id);
    }
  }

  return RespondNow(NoArguments());
}

GlicPrivateRegisterConversationFunction::
    GlicPrivateRegisterConversationFunction() = default;
GlicPrivateRegisterConversationFunction::
    ~GlicPrivateRegisterConversationFunction() = default;

ExtensionFunction::ResponseAction
GlicPrivateRegisterConversationFunction::Run() {
  std::optional<api::glic_private::RegisterConversation::Params> params =
      api::glic_private::RegisterConversation::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  if (params->info.conversation_id.empty()) {
    return RespondNow(Error("conversationId must be non-empty."));
  }

  Profile* profile = Profile::FromBrowserContext(browser_context());
  auto session = EnsureValidatedGeminiWebSession(profile, params->document_id);
  if (!session.has_value()) {
    return RespondNow(Error(session.error()));
  }

  if (!(*session)->RegisterConversation(
          std::move(params->info.conversation_id),
          std::move(params->info.conversation_title),
          std::move(params->info.turn_id))) {
    return RespondNow(Error("Failed to register conversation."));
  }

  return RespondNow(NoArguments());
}

GlicPrivateGetModelQualityClientIdFunction::
    GlicPrivateGetModelQualityClientIdFunction() = default;
GlicPrivateGetModelQualityClientIdFunction::
    ~GlicPrivateGetModelQualityClientIdFunction() = default;

ExtensionFunction::ResponseAction
GlicPrivateGetModelQualityClientIdFunction::Run() {
  std::optional<api::glic_private::GetModelQualityClientId::Params> params =
      api::glic_private::GetModelQualityClientId::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  Profile* profile = Profile::FromBrowserContext(browser_context());
  auto validated_rfh =
      ValidateGeminiWebRenderFrameHost(profile, params->document_id);
  if (!validated_rfh.has_value()) {
    return RespondNow(Error(validated_rfh.error()));
  }

  PrefService* local_state =
      g_browser_process ? g_browser_process->local_state() : nullptr;
  std::string client_id =
      optimization_guide::GetOrCreateGlicModelQualityClientId(local_state);
  return RespondNow(ArgumentList(
      api::glic_private::GetModelQualityClientId::Results::Create(client_id)));
}

GlicPrivateGetContextUploadConfigFunction::
    GlicPrivateGetContextUploadConfigFunction() = default;
GlicPrivateGetContextUploadConfigFunction::
    ~GlicPrivateGetContextUploadConfigFunction() = default;

ExtensionFunction::ResponseAction
GlicPrivateGetContextUploadConfigFunction::Run() {
  std::optional<api::glic_private::GetContextUploadConfig::Params> params =
      api::glic_private::GetContextUploadConfig::Params::Create(args());
  EXTENSION_FUNCTION_VALIDATE(params);

  Profile* profile = Profile::FromBrowserContext(browser_context());
  auto validated_rfh =
      ValidateGeminiWebRenderFrameHost(profile, params->document_id);
  if (!validated_rfh.has_value()) {
    return RespondNow(Error(validated_rfh.error()));
  }

  std::optional<std::string> upload_grpc_url;
  if (!extensions_features::kGlicTabSharingSkipProcessFileParam.Get()) {
    upload_grpc_url =
        extensions_features::kGlicTabSharingUploadGrpcUrlParam.Get();
    if (!IsValidContextUploadUrl(GURL(*upload_grpc_url))) {
      return RespondNow(Error(api::glic_private::ToString(
          api::glic_private::ErrorCode::kHttpError)));
    }
  }
  std::string upload_scotty_url =
      extensions_features::kGlicTabSharingUploadScottyUrlParam.Get();
  if (!IsValidContextUploadUrl(GURL(upload_scotty_url))) {
    return RespondNow(Error(
        api::glic_private::ToString(api::glic_private::ErrorCode::kHttpError)));
  }

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  if (!identity_manager ||
      !identity_manager->HasPrimaryAccount(signin::ConsentLevel::kSignin)) {
    return RespondNow(Error("local-account-mismatch"));
  }

  CoreAccountInfo primary_account =
      identity_manager->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin);
  if (primary_account.IsEmpty()) {
    return RespondNow(Error("local-account-mismatch"));
  }

  if (params->invalidated_token && !params->invalidated_token->empty()) {
    identity_manager->RemoveAccessTokenFromCache(
        primary_account.account_id,
        signin::OAuthConsumerId::kGlicWebContextUpload,
        *params->invalidated_token);
  }

  identity_manager_observation_.Observe(identity_manager);
  access_token_fetcher_ = identity_manager->CreateAccessTokenFetcherForAccount(
      primary_account.account_id,
      signin::OAuthConsumerId::kGlicWebContextUpload,
      base::BindOnce(
          &GlicPrivateGetContextUploadConfigFunction::OnAccessTokenFetched,
          this, params->document_id, primary_account.account_id,
          std::move(upload_grpc_url), std::move(upload_scotty_url)),
      signin::AccessTokenFetcher::Mode::kImmediate);

  return RespondLater();
}

void GlicPrivateGetContextUploadConfigFunction::OnBrowserContextShutdown() {
  // Hold a self-reference because resetting `access_token_fetcher_` destroys
  // its callback, which may own the last reference to `this`.
  scoped_refptr<ExtensionFunction> keep_alive(this);
  identity_manager_observation_.Reset();
  access_token_fetcher_.reset();
}

void GlicPrivateGetContextUploadConfigFunction::OnIdentityManagerShutdown(
    signin::IdentityManager* /*identity_manager*/) {
  // Hold a self-reference because resetting `access_token_fetcher_` destroys
  // its callback, which may own the last reference to `this` before
  // `did_respond()` / `Respond()` runs.
  scoped_refptr<ExtensionFunction> keep_alive(this);
  identity_manager_observation_.Reset();
  access_token_fetcher_.reset();
  if (!did_respond() && browser_context() &&
      !browser_context()->ShutdownStarted()) {
    Respond(Error(
        api::glic_private::ToString(api::glic_private::ErrorCode::kHttpError)));
  }
}

void GlicPrivateGetContextUploadConfigFunction::OnAccessTokenFetched(
    std::string document_id,
    CoreAccountId account_id,
    std::optional<std::string> upload_grpc_url,
    std::string upload_scotty_url,
    GoogleServiceAuthError error,
    signin::AccessTokenInfo token_info) {
  scoped_refptr<ExtensionFunction> keep_alive(this);
  identity_manager_observation_.Reset();
  access_token_fetcher_.reset();

  if (!browser_context() || browser_context()->ShutdownStarted()) {
    return;
  }

  Profile* profile = Profile::FromBrowserContext(browser_context());
  auto validated_rfh = ValidateGeminiWebRenderFrameHost(profile, document_id);
  if (!validated_rfh.has_value()) {
    Respond(Error(validated_rfh.error()));
    return;
  }

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile);
  if (!identity_manager || identity_manager->GetPrimaryAccountId(
                               signin::ConsentLevel::kSignin) != account_id) {
    Respond(Error("local-account-mismatch"));
    return;
  }

  if (error.state() != GoogleServiceAuthError::NONE ||
      token_info.token.empty()) {
    Respond(Error(
        api::glic_private::ToString(api::glic_private::ErrorCode::kHttpError)));
    return;
  }

  api::glic_private::ContextUploadConfig config;
  config.upload_grpc_url = std::move(upload_grpc_url);
  config.upload_scotty_url = std::move(upload_scotty_url);
  config.auth_token = std::move(token_info.token);
  Respond(ArgumentList(
      api::glic_private::GetContextUploadConfig::Results::Create(config)));
}

bool IsValidContextUploadUrlForTesting(const GURL& url) {
  return IsValidContextUploadUrl(url);
}

}  // namespace extensions
