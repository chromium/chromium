// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "content/browser/webid/request_handler.h"

#include <algorithm>
#include <cstdint>
#include <random>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/barrier_closure.h"
#include "base/base64url.h"
#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_macros.h"
#include "base/rand_util.h"
#include "base/strings/escape.h"
#include "base/strings/stringprintf.h"
#include "base/strings/to_string.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/types/optional_util.h"
#include "base/values.h"
#include "content/browser/bad_message.h"
#include "content/browser/connection_allowlist_utils.h"
#include "content/browser/devtools/devtools_instrumentation.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/browser/webid/delegation/http_message_signature.h"
#include "content/browser/webid/delegation/jwt_signer.h"
#include "content/browser/webid/delegation/sd_jwt.h"
#include "content/browser/webid/fake_dialog_controller.h"
#include "content/browser/webid/flags.h"
#include "content/browser/webid/identity_registry.h"
#include "content/browser/webid/idp_network_request_manager.h"
#include "content/browser/webid/mappers.h"
#include "content/browser/webid/request_page_data.h"
#include "content/browser/webid/request_service.h"
#include "content/browser/webid/url_computations.h"
#include "content/browser/webid/user_info_request.h"
#include "content/browser/webid/webid_utils.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/webid/federated_embedder_login_request.h"
#include "content/public/browser/webid/federated_identity_api_permission_context_delegate.h"
#include "content/public/browser/webid/federated_identity_auto_reauthn_permission_context_delegate.h"
#include "content/public/browser/webid/federated_identity_permission_context_delegate.h"
#include "content/public/browser/webid/identity_request_account.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/page_visibility_state.h"
#include "crypto/hash.h"
#include "crypto/keypair.h"
#include "mojo/public/cpp/base/values_mojom_traits.h"
#include "net/http/http_request_headers.h"
#include "services/network/public/cpp/is_potentially_trustworthy.h"
#include "third_party/blink/public/common/webid/login_status_account.h"
#include "third_party/blink/public/common/webid/login_status_options.h"
#include "third_party/blink/public/mojom/webid/federated_request.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content::webid {

using CompleteRequestWithErrorCallback =
    base::OnceCallback<void(blink::mojom::FederatedRequestResult,
                            std::optional<RequestIdTokenStatus>,
                            bool)>;
using ErrorDialogType = IdpNetworkRequestManager::FedCmErrorDialogType;
using ErrorUrlType = IdpNetworkRequestManager::FedCmErrorUrlType;
using FederatedApiPermissionStatus =
    FederatedIdentityApiPermissionContextDelegate::PermissionStatus;
using IdentityProviderDataPtr = scoped_refptr<IdentityProviderData>;
using IdentityProviderGetInfo = AccountsFetcher::IdentityProviderGetInfo;
using IdentityRequestAccountPtr = scoped_refptr<IdentityRequestAccount>;
using LoginState = IdentityRequestAccount::LoginState;
using MediationRequirement = ::password_manager::CredentialMediationRequirement;
using RpMode = blink::mojom::RpMode;
using SignInMode = IdentityRequestAccount::SignInMode;
using TokenError = IdentityCredentialTokenError;
using TokenResponseType = IdpNetworkRequestManager::FedCmTokenResponseType;
using TokenStatus = RequestIdTokenStatus;
using base::Value;
using blink::mojom::FederatedRequestResult;
using blink::mojom::IdentityProviderConfig;
using blink::mojom::IdentityProviderGetParametersPtr;
using blink::mojom::IdentityProviderRequestOptionsPtr;
using blink::mojom::RegisterIdpStatus;
using blink::mojom::RequestTokenStatus;
using blink::mojom::RequestUserInfoStatus;

namespace {
static constexpr base::TimeDelta kTokenRequestDelay = base::Seconds(3);
static constexpr base::TimeDelta kMaxRejectionTime = base::Seconds(60);

// Users spend less time on Android to dismiss the UI. Given the difference, we
// use two set of values. The values are calculated based on UMA data to follow
// lognormal distribution.
#if BUILDFLAG(IS_ANDROID)
static constexpr double kRejectionLogNormalMu = 7.4;
static constexpr double kRejectionLogNormalSigma = 1.24;
#else
static constexpr double kRejectionLogNormalMu = 8.6;
static constexpr double kRejectionLogNormalSigma = 1.4;
#endif  // BUILDFLAG(IS_ANDROID)

// The time from when the accounts dialog is shown to when a user explicitly
// closes it follows normal distribution. To make the random failures
// indistinguishable from user declines, we use lognormal distribution to
// generate the random number.
base::TimeDelta GetRandomRejectionTime() {
  base::RandomBitGenerator generator;
  std::lognormal_distribution<double> distribution(kRejectionLogNormalMu,
                                                   kRejectionLogNormalSigma);

  base::TimeDelta rejection_time =
      base::Seconds(distribution(generator) / 1000);

  return std::min(kMaxRejectionTime, rejection_time);
}

std::string FormatOriginForDisplay(const url::Origin& origin) {
  return FormatUrlToSite(origin.GetURL());
}

std::string GetTopFrameOriginForDisplay(const url::Origin& top_frame_origin) {
  return FormatOriginForDisplay(top_frame_origin);
}

bool IsFrameActive(RenderFrameHost* frame) {
  return frame && frame->IsActive();
}

bool IsFrameVisible(RenderFrameHost* frame) {
  return frame && frame->IsActive() &&
         frame->GetVisibilityState() == PageVisibilityState::kVisible;
}

bool CanBypassPermissionStatusCheck(
    const blink::mojom::RpMode& rp_mode,
    const MediationRequirement& mediation_requirement) {
  // Embargo or browser settings should not affect active mode. Since
  // conditional flow isn't intrusive which was the main reason we added such
  // controls, we can bypass the check for it as well.
  return rp_mode == RpMode::kActive ||
         (IsAutofillEnabled() &&
          mediation_requirement == MediationRequirement::kConditional);
}

bool CompareAccountsForDisplay(const IdentityRequestAccountPtr& account1,
                               const IdentityRequestAccountPtr& account2) {
  // Show filtered accounts after valid ones.
  if (account1->is_filtered_out || account2->is_filtered_out) {
    return !account1->is_filtered_out;
  }
  // Show newly logged in accounts, if any.
  bool is_account1_new = account1->display_priority ==
                         IdentityRequestAccount::DisplayPriority::kNew;
  bool is_account2_new = account2->display_priority ==
                         IdentityRequestAccount::DisplayPriority::kNew;
  if (is_account1_new || is_account2_new) {
    return !is_account2_new;
  }
  // Show returning accounts before non-returning.
  if (account1->idp_claimed_login_state.value_or(
          account1->browser_trusted_login_state) == LoginState::kSignUp ||
      account2->idp_claimed_login_state.value_or(
          account2->browser_trusted_login_state) == LoginState::kSignUp) {
    return account1->idp_claimed_login_state.value_or(
               account1->browser_trusted_login_state) == LoginState::kSignIn;
  }
  // Within returning accounts, prefer those with last used timestamp.
  if (!account1->last_used_timestamp || !account2->last_used_timestamp) {
    return !!account1->last_used_timestamp;
  }
  // If both have last used timestamp, prefer the latest.
  return *account1->last_used_timestamp > *account2->last_used_timestamp;
}

// Returns the Delegation API's issuance request to `issuance_url` for a token
// of `format` about `account_id`: its JSON body, and the headers that sign it
// with HTTP Message Signatures using `holder_key`, which they carry in
// `Signature-Key`.
// https://w3c-fedid.github.io/delegation/#fetching
std::pair<std::string, net::HttpRequestHeaders> CreateIssuanceRequest(
    const GURL& issuance_url,
    std::string_view format,
    std::string_view account_id,
    const crypto::keypair::PrivateKey& holder_key) {
  std::string body = *base::WriteJson(
      base::DictValue().Set("format", format).Set("account_id", account_id));
  net::HttpRequestHeaders headers =
      CreateMessageSignatureHeaders(issuance_url, body, holder_key);
  return {std::move(body), std::move(headers)};
}

std::vector<uint8_t> Sha256(std::string_view data) {
  auto hash = crypto::hash::Sha256(base::as_byte_span(data));
  return std::vector<uint8_t>(hash.begin(), hash.end());
}

// Binds the delegated credential `token`, which the issuer bound to
// `holder_key`, to the RP at `audience` and to `idp`'s nonce, disclosing only
// `idp`'s fields. Returns the presentation, or the status to fail the request
// with.
// https://w3c-fedid.github.io/delegation/#presenting
base::expected<base::Value, std::optional<TokenStatus>>
PresentDelegatedCredential(
    const blink::mojom::IdentityProviderRequestOptions& idp,
    const base::Value& token,
    const std::string& audience,
    crypto::keypair::PrivateKey holder_key) {
  if (!token.is_string()) {
    return base::unexpected(TokenStatus::kIdTokenInvalidResponse);
  }
  std::optional<base::ListValue> parsed =
      sdjwt::SdJwt::Parse(token.GetString());
  std::optional<sdjwt::SdJwt> sd_jwt =
      parsed ? sdjwt::SdJwt::From(*parsed) : std::nullopt;
  if (!sd_jwt) {
    // TODO(crbug.com/380367784): introduce and use a more specific
    // TokenStatus type for SD-JWTs.
    return base::unexpected(std::nullopt);
  }
  std::optional<sdjwt::SdJwtKb> presentation = sd_jwt->Present(
      idp.fields.value_or(std::vector<std::string>{
          kDefaultFieldName, kDefaultFieldEmail, kDefaultFieldPicture}),
      audience, idp.nonce, /*iat=*/base::Time::Now(),
      base::BindRepeating(Sha256),
      sdjwt::CreateJwtSigner(std::move(holder_key)));
  if (!presentation) {
    return base::unexpected(std::nullopt);
  }
  return base::Value(presentation->Serialize());
}

}  // namespace

RequestHandler::FetchData::FetchData() = default;
RequestHandler::FetchData::~FetchData() = default;

RequestHandler::AutoReauthnInfo::AutoReauthnInfo() = default;
RequestHandler::AutoReauthnInfo::~AutoReauthnInfo() = default;
RequestHandler::AutoReauthnInfo::AutoReauthnInfo(const AutoReauthnInfo&) =
    default;
RequestHandler::AutoReauthnInfo& RequestHandler::AutoReauthnInfo::operator=(
    const AutoReauthnInfo&) = default;

RequestHandler::RequestHandler(RenderFrameHost* rfh,
                               RequestService& request_service)
    : render_frame_host_(rfh),
      request_service_(request_service),
      perfetto_track_(CreatePerfettoTrackForFedCM(this)),
      req_(base::MakeRefCounted<Request>()) {
  receivers_.set_disconnect_handler(base::BindRepeating(
      &RequestHandler::OnConnectionError, base::Unretained(this)));
}

RequestHandler::~RequestHandler() {
  // Ensures key data members are destructed in proper order and resolves any
  // pending promise.
  if (request_token_callback_) {
    CompleteRequestWithError(FederatedRequestResult::kError,
                             TokenStatus::kUnhandledRequest,
                             /*should_delay_callback=*/false);
  }
}

void RequestHandler::BindReceiver(
    mojo::PendingReceiver<blink::mojom::FederatedRequest> pending_receiver) {
  receivers_.Add(this, std::move(pending_receiver));
}

void RequestHandler::Abort() {
  if (!request_token_callback_) {
    // This can happen if the renderer requested an abort() after the browser
    // invoked the callback but before the renderer received the callback.
    return;
  }

  // Dialog will be hidden by the destructor of the dialog controller in
  // RequestService, triggered by CompleteRequest.

  CompleteRequestWithError(FederatedRequestResult::kCanceled,
                           TokenStatus::kAborted,
                           /*should_delay_callback=*/false);
}

void RequestHandler::OnConnectionError() {
  // If the renderer disconnected the FederatedRequest pipe without calling
  // Abort(), it means the frame was detached, the tab was closed, or the
  // renderer crashed. We complete the request with an error, which will
  // correctly record a `kUnhandledRequest` fallback metric and trigger the
  // service-level cleanup.
  CompleteRequestWithError(FederatedRequestResult::kError,
                           TokenStatus::kUnhandledRequest,
                           /*should_delay_callback=*/false);
}

bool RequestHandler::RequestToken(scoped_refptr<Request> req,
                                  RequestTokenCallback callback) {
  CHECK(!HasPendingRequest());
  req_ = std::move(req);

  bool intercept = false;
  bool should_complete_request_immediately = false;
  devtools_instrumentation::WillSendFedCmRequest(
      render_frame_host(), &intercept, &should_complete_request_immediately);
  should_complete_request_immediately =
      (intercept && should_complete_request_immediately) ||
      api_permission_delegate()->ShouldCompleteRequestImmediately();

  if (IsIdPRegistrationEnabled() && req_->providers().empty()) {
    render_frame_host().AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kError,
        "No identity providers are registered.");
    base::TimeDelta delay;
    if (!should_complete_request_immediately) {
      delay = GetRandomRejectionTime();
    }
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(std::move(callback), RequestTokenStatus::kError,
                       std::nullopt, std::nullopt,
                       /*error=*/nullptr,
                       /*is_auto_selected=*/false),
        delay);
    return true;
  }

  if (!render_frame_host().GetPage().IsPrimary()) {
    // This should not be possible but seems to be happening, so we log
    // the lifecycle state for further investigation.
    RenderFrameHostImpl* host_impl =
        static_cast<RenderFrameHostImpl*>(&render_frame_host());

    RecordLifecycleStateFailureReason(
        LifecycleStateImplLifecycleStateImplToFedCmLifecycleStateFailureReason(
            host_impl->lifecycle_state()));
    std::move(callback).Run(RequestTokenStatus::kError, std::nullopt,
                            std::nullopt,
                            /*error=*/nullptr,
                            /*is_auto_selected=*/false);
    return false;
  }

  // From here on out, all failures go through CompleteRequest, so this is
  // where we start the trace event.
  TRACE_EVENT_BEGIN("content.fedcm", "FedCM get", perfetto_track_);

  should_complete_request_immediately_ = should_complete_request_immediately;
  request_token_callback_ = std::move(callback);
  GetPageData(render_frame_host().GetPage())->SetPendingRequestHandler(this);
  network_manager_ = request_service_->CreateNetworkManager();

  start_time_ = base::TimeTicks::Now();
  if (!fedcm_metrics_) {
    fedcm_metrics_ = CreateFedCmMetrics();
  }
  fedcm_metrics_->RecordHasNonce(req_->idps_with_nonce());
  fedcm_metrics_->RecordHasNonceOutsideParamsOnly(
      req_->idps_with_nonce_outside_params_only());

  if (req_->rp_mode() == RpMode::kActive &&
      !req_->had_transient_user_activation()) {
    CompleteRequestWithError(
        FederatedRequestResult::kMissingTransientUserActivation,
        TokenStatus::kMissingTransientUserActivation,
        /*should_delay_callback=*/false);
    return false;
  }

  if (origin().opaque()) {
    CompleteRequestWithError(
        FederatedRequestResult::kRelyingPartyOriginIsOpaque,
        TokenStatus::kRpOriginIsOpaque,
        /*should_delay_callback=*/false);
    return false;
  }

  if (!IsActiveModeMultipleIdentityProvidersEnabled() &&
      req_->rp_mode() == RpMode::kActive && req_->providers().size() > 1u) {
    render_frame_host().AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kError,
        "Active mode is not currently supported with multiple identity "
        "providers.");
    // Delay rejection when the extra providers came from registered IdPs so
    // the page cannot distinguish whether (or how many) IdPs are registered.
    const size_t num_explicit_idps =
        std::ranges::count_if(req_->providers(), [](const auto& provider) {
          return !provider->config->from_idp_registration_api;
        });
    const bool should_delay_rejection = num_explicit_idps <= 1u;
    CompleteRequestWithError(FederatedRequestResult::kError,
                             /*token_status=*/std::nullopt,
                             should_delay_rejection);
    return should_delay_rejection;
  }

  FederatedApiPermissionStatus permission_status = GetApiPermissionStatus();

  if (!CanBypassPermissionStatusCheck(req_->rp_mode(),
                                      req_->mediation_requirement())) {
    if (permission_status != FederatedApiPermissionStatus::GRANTED) {
      std::pair<FederatedRequestResult, TokenStatus> resultAndTokenStatus =
          PermissionStatusToRequestResultAndTokenStatus(permission_status);
      CompleteRequestWithError(resultAndTokenStatus.first,
                               resultAndTokenStatus.second,
                               /*should_delay_callback=*/true);
      return true;
    }
  }

  request_service_->IncrementNumRequests();

  std::set<GURL> unique_idps;
  for (const auto& idp_ptr : req_->providers()) {
    // Throw an error if duplicate IDPs are specified.
    const bool is_unique_idp =
        unique_idps.insert(idp_ptr->config->config_url).second;
    if (!is_unique_idp) {
      CompleteRequestWithError(FederatedRequestResult::kError,
                               /*token_status=*/std::nullopt,
                               /*should_delay_callback=*/false);
      return false;
    }

    url::Origin idp_origin = url::Origin::Create(idp_ptr->config->config_url);
    if (!network::IsOriginPotentiallyTrustworthy(idp_origin)) {
      CompleteRequestWithError(
          FederatedRequestResult::kIdpNotPotentiallyTrustworthy,
          TokenStatus::kIdpNotPotentiallyTrustworthy,
          /*should_delay_callback=*/false);
      return false;
    }
  }

  bool any_idp_has_custom_scopes = false;
  bool any_idp_has_parameters = false;
  for (const auto& idp_ptr : req_->providers()) {
    bool has_failing_idp_signin_status =
        ShouldFailAccountsEndpointRequestBecauseNotSignedInWithIdp(
            idp_ptr->config->config_url, permission_delegate());

    if (has_failing_idp_signin_status) {
      if (req_->rp_mode() == blink::mojom::RpMode::kPassive) {
        // In the multi IDP case, we do not want to complete the request
        // right away as there are other IDPs which may be logged in. But we
        // also do not want to fetch this IDP.
        unique_idps.erase(idp_ptr->config->config_url);
        continue;
      } else if (req_->rp_mode() == blink::mojom::RpMode::kActive) {
        // We fail sooner before, but just to double check, we assert that
        // we are inside a user gesture here again.
        CHECK(req_->had_transient_user_activation());
      }
    }
    if (ShouldFailBeforeFetchingAccounts(idp_ptr->config->config_url)) {
      // In the multi IDP case, we do not want to complete the request right
      // away as there are other IDPs which may be logged in. But we also do
      // not want to fetch this IDP.
      unique_idps.erase(idp_ptr->config->config_url);
      continue;
    }

    any_idp_has_custom_scopes = any_idp_has_custom_scopes ||
                                GetDisclosureFields(idp_ptr->fields).empty();
    any_idp_has_parameters = any_idp_has_parameters || idp_ptr->params_json;

    blink::mojom::RpContext rp_context = req_->rp_context();
    blink::mojom::RpMode rp_mode = req_->rp_mode();
    const GURL& idp_config_url = idp_ptr->config->config_url;
    std::optional<blink::mojom::Format> format =
        IsDelegationEnabled() ? idp_ptr->format : std::nullopt;
    token_request_get_infos_.emplace(
        idp_config_url,
        IdentityProviderGetInfo(idp_ptr->Clone(), rp_context, rp_mode, format));
  }

  if (any_idp_has_parameters || any_idp_has_custom_scopes) {
    RpParameters parameters;
    if (any_idp_has_custom_scopes && any_idp_has_parameters) {
      parameters = RpParameters::kHasParametersAndNonDefaultScope;
    } else if (any_idp_has_parameters) {
      parameters = RpParameters::kHasParameters;
    } else {
      CHECK(any_idp_has_custom_scopes, base::NotFatalUntil::M163);
      parameters = RpParameters::kHasNonDefaultScope;
    }
    fedcm_metrics_->RecordRpParameters(parameters);
  }

  if (unique_idps.empty()) {
    // At this point either all IDPs are signed out or mediation:silent was used
    // and there are no returning accounts.
    auto result = req_->mediation_requirement() == MediationRequirement::kSilent
                      ? FederatedRequestResult::kSilentMediationFailure
                      : FederatedRequestResult::kNotSignedInWithIdp;
    auto token_status =
        req_->mediation_requirement() == MediationRequirement::kSilent
            ? TokenStatus::kSilentMediationFailure
            : TokenStatus::kNotSignedInWithIdp;
    CompleteRequestWithError(result, token_status,
                             /*should_delay_callback=*/true);
    return true;
  }

  // Show loading dialog while fetching endpoints if it is a active flow. This
  // is needed even if the LoginStatus is "logged-out" because we need to fetch
  // the config file to get the login_url which may take some time.
  if (req_->rp_mode() == RpMode::kActive) {
    CHECK_GT(req_->idp_order().size(), 0u);
    // If there is more than 1 IDP, do not show the IDP info in the loading
    // dialog.
    std::string idp_for_display =
        req_->idp_order().size() == 1u
            ? FormatOriginForDisplay(url::Origin::Create(req_->idp_order()[0]))
            : "";
    blink::mojom::RpContext rp_context = req_->rp_context();
    if (!RunDialogCallAndCheckAlive([&]() {
          return GetDialogController()->ShowLoadingDialog(
              CreateRpData(/*client_metadata_received=*/false), idp_for_display,
              rp_context, req_->rp_mode(),
              base::BindOnce(&RequestHandler::OnDialogDismissed,
                             weak_ptr_factory_.GetWeakPtr()));
        })) {
      return false;
    }
    did_show_ui_ = true;
  }

  fedcm_metrics_->RecordIdentityProvidersCount(req_->idp_order().size());

  CHECK(!unique_idps.empty());
  if (req_->rp_mode() == RpMode::kPassive && req_->idp_order().size() == 1u) {
    GetDialogController()->GetPassiveDialogVolume(
        base::BindOnce(&RequestHandler::OnGetPassiveDialogVolume,
                       weak_ptr_factory_.GetWeakPtr(), std::move(unique_idps)));
    return true;
  }
  FetchEndpointsForIdps(std::move(unique_idps));
  return true;
}

void RequestHandler::OnIdpSigninStatusReceived(
    const url::Origin& idp_config_origin,
    bool idp_signin_status) {
  if (!idp_signin_status) {
    return;
  }

  for (const auto& [get_idp_config_url, get_info] : token_request_get_infos_) {
    if (url::Origin::Create(get_idp_config_url) == idp_config_origin) {
      permission_delegate()->RemoveIdpSigninStatusObserver(this);
      idps_user_tried_to_signin_to_.insert(get_idp_config_url);
      FetchEndpointsForIdps({get_idp_config_url});
      break;
    }
  }
}

bool RequestHandler::HasPendingRequest() const {
  RequestPageData* page_data = GetPageData(render_frame_host().GetPage());
  bool has_pending_request = page_data->PendingRequestHandler() != nullptr;
  CHECK(has_pending_request || !request_token_callback_,
        base::NotFatalUntil::M163);
  return has_pending_request;
}

void RequestHandler::FetchEndpointsForIdps(
    const std::set<GURL>& idp_config_urls) {
  int icon_ideal_size =
      GetDialogController()->GetBrandIconIdealSize(req_->rp_mode());
  int icon_minimum_size =
      GetDialogController()->GetBrandIconMinimumSize(req_->rp_mode());
  std::set<GURL> pending_idps = std::move(fetch_data_.pending_idps);
  pending_idps.insert(idp_config_urls.begin(), idp_config_urls.end());
  fetch_data_ = FetchData();
  fetch_data_.pending_idps = std::move(pending_idps);

  std::vector<ConfigFetcher::FetchRequest> idps;
  for (const auto& idp : idp_config_urls) {
    auto idp_get = token_request_get_infos_.find(idp);
    CHECK(idp_get != token_request_get_infos_.end());
    idps.emplace_back(
        idp, idp_get->second.provider->config->from_idp_registration_api);
  }

  fedcm_accounts_fetcher_ = std::make_unique<AccountsFetcher>(
      render_frame_host(), network_manager_.get(), api_permission_delegate(),
      permission_delegate(),
      AccountsFetcher::FedCmFetchingParams(req_->rp_mode(), icon_ideal_size,
                                           icon_minimum_size,
                                           req_->mediation_requirement()),
      base::BindOnce(&RequestHandler::OnAccountsResultsReceived,
                     weak_ptr_factory_.GetWeakPtr()));

  // When retrying (e.g. after IDP sign-in failure popup), there is only 1 IDP
  // requested and its .well-known and config endpoints/metadata are already
  // cached in `idp_infos_`. In this case, bypass ConfigFetcher and directly
  // fetch accounts for the cached IDP.
  if (idps.size() == 1u) {
    auto it = idp_infos_.find(idps[0].identity_provider_config_url);
    if (it != idp_infos_.end() && it->second) {
      // Recompute the login status instead of relying on the cached value, so
      // that a credentialed accounts request is never sent to an IdP the user
      // is logged out of. If the user is still logged out, fall through to the
      // full fetch below, which handles logged-out IdPs.
      it->second->has_failing_idp_signin_status =
          ShouldFailAccountsEndpointRequestBecauseNotSignedInWithIdp(
              idps[0].identity_provider_config_url, permission_delegate());
      if (!it->second->has_failing_idp_signin_status) {
        std::vector<std::unique_ptr<IdentityProviderInfo>> cached_idp_infos;
        cached_idp_infos.push_back(
            std::make_unique<IdentityProviderInfo>(*it->second));
        fedcm_accounts_fetcher_->FetchAccountsForIdps(
            cached_idp_infos, token_request_get_infos_, fedcm_metrics_.get(),
            GetEmbeddingOrigin(),
            base::BindRepeating(&RequestHandler::FilterAccounts,
                                weak_ptr_factory_.GetWeakPtr()));
        return;
      }
    }
  }

  fedcm_accounts_fetcher_->FetchEndpointsForIdps(
      idps, token_request_get_infos_, fedcm_metrics_.get(),
      GetEmbeddingOrigin(),
      base::BindRepeating(&RequestHandler::FilterAccounts,
                          weak_ptr_factory_.GetWeakPtr()));
}

void RequestHandler::FilterAccounts(
    const GURL& idp_config_url,
    const GURL& idp_login_url,
    std::vector<IdentityRequestAccountPtr>& accounts) {
  // In active mode with multiple IdPs, filtered out accounts are kept and shown
  // greyed out in the account chooser, so that every IdP which was sent a
  // credentialed request is visible to the user. An IdP whose accounts are all
  // filtered out is therefore not treated as a mismatch.
  if (IsMultiIdpActiveMode()) {
    return;
  }

  auto filter = [](const IdentityRequestAccountPtr& account) {
    return account->is_filtered_out;
  };
  if (idps_user_tried_to_signin_to_.find(idp_config_url) ==
          idps_user_tried_to_signin_to_.end() ||
      login_url_ != idp_login_url) {
    std::erase_if(accounts, filter);
  } else {
    // If the user is logging in to new accounts, only show filtered
    // accounts if there are no new unfiltered accounts. This includes in
    // particular the case where all accounts are filtered out.
    size_t new_unfiltered =
        std::count_if(accounts.begin(), accounts.end(),
                      [&](const IdentityRequestAccountPtr& account) {
                        return !account->is_filtered_out &&
                               account_ids_before_login_.find(account->id) ==
                                   account_ids_before_login_.end();
                      });
    if (new_unfiltered > 0u) {
      std::erase_if(accounts, filter);
    }
  }
}

void RequestHandler::OnAccountsResultsReceived(
    base::TimeTicks well_known_and_config_fetched_time,
    std::vector<AccountsFetcher::Result> results) {
  if (!well_known_and_config_fetched_time.is_null()) {
    SetWellKnownAndConfigFetchedTime(well_known_and_config_fetched_time);
  }

  for (auto& result : results) {
    if (result.accounts_fetched_time != base::TimeTicks()) {
      SetAccountsFetchedTime(result.accounts_fetched_time);
    }
    if (result.client_metadata_fetched_time != base::TimeTicks()) {
      SetClientMetadataFetchedTime(result.client_metadata_fetched_time);
    }

    if (result.show_active_mode_modal_dialog) {
      MaybeShowActiveModeModalDialog(result.idp_config_url,
                                     result.idp_info->metadata.idp_login_url);
      continue;
    }

    if (result.use_native_app_ui) {
      CHECK_EQ(results.size(), 1u);
      MaybeShowNativeAppUi(std::move(result.idp_info));
      continue;
    }

    if (result.error) {
      OnFetchDataForIdpFailed(std::move(result.idp_info), *result.error,
                              result.token_status,
                              result.should_delay_callback);
      continue;
    }

    if (result.has_no_accounts) {
      OnIdpWithoutAccounts(std::move(result.idp_info));
      continue;
    }

    // Success
    CHECK(result.accounts.has_value());
    result.idp_info->filtered_accounts = std::move(result.filtered_accounts);
    OnFetchDataForIdpSucceeded(std::move(*result.accounts),
                               std::move(result.idp_info));
  }
}

bool RequestHandler::CanShowContinueOnPopup() const {
  if (req_->mediation_requirement() == MediationRequirement::kConditional) {
    // Because conditional mediation always requires a user gesture to sign in,
    // we can always allow the continuation popup.
    return true;
  }

  if (req_->mediation_requirement() == MediationRequirement::kSilent) {
    return false;
  }

  if (req_->mediation_requirement() == MediationRequirement::kRequired) {
    // In this case, we always have a user gesture (the user had to choose
    // an account), so we can show a popup.
    return true;
  }

  if (identity_selection_type_ == kExplicit) {
    return true;
  }

  return req_->had_transient_user_activation();
}

UseOtherAccountResult RequestHandler::ComputeUseOtherAccountResult(
    blink::mojom::FederatedRequestResult result,
    const std::optional<GURL>& selected_idp_config_url) {
  if (result != FederatedRequestResult::kSuccess) {
    return UseOtherAccountResult::kUserDoesNotSignIn;
  }

  CHECK(selected_idp_config_url);
  if (IsEndpointSameOrigin(*selected_idp_config_url, login_url_) &&
      !account_ids_before_login_.contains(account_id_)) {
    return UseOtherAccountResult::kUserSignsInWithNewAccount;
  }
  return UseOtherAccountResult::kUserSignsInWithExistingAccount;
}

void RequestHandler::OnFetchDataForIdpSucceeded(
    IdpNetworkRequestManager::AccountsResponse accounts,
    std::unique_ptr<IdentityProviderInfo> idp_info) {
  fetch_data_.did_succeed_for_at_least_one_idp = true;

  const GURL& idp_config_url = idp_info->provider->config->config_url;
  // If the IDP data existed before, we need to remove the old accounts data.
  // This can happen with the 'use other account' feature.
  if (idp_infos_.find(idp_config_url) != idp_infos_.end()) {
    std::erase_if(accounts_, [&idp_config_url](const auto& account) {
      return account->identity_provider->idp_metadata.config_url ==
             idp_config_url;
    });
    std::erase_if(filtered_accounts_, [&idp_config_url](const auto& account) {
      return account->identity_provider->idp_metadata.config_url ==
             idp_config_url;
    });
  }
  idp_info->accounts = std::move(accounts.accounts);
  idp_infos_[idp_config_url] = std::move(idp_info);

  fetch_data_.pending_idps.erase(idp_config_url);
  MaybeShowAccountsDialog();
}

void RequestHandler::SetWellKnownAndConfigFetchedTime(base::TimeTicks time) {
  well_known_and_config_fetched_time_ = time;
  fedcm_metrics_->RecordWellKnownAndConfigFetchTime(
      well_known_and_config_fetched_time_ - start_time_);
}

void RequestHandler::OnFetchDataForIdpFailed(
    const std::unique_ptr<IdentityProviderInfo> idp_info,
    blink::mojom::FederatedRequestResult result,
    std::optional<RequestIdTokenStatus> token_status,
    bool should_delay_callback) {
  const GURL& idp_config_url = idp_info->provider->config->config_url;
  fetch_data_.pending_idps.erase(idp_config_url);

  if (fetch_data_.pending_idps.empty() &&
      !fetch_data_.did_succeed_for_at_least_one_idp) {
    // In active mode with multiple IdPs, IdPs without accounts (logged out or
    // with a login status mismatch) that were already handled must still be
    // shown, unless the page is not visible, in which case no UI should be
    // shown.
    //
    // This is not expected to happen today: well-known and config fetch errors
    // are added to the results while the configs are processed, before any IdP
    // without accounts, so they are never handled last. Errors that come after
    // the accounts fetch are added later, but in this mode a failed accounts
    // fetch becomes a login status mismatch (logged-in IdP) or a logged-out IdP
    // (unknown login status), and mediation: silent is not allowed in active
    // mode, which leaves only kRpPageNotVisible. This check makes sure that the
    // request does not fail too early if that changes.
    if (IsMultiIdpActiveMode() && !idp_infos_.empty() &&
        result != FederatedRequestResult::kRpPageNotVisible) {
      AddDevToolsIssue(result);
      AddConsoleErrorMessage(result);
      ShowUiForIdpsWithoutAccounts();
      return;
    }
    CompleteRequestWithError(result, token_status, should_delay_callback);
    return;
  }

  AddDevToolsIssue(result);
  AddConsoleErrorMessage(result);

  // We do not call both OnFetchDataForIdpFailed() after OnFetchDataSucceeded()
  // for the same IDP.
  CHECK(idp_infos_.find(idp_config_url) == idp_infos_.end(),
        base::NotFatalUntil::M163);
  MaybeShowAccountsDialog();
}

const std::optional<std::vector<IdentityRequestAccountPtr>>
RequestHandler::GetAutofillSuggestions() const {
  // Requires conditional FedCM to be enabled.
  if (!IsAutofillEnabled()) {
    return std::nullopt;
  }

  // There isn't a request hanging.
  if (!HasPendingRequest()) {
    return std::nullopt;
  }

  // We only augment autofill when it is a conditional mediation request.
  if (req_->mediation_requirement() != MediationRequirement::kConditional) {
    return std::nullopt;
  }

  return GetAccounts();
}

void RequestHandler::AssembleAndSortAccounts() {
  idp_data_for_display_.clear();
  filtered_accounts_.clear();

  for (const auto& idp : req_->idp_order()) {
    auto idp_info_it = idp_infos_.find(idp);
    if (idp_info_it == idp_infos_.end()) {
      continue;
    }
    IdentityProviderInfo& idp_info = *idp_info_it->second;
    if (idp_info.data) {
      idp_info.data->idp_metadata.has_filtered_out_account = false;
      idp_data_for_display_.push_back(idp_info.data);
    }
    accounts_.insert(accounts_.end(),
                     std::make_move_iterator(idp_info.accounts.begin()),
                     std::make_move_iterator(idp_info.accounts.end()));
    idp_info.accounts.clear();
    filtered_accounts_.insert(
        filtered_accounts_.end(),
        std::make_move_iterator(idp_info.filtered_accounts.begin()),
        std::make_move_iterator(idp_info.filtered_accounts.end()));
    idp_info.filtered_accounts.clear();
  }

  // Set the display priority for newly logged in accounts before sorting so
  // the comparator can inspect `display_priority` directly.
  for (const auto& account : accounts_) {
    if (IsNewlyLoggedIn(*account)) {
      account->display_priority = IdentityRequestAccount::DisplayPriority::kNew;
    } else {
      account->display_priority =
          IdentityRequestAccount::DisplayPriority::kRegular;
    }
    if (account->is_filtered_out) {
      account->identity_provider->idp_metadata.has_filtered_out_account = true;
    }
  }

  std::stable_sort(accounts_.begin(), accounts_.end(),
                   &CompareAccountsForDisplay);
}

RequestHandler::AutoReauthnInfo RequestHandler::CheckAutoReauthnEligibility() {
  AutoReauthnInfo result;

  // TODO(crbug.com/40246099): Handle auto_reauthn_ for multi IDP.
  // TODO(crbug.com/380367784): Handle auto_reauthn_ for delegated IdP.
  bool auto_reauthn_enabled =
      req_->mediation_requirement() != MediationRequirement::kRequired;

  if (!auto_reauthn_enabled) {
    return result;
  }

  bool is_auto_reauthn_setting_enabled =
      auto_reauthn_permission_delegate()->IsAutoReauthnSettingEnabled();
  bool is_auto_reauthn_embargoed =
      auto_reauthn_permission_delegate()->IsAutoReauthnEmbargoed(
          GetEmbeddingOrigin());
  bool is_auto_reauthn_blocked_by_embedder =
      auto_reauthn_permission_delegate()->IsAutoReauthnDisabledByEmbedder(
          WebContents::FromRenderFrameHost(&render_frame_host()));

  if (is_auto_reauthn_embargoed) {
    // See `kFederatedIdentityAutoReauthnEmbargoDuration`.
    render_frame_host().AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kInfo,
        "Auto re-authn was previously triggered less than 10 minutes ago. "
        "Only one auto re-authn request can be made every 10 minutes.");
  }
  bool requires_user_mediation = RequiresUserMediation();
  // Auto signs in returning users if they have a single returning account and
  // are signing in.
  IdentityProviderDataPtr auto_reauthn_idp = nullptr;
  IdentityRequestAccountPtr auto_reauthn_account = nullptr;
  bool has_single_returning_account =
      GetAccountForAutoReauthn(&auto_reauthn_idp, &auto_reauthn_account);

  bool is_eligible =
      !requires_user_mediation && is_auto_reauthn_setting_enabled &&
      !is_auto_reauthn_embargoed && has_single_returning_account &&
      !is_auto_reauthn_blocked_by_embedder;

  fedcm_metrics_->RecordAutoReauthnMetrics(
      has_single_returning_account, auto_reauthn_account.get(), is_eligible,
      !is_auto_reauthn_setting_enabled, is_auto_reauthn_embargoed,
      is_auto_reauthn_blocked_by_embedder, requires_user_mediation);

  if (is_eligible) {
    result.is_eligible = true;
    result.idp = auto_reauthn_idp;
    result.account = auto_reauthn_account;
  }
  return result;
}

void RequestHandler::MaybeShowAccountsDialog() {
  if (!fetch_data_.pending_idps.empty()) {
    return;
  }

  // The accounts fetch could be delayed for legitimate reasons. A user may be
  // able to disable FedCM API (e.g. via settings or dismissing another FedCM UI
  // on the same RP origin) before the browser receives the accounts response.
  // We should exit early without showing any UI.
  if (!CanBypassPermissionStatusCheck(req_->rp_mode(),
                                      req_->mediation_requirement()) &&
      GetApiPermissionStatus() != FederatedApiPermissionStatus::GRANTED) {
    CompleteRequestWithError(FederatedRequestResult::kDisabledInSettings,
                             TokenStatus::kDisabledInSettings,
                             /*should_delay_callback=*/true);
    return;
  }

  AssembleAndSortAccounts();

  // In active mode with multiple IdPs, if only one IdP is left because the
  // others failed, and none of its accounts can be used, there is nothing for
  // the user to choose in the account chooser or the IdP picker. Open its login
  // pop-up directly instead, as in active mode with a single IdP. This is only
  // done the first time, so that the pop-up is not reopened after the user logs
  // in to an account which is filtered out as well.
  if (IsMultiIdpActiveMode() && idps_user_tried_to_signin_to_.empty() &&
      idp_infos_.size() == 1u &&
      std::ranges::all_of(accounts_,
                          &IdentityRequestAccount::is_filtered_out)) {
    const IdentityProviderInfo& idp_info = *idp_infos_.begin()->second;
    MaybeShowActiveModeModalDialog(idp_info.provider->config->config_url,
                                   idp_info.metadata.idp_login_url);
    return;
  }

  // Conditional mediation doesn't display the account chooser when called,
  // it instead waits for another UI surface (say, autofill) to trigger the
  // account chooser.
  if (req_->mediation_requirement() == MediationRequirement::kConditional) {
    GetDialogController()->NotifyAutofillSourceReadyForTesting();
    return;
  }

  AutoReauthnInfo auto_reauthn = CheckAutoReauthnEligibility();

  if (!auto_reauthn.is_eligible &&
      req_->mediation_requirement() == MediationRequirement::kSilent) {
    // By this moment we know that the user has granted permission in the past
    // for the RP/IdP. Because otherwise we have returned already in
    // `ShouldFailBeforeFetchingAccounts`. It means that we don't need to show
    // any UI to respect `mediation: silent`.
    render_frame_host().AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kError,
        "Silent mediation issue: the user has used FedCM with multiple "
        "accounts on this site.");
    CompleteRequestWithError(FederatedRequestResult::kSilentMediationFailure,
                             TokenStatus::kSilentMediationFailure,
                             /*should_delay_callback=*/true);
    return;
  }

  if (auto_reauthn.is_eligible) {
    dialog_type_ = DialogType::kAutoReauth;
    accounts_ = {auto_reauthn.account};
    idp_data_for_display_ = {auto_reauthn.idp};
    accounts_[0]->identity_provider = idp_data_for_display_[0];

    identity_selection_type_ =
        (req_->rp_mode() == blink::mojom::RpMode::kPassive) ? kAutoPassive
                                                            : kAutoActive;
  } else {
    dialog_type_ = DialogType::kSelectAccount;
    identity_selection_type_ = kExplicit;
  }

  // The RenderFrameHost may be alive but not visible in the following
  // situations:
  // Situation #1: User switched tabs
  // Situation #2: User navigated the page with bfcache
  //
  // - If this fetch is as a result of an IdP sign-in status change, the FedCM
  // dialog is either visible or temporarily hidden. Update the contents of
  // the dialog.
  // - If the FedCM dialog has not already been shown, do not show the dialog
  // if the RenderFrameHost is hidden because the user does not seem interested
  // in the contents of the current page.
  if (idps_user_tried_to_signin_to_.empty()) {
    bool is_active = IsFrameActive(render_frame_host().GetMainFrame());
    fedcm_metrics_->RecordWebContentsStatusUponReadyToShowDialog(
        IsFrameVisible(render_frame_host().GetMainFrame()), is_active);

    if (!is_active) {
      CompleteRequestWithError(FederatedRequestResult::kRpPageNotVisible,
                               TokenStatus::kRpPageNotVisible,
                               /*should_delay_callback=*/true);
      return;
    }

    ready_to_display_accounts_dialog_time_ = base::TimeTicks::Now();
    fedcm_metrics_->RecordShowAccountsDialogTime(
        idp_data_for_display_,
        ready_to_display_accounts_dialog_time_ - start_time_);

    // No accounts are fetched if the user is logged out of every IdP, which can
    // happen in active mode with multiple IdPs. There is no breakdown to record
    // then.
    if (!accounts_fetched_time_.is_null()) {
      fedcm_metrics_->RecordShowAccountsDialogTimeBreakdown(
          well_known_and_config_fetched_time_ - start_time_,
          accounts_fetched_time_ - well_known_and_config_fetched_time_,
          client_metadata_fetched_time_ != base::TimeTicks()
              ? client_metadata_fetched_time_ - accounts_fetched_time_
              : base::TimeDelta());
    }
  }
  bool did_succeed_for_at_least_one_idp =
      fetch_data_.did_succeed_for_at_least_one_idp;

  fetch_data_ = FetchData();

  // RenderFrameHost should be in the primary page (ex not in the BFCache).
  // TODO(crbug.com/585206226): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(render_frame_host().GetPage().IsPrimary());

  bool intercept = false;
  // In tests (content_shell or when --use-fake-ui-for-fedcm is used), the
  // dialog controller will immediately select an account. But if browser
  // automation is enabled, we don't want that to happen because automation
  // should be able to choose which account to select or to cancel.
  // So we use this call to see whether interception is enabled.
  // It is not needed in regular Chrome even when automation is used because
  // there, the dialog will wait for user input anyway.
  devtools_instrumentation::WillShowFedCmDialog(render_frame_host(),
                                                &intercept);
  // Since we don't reuse the controller for each request, and intercept
  // defaults to false, we only need to call this if intercept is true.
  if (intercept) {
    GetDialogController()->SetIsInterceptionEnabled(intercept);
  }

  bool shown = false;
  if (identity_selection_type_ != kExplicit) {
    OnAccountSelected(accounts_[0]->identity_provider->idp_metadata.config_url,
                      accounts_[0]->id, /*is_sign_in=*/true);
    shown = RunDialogCallAndCheckAlive([&]() {
      return GetDialogController()->ShowVerifyingDialog(
          CreateRpData(/*client_metadata_received=*/true), auto_reauthn.idp,
          accounts_[0], SignInMode::kAuto, req_->rp_mode(),
          base::BindOnce(&RequestHandler::OnAccountsDisplayed,
                         weak_ptr_factory_.GetWeakPtr()));
    });
  } else {
    shown = RunDialogCallAndCheckAlive([&]() {
      return GetDialogController()->ShowAccountsDialog(
          CreateRpData(/*client_metadata_received=*/true),
          idp_data_for_display_, accounts_, filtered_accounts_, req_->rp_mode(),
          base::BindOnce(&RequestHandler::OnAccountSelected,
                         weak_ptr_factory_.GetWeakPtr()),
          base::BindRepeating(&RequestHandler::LoginToIdP,
                              weak_ptr_factory_.GetWeakPtr(),
                              /*can_append_hints=*/false),
          base::BindOnce(&RequestHandler::OnDialogDismissed,
                         weak_ptr_factory_.GetWeakPtr()),
          base::BindOnce(&RequestHandler::OnAccountsDisplayed,
                         weak_ptr_factory_.GetWeakPtr()));
    });
  }
  if (!shown) {
    return;
  }
  AfterAccountsDialogShown(did_succeed_for_at_least_one_idp);
}

void RequestHandler::OnGetPassiveDialogVolume(
    const std::set<GURL>& unique_idps,
    DialogController::PassiveDialogVolume dialog_volume) {
  passive_dialog_volume_ = dialog_volume;
  FetchEndpointsForIdps(std::move(unique_idps));
}

void RequestHandler::AfterAccountsDialogShown(
    bool did_succeed_for_at_least_one_idp) {
  devtools_instrumentation::DidShowFedCmDialog(render_frame_host());

  if (identity_selection_type_ == kExplicit &&
      did_succeed_for_at_least_one_idp) {
    // We omit recording the accounts dialog shown metric for auto re-authn
    // because the metric is used to detect IDPs flashing UI. Auto re-authn
    // verifying UI cannot be flashed since it is destroyed automatically after
    // 3 seconds and cannot be destroyed earlier for a11y reasons.
    accounts_dialog_shown_time_ = base::TimeTicks::Now();
  }

  // Note that accounts dialog shown after mismatch dialog is also recorded.
  // Although not useful for catching malicious IDPs, it should only be a very
  // small percentage of the samples recorded.
  fedcm_metrics_->RecordAccountsDialogShown(idp_data_for_display_);
  fedcm_metrics_->RecordRpUrlHasPath(
      render_frame_host().GetMainFrame()->GetLastCommittedURL().GetPath() !=
      "/");
}

void RequestHandler::NotifyAutofillSuggestionAccepted(
    const GURL& idp,
    const std::string& account_id,
    bool show_modal,
    OnFederatedTokenReceivedCallback callback) {
  token_received_callback_for_autofill_ = std::move(callback);

  auto get_info_it = token_request_get_infos_.find(idp);
  auto idp_info_it = idp_infos_.find(idp);
  bool is_account_id_valid =
      std::ranges::any_of(accounts_, [&](const auto& account) {
        return account->identity_provider->idp_metadata.config_url == idp &&
               account->id == account_id;
      });

  if (get_info_it == token_request_get_infos_.end() ||
      idp_info_it == idp_infos_.end() || !is_account_id_valid) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(std::move(token_received_callback_for_autofill_),
                       false));
    return;
  }

  // Currently the verified email flow opens a modal UI upon notification and
  // the autofill dropdown UI gets dismissed immediately. i.e. it doesn't need a
  // valid callback. However, if a user is presented a full federated account,
  // upon the account selection we'd proceed with fetching tokens directly and
  // update he autofill dropdown UI to a loading UI.
  if (!show_modal) {
    OnAccountSelected(idp, account_id, true);
    return;
  }
  // TODO(crbug.com/380367784): The third argument of OnAccountSelected checks
  // if this is a sign-in or a sign-up moment. In delegation, however, by
  // design, the IdP doesn't get to learn about the presentations, so wouldn't
  // know whether this is a sign-in or sign-up moment (e.g. wouldn't have a
  // approved_clients array). We should figure out how to reconcile these two
  // modes.

  // TODO(crbug.com/412640661): Currently, in order to skip the account chooser
  // and go straight to the disclosure UI, we have to call ShowLoadingDialog()
  // before we can call ShowAccountsDialog() to create the internal state
  // necessary in the dialog controller. We should probably be able to create
  // the internal state on demand in case it isn't available.
  if (!RunDialogCallAndCheckAlive([&]() {
        return GetDialogController()->ShowLoadingDialog(
            CreateRpData(/*client_metadata_received=*/true),
            FormatOriginForDisplay(url::Origin::Create(idp)),
            get_info_it->second.rp_context, blink::mojom::RpMode::kActive,
            base::BindOnce(&RequestHandler::OnDialogDismissed,
                           weak_ptr_factory_.GetWeakPtr()));
      })) {
    return;
  }
  did_show_ui_ = true;

  std::vector<IdentityRequestAccountPtr> selected;

  for (auto account : accounts_) {
    if (account->identity_provider->idp_metadata.config_url == idp &&
        account->id == account_id) {
      selected.push_back(account);
    }
  }

  // TODO(crbug.com/412640661): in order to skip the account chooser, we
  // set the display priority to `kNew`. We should probably refactor the API to
  // support this use case, rather than overload an unintended use.
  for (const auto& account : selected) {
    account->display_priority = IdentityRequestAccount::DisplayPriority::kNew;
  }
  if (!RunDialogCallAndCheckAlive([&]() {
        return GetDialogController()->ShowAccountsDialog(
            CreateRpData(/*client_metadata_received=*/true),
            idp_data_for_display_, selected, filtered_accounts_,
            blink::mojom::RpMode::kActive,
            base::BindOnce(&RequestHandler::OnAccountSelected,
                           weak_ptr_factory_.GetWeakPtr()),
            base::BindRepeating(&RequestHandler::LoginToIdP,
                                weak_ptr_factory_.GetWeakPtr(),
                                /*can_append_hints=*/false),
            base::BindOnce(&RequestHandler::OnDialogDismissed,
                           weak_ptr_factory_.GetWeakPtr()),
            base::BindOnce(&RequestHandler::OnAccountsDisplayed,
                           weak_ptr_factory_.GetWeakPtr()));
      })) {
    return;
  }
  // TODO(crbug.com/435216589): Should we call AfterAccountsDialogShown here?
}

void RequestHandler::OnAccountsDisplayed() {
  accounts_dialog_display_time_ = base::TimeTicks::Now();
  did_show_ui_ = true;
}

void RequestHandler::OnIdpWithoutAccounts(
    std::unique_ptr<IdentityProviderInfo> idp_info) {
  if (!idp_info->data->has_login_status_mismatch) {
    // The user is logged out of the IdP.
    CHECK(IsMultiIdpActiveMode());
  }
  const GURL idp_config_url = idp_info->provider->config->config_url;
  idp_infos_[idp_config_url] = std::move(idp_info);

  fetch_data_.pending_idps.erase(idp_config_url);
  if (!fetch_data_.pending_idps.empty()) {
    return;
  }

  if (fetch_data_.did_succeed_for_at_least_one_idp) {
    MaybeShowAccountsDialog();
    return;
  }
  ShowUiForIdpsWithoutAccounts();
}

void RequestHandler::ShowUiForIdpsWithoutAccounts() {
  CHECK(!idp_infos_.empty());
  CHECK(!fetch_data_.did_succeed_for_at_least_one_idp);

  // With more than one IdP, show them all: the IdP picker in active mode, or
  // the mismatch UI in passive mode.
  if (idp_infos_.size() > 1u) {
    MaybeShowAccountsDialog();
    // Check every IdP rather than the one received last, so that the result
    // does not depend on the order in which the IdPs were fetched.
    // TODO(crbug.com/331426009): make this code clearer by creating a separate
    // method for showing multiple mismatch UI.
    if (std::ranges::any_of(idp_infos_, [](const auto& idp_info) {
          return idp_info.second->data->has_login_status_mismatch;
        })) {
      mismatch_dialog_shown_time_ = base::TimeTicks::Now();
      has_shown_mismatch_ = true;
      devtools_instrumentation::DidShowFedCmDialog(render_frame_host());
    }
    return;
  }

  // With a single IdP, open its login pop-up in active mode, or show the
  // mismatch UI in passive mode.
  const IdentityProviderInfo& idp_info = *idp_infos_.begin()->second;
  if (req_->rp_mode() == RpMode::kActive) {
    MaybeShowActiveModeModalDialog(idp_info.provider->config->config_url,
                                   idp_info.metadata.idp_login_url);
    return;
  }
  CHECK(idp_info.data->has_login_status_mismatch);
  ShowSingleIdpFailureDialog();
}

void RequestHandler::ShowSingleIdpFailureDialog() {
  CHECK_EQ(idp_infos_.size(), 1u);
  IdentityProviderInfo* idp_info = idp_infos_.begin()->second.get();
  url::Origin idp_origin =
      url::Origin::Create(idp_info->provider->config->config_url);
  // RenderFrameHost should be in the primary page (ex not in the BFCache).
  // TODO(crbug.com/580416512): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(render_frame_host().GetPage().IsPrimary());

  fetch_data_ = FetchData();

  // Set `idp_data_for_display_` so it is always the case that we can rely on it
  // to know which IDPs have been seen in the UI.
  CHECK(idp_info->data);
  idp_data_for_display_ = {idp_info->data};

  // If IdP login status mismatch dialog is already visible, calling
  // ShowFailureDialog() a 2nd time should notify the user that login
  // failed.
  dialog_type_ = DialogType::kConfirmIdpLogin;
  config_url_ = idp_info->provider->config->config_url;
  login_url_ = idp_info->metadata.idp_login_url;

  // Store variables used in RecordMismatchDialogShown since they may be cleaned
  // up in ShowFailureDialog().
  bool has_shown_mismatch = has_shown_mismatch_;
  bool has_hints = !idp_info->provider->login_hint.empty() ||
                   !idp_info->provider->domain_hint.empty() ||
                   !idp_info->metadata.requested_label.empty();

  if (!RunDialogCallAndCheckAlive([&]() {
        return GetDialogController()->ShowFailureDialog(
            CreateRpData(/*client_metadata_received=*/true),
            FormatOriginForDisplay(idp_origin), idp_info->rp_context,
            req_->rp_mode(), idp_info->metadata, filtered_accounts_,
            base::BindOnce(&RequestHandler::OnDismissFailureDialog,
                           weak_ptr_factory_.GetWeakPtr()),
            base::BindRepeating(&RequestHandler::LoginToIdP,
                                weak_ptr_factory_.GetWeakPtr(),
                                /*can_append_hints=*/true));
      })) {
    return;
  }
  did_show_ui_ = true;

  CHECK_EQ(idp_data_for_display_.size(), 1u);
  fedcm_metrics_->RecordSingleIdpMismatchDialogShown(
      *idp_data_for_display_[0], has_shown_mismatch, has_hints);
  mismatch_dialog_shown_time_ = base::TimeTicks::Now();
  has_shown_mismatch_ = true;
  devtools_instrumentation::DidShowFedCmDialog(render_frame_host());
}

void RequestHandler::OnAccountSelected(const GURL& idp_config_url,
                                       const std::string& account_id,
                                       bool is_sign_in) {
  CHECK(!account_id.empty(), base::NotFatalUntil::M163);
  const IdentityProviderInfo& idp_info = *idp_infos_[idp_config_url];

  // Check if the user has disabled the FedCM API after the FedCM UI is
  // displayed. This ensures that requests are not wrongfully sent to IDPs when
  // settings are changed while an existing FedCM UI is displayed. Ideally, we
  // should enforce this check before all requests but users typically won't
  // have time to disable the FedCM API in other types of requests.
  // Note that for the active flow is not affected by the permission status.
  if (!CanBypassPermissionStatusCheck(req_->rp_mode(),
                                      req_->mediation_requirement()) &&
      GetApiPermissionStatus() != FederatedApiPermissionStatus::GRANTED) {
    CompleteRequestWithError(FederatedRequestResult::kDisabledInSettings,
                             TokenStatus::kDisabledInSettings,
                             /*should_delay_callback=*/true);
    return;
  }

  if (identity_selection_type_ != kExplicit) {
    // Embargo auto re-authn to mitigate a deadloop where an auto
    // re-authenticated user gets auto re-authenticated again soon after logging
    // out of the active session.
    auto_reauthn_permission_delegate()->RecordEmbargoForAutoReauthn(
        GetEmbeddingOrigin());
  } else {
    // Once a user has explicitly selected an account, there is no need to block
    // auto re-authn with embargo.
    auto_reauthn_permission_delegate()->RemoveEmbargoForAutoReauthn(
        GetEmbeddingOrigin());

    // Record page scroll Y-axis position upon account selection to analyse
    // for intrusion. Do not record for auto re-authn because we want to detect
    // whether users scroll the webpage before choosing to sign-in.
    RenderFrameHostImpl* host_impl = static_cast<RenderFrameHostImpl*>(
        render_frame_host().GetOutermostMainFrame());
    host_impl->GetAssociatedLocalFrame()->GetScrollPosition(
        base::BindOnce(&RecordAccountSelectionScrollPosition,
                       render_frame_host().GetPageUkmSourceId(),
                       fedcm_metrics_->GetSessionID()));
  }

  fedcm_metrics_->RecordIsSignInUser(is_sign_in);

  api_permission_delegate()->RemoveEmbargoAndResetCounts(GetEmbeddingOrigin());

  account_id_ = account_id;
  select_account_time_ = base::TimeTicks::Now();
  fedcm_metrics_->RecordContinueOnPopupTime(
      idp_config_url, select_account_time_ - accounts_dialog_display_time_);

  IdpNetworkRequestManager::RedirectToCallback redirect_to;
  if (req_->can_accept_redirect_to()) {
    redirect_to = base::BindOnce(&RequestHandler::OnRedirectToResponseReceived,
                                 weak_ptr_factory_.GetWeakPtr(),
                                 idp_info.provider->Clone());
  }

  std::vector<std::string> disclosure_shown_for;
  if (!is_sign_in) {
    disclosure_shown_for =
        DisclosureFieldsToStringList(idp_info.data->disclosure_fields);
  }

  CHECK(idp_info.data);

  has_sent_token_request_ = true;

  // The token is requested from the VC issuance endpoint, rather than the ID
  // assertion endpoint, when the RP asks for a "vc+sd-jwt", or when the IdP's
  // config lists "hvt+jwt" in its formats.
  static constexpr char kVcSdJwtFormat[] = "vc+sd-jwt";
  static constexpr char kHvtJwtFormat[] = "hvt+jwt";
  std::optional<std::string> delegated_format;
  if (IsDelegationEnabled() && idp_info.provider->format &&
      *idp_info.provider->format == blink::mojom::Format::kSdJwt) {
    delegated_format = kVcSdJwtFormat;
  } else if (IsDelegationEnabled() && idp_info.endpoints.issuance.is_valid() &&
             std::ranges::contains(idp_info.metadata.formats, kHvtJwtFormat)) {
    delegated_format = kHvtJwtFormat;
  }
  bool idp_blindness = delegated_format.has_value();

  GURL endpoint;
  std::string query;
  net::HttpRequestHeaders extra_headers;
  // A new key pair for this issuance request, which the issuer binds the token
  // to. It is passed along to where the token is received, which binds the
  // token to the RP with it, and discards it.
  std::optional<crypto::keypair::PrivateKey> holder_key;
  if (idp_blindness) {
    // Checked previously.
    CHECK(IsDelegationEnabled(), base::NotFatalUntil::M163);

    endpoint = idp_info.endpoints.issuance;
    holder_key = crypto::keypair::PrivateKey::GenerateEcP256();
    std::tie(query, extra_headers) = CreateIssuanceRequest(
        endpoint, *delegated_format, account_id, *holder_key);
  } else {
    endpoint = idp_info.endpoints.token;
    query = ComputeUrlEncodedTokenPostData(
        render_frame_host(), idp_info.provider->config->client_id,
        idp_info.provider->nonce, account_id,
        identity_selection_type_ != kExplicit, req_->rp_mode(),
        idp_info.provider->fields, disclosure_shown_for,
        idp_info.provider->params_json.value_or(""),
        idp_info.provider->config->federation);
  }

  IdpNetworkRequestManager::ContinueOnCallback continue_on =
      base::BindOnce(&RequestHandler::OnContinueOnResponseReceived,
                     weak_ptr_factory_.GetWeakPtr(), idp_info.provider->Clone(),
                     /*is_delegated=*/holder_key.has_value());

  network_manager_->SendTokenRequest(
      endpoint, account_id_, query, extra_headers, idp_blindness,
      base::BindOnce(&RequestHandler::OnTokenResponseReceived,
                     weak_ptr_factory_.GetWeakPtr(), idp_info.provider->Clone(),
                     std::move(holder_key)),
      std::move(continue_on), std::move(redirect_to),
      base::BindOnce(&RequestHandler::RecordErrorMetrics,
                     weak_ptr_factory_.GetWeakPtr(),
                     idp_info.provider->Clone()));
}

void RequestHandler::OnDismissFailureDialog(
    DialogController::DismissReason dismiss_reason) {
  // Clicking the close active and swiping away the account chooser are more
  // intentional than other ways of dismissing the account chooser such as
  // the virtual keyboard showing on Android. Dismissal through closing the
  // pop-up window is not embargoed since the user has taken some action to
  // continue to open the pop-up window.
  bool should_embargo =
      dismiss_reason == DialogController::DismissReason::kCloseButton ||
      dismiss_reason == DialogController::DismissReason::kSwipe;
  fedcm_metrics_->RecordCancelReason(dismiss_reason);

  should_embargo &= req_->rp_mode() == RpMode::kPassive && !IsUsingAmbient();
  if (should_embargo) {
    api_permission_delegate()->RecordDismissAndEmbargo(GetEmbeddingOrigin());
  }

  CompleteRequestWithError(should_embargo
                               ? FederatedRequestResult::kShouldEmbargo
                               : FederatedRequestResult::kUiDismissedNoEmbargo,
                           should_embargo ? TokenStatus::kShouldEmbargo
                                          : TokenStatus::kNotSignedInWithIdp,

                           /*should_delay_callback=*/false);
}

void RequestHandler::OnDismissErrorDialog(
    const GURL& idp_config_url,
    FetchStatus status,
    DialogController::DismissReason dismiss_reason) {
  // If the request has already completed (e.g. if the error URL popup was
  // blocked), ignore any subsequent dismissals.
  if (!request_token_callback_) {
    return;
  }

  bool has_url = token_error_ && !token_error_->url.is_empty();
  ErrorDialogResult result =
      DismissReasonToErrorDialogResult(dismiss_reason, has_url);
  fedcm_metrics_->RecordErrorDialogResult(result, idp_config_url);

  CompleteTokenRequest(idp_config_url, status, /*token=*/std::nullopt,
                       token_error_, /*should_delay_callback=*/false);
}

void RequestHandler::OnDialogDismissed(
    DialogController::DismissReason dismiss_reason) {
  // If the request has already completed, ignore any subsequent dismissals.
  if (!request_token_callback_) {
    return;
  }

  // Ignore dismissals triggered during the synchronous execution of RedirectTo.
  if (in_redirect_to_) {
    return;
  }

  if (has_sent_token_request_) {
    verifying_dialog_result_ = identity_selection_type_ == kExplicit
                                   ? VerifyingDialogResult::kCancelExplicit
                                   : VerifyingDialogResult::kCancelAutoReauthn;
  }

  if (dialog_type_ == DialogType::kContinueOnPopup) {
    fedcm_metrics_->RecordContinueOnPopupResult(
        ContinueOnPopupResult::kWindowClosed);
    // Popups always get dismissed with reason kOther, so we never embargo.
    CompleteRequestWithError(FederatedRequestResult::kError,
                             TokenStatus::kContinuationPopupClosedByUser,
                             /*should_delay_callback=*/false);
    return;
  }

  const bool is_passive_scrim_tap =
      dismiss_reason == DialogController::DismissReason::kTapScrim &&
      !CanBypassPermissionStatusCheck(req_->rp_mode(),
                                      req_->mediation_requirement());
  // Clicking the close button and swiping away the account chooser are more
  // intentional than other ways of dismissing the account chooser such as the
  // virtual keyboard showing on Android. For passive requests (excluding
  // conditional mediation, which opens the active mode sheet directly),
  // `kTapScrim` only occurs on Android after switching from the passive mode
  // sheet to the active mode sheet with `kFedCmIdpLinks` enabled. `content/`
  // cannot check that UI feature flag directly and relies on passive requests
  // only receiving `kTapScrim` after that switch, where tapping the scrim is
  // also an intentional dismissal.
  const bool should_record_cancel_time =
      dismiss_reason == DialogController::DismissReason::kCloseButton ||
      dismiss_reason == DialogController::DismissReason::kSwipe ||
      is_passive_scrim_tap;
  if (should_record_cancel_time) {
    base::TimeTicks dismiss_dialog_time = base::TimeTicks::Now();
    fedcm_metrics_->RecordCancelOnDialogTime(
        idp_data_for_display_,
        dismiss_dialog_time - accounts_dialog_display_time_);
  }
  fedcm_metrics_->RecordCancelReason(dismiss_reason);

  const bool should_embargo = should_record_cancel_time &&
                              req_->rp_mode() == RpMode::kPassive &&
                              !IsUsingAmbient();
  if (should_embargo) {
    api_permission_delegate()->RecordDismissAndEmbargo(GetEmbeddingOrigin());
  }

  TokenStatus token_status;
  FederatedRequestResult result;
  if (should_embargo) {
    token_status = TokenStatus::kShouldEmbargo;
    result = FederatedRequestResult::kShouldEmbargo;
  } else {
    token_status = TokenStatus::kNotSelectAccount;
    result = FederatedRequestResult::kUiDismissedNoEmbargo;
  }

  // Reject the promise immediately if the UI is dismissed without selecting
  // an account. Meanwhile, we fuzz the rejection time for other failures to
  // make it indistinguishable.
  CompleteRequestWithError(result, token_status,
                           /*should_delay_callback=*/false);
}

void RequestHandler::ShowModalDialog(DialogType dialog_type,
                                     const GURL& idp_config_url,
                                     const GURL& url_to_show) {
  // Callers validate modal URLs before reaching here, so this check is
  // preventative defense-in-depth across all embedders.
  if (!url_to_show.is_valid() || !url_to_show.SchemeIsHTTPOrHTTPS()) {
    CompleteRequestWithError(FederatedRequestResult::kError,
                             /*token_status=*/std::nullopt,
                             /*should_delay_callback=*/false);
    return;
  }

  // Modal dialog URLs (`continue_on`, `login_url`, `error.url`) are supplied by
  // the IDP and must not be disclosed to the RP via Connection-Allowlist
  // violation reports.
  if (!content::FrameConnectionAllowlistAllowsRequestWithoutReporting(
          &render_frame_host(), url_to_show, /*is_redirect=*/false)) {
    CompleteRequestWithError(
        FederatedRequestResult::kPopupBlockedByConnectionAllowlist,
        RequestIdTokenStatus::kPopupBlockedByConnectionAllowlist,
        /*should_delay_callback=*/false);
    return;
  }

  if (dialog_type == DialogType::kContinueOnPopup) {
    fedcm_metrics_->RecordContinueOnPopupStatus(
        ContinueOnPopupStatus::kPopupOpened);
  }

  // Reset dialog type, since we are typically not showing a FedCM dialog while
  // the popup window is open. When using the active flow the dialog may
  // still be up in some cases, but we do not expect that browser automation
  // needs to interact with the account chooser in this case.
  if (dialog_type_ != DialogType::kNone && dialog_type_ != dialog_type) {
    // This call ensures that we send a dialogClosed event if an account
    // chooser or mismatch dialog is open.
    devtools_instrumentation::DidCloseFedCmDialog(render_frame_host());
  }
  // TODO(crbug.com/336815315): Should we notify browser automation of this
  // dialog?
  if (dialog_type_ != dialog_type) {
    UMA_HISTOGRAM_ENUMERATION("Blink.FedCm.Popup.DialogType", dialog_type);
  }
  dialog_type_ = dialog_type;
  config_url_ = idp_config_url;

  auto create_registry_async = [](base::WeakPtr<RequestHandler> weak_this,
                                  const GURL& idp_config_url,
                                  WebContents* web_contents) {
    // Don't tie a pop-up in another `BrowserContext` to this request.
    if (web_contents && weak_this &&
        web_contents->GetBrowserContext() ==
            weak_this->render_frame_host().GetBrowserContext()) {
      IdentityRegistry::CreateForWebContents(web_contents, weak_this,
                                             idp_config_url);
    }
  };

  WebContents* web_contents = nullptr;
  if (!RunDialogCallAndCheckAlive([&]() {
        web_contents = GetDialogController()->ShowModalDialog(
            url_to_show, req_->rp_mode(),
            base::BindOnce(&RequestHandler::OnDialogDismissed,
                           weak_ptr_factory_.GetWeakPtr()),
            base::BindOnce(create_registry_async,
                           weak_ptr_factory_.GetWeakPtr(), idp_config_url),
            base::BindOnce(&RequestHandler::OnNativeAppResult,
                           weak_ptr_factory_.GetWeakPtr(), dialog_type,
                           idp_config_url));
        return true;
      })) {
    return;
  }
  did_show_ui_ = true;
  // This may be null on Android, as the method cannot return the WebContents of
  // the CCT that will be created.
  // If the showing of the model dialog was deferred, this will be null, and
  // we'll get the future WebContents via `create_registry_async`.
  if (web_contents) {
    IdentityRegistry::CreateForWebContents(
        web_contents, weak_ptr_factory_.GetWeakPtr(), idp_config_url);
  }

  // Samples are at most 10 minutes. This metric is used to determine a
  // reasonable minimum duration for the mismatch dialog to be shown to prevent
  // abuse through flashing UI. When users trigger the IDP sign-in flow, the
  // mismatch dialog is hidden so we record this metric upon user triggering the
  // flow.
  if (mismatch_dialog_shown_time_.has_value()) {
    fedcm_metrics_->RecordMismatchDialogShownDuration(
        idp_data_for_display_,
        base::TimeTicks::Now() - mismatch_dialog_shown_time_.value());
    mismatch_dialog_shown_time_ = std::nullopt;
  }
}

void RequestHandler::OnContinueOnResponseReceived(
    IdentityProviderRequestOptionsPtr idp,
    bool is_delegated,
    FetchStatus status,
    const GURL& continue_on) {
  id_assertion_response_time_ = base::TimeTicks::Now();

  GetContentClient()->browser()->LogWebFeatureForCurrentPage(
      &render_frame_host(), blink::mojom::WebFeature::kFedCmContinueOnResponse);

  // TODO(crbug.com/597512787): support `continue_on` for delegated
  // credentials, which needs the holder key when `IdentityProvider.resolve()`
  // returns the token.
  if (is_delegated) {
    render_frame_host().AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kError,
        "The VC issuance endpoint can't respond with continue_on yet.");
    CompleteRequestWithError(FederatedRequestResult::kIdTokenInvalidResponse,
                             TokenStatus::kIdTokenInvalidResponse,
                             /*should_delay_callback=*/false);
    return;
  }

  // We only allow loading `continue_on` URLs that are valid HTTP(S) URLs
  // same-origin with the IdP.
  // This isn't necessarily final, but seemed like a safer
  // and sufficient default for now.
  // This behavior may change in https://crbug.com/1429083
  bool is_same_origin =
      IsEndpointSameOrigin(idp->config->config_url, continue_on);

  bool can_show_popup = CanShowContinueOnPopup();
  if (!is_same_origin || !can_show_popup) {
    if (!is_same_origin && !can_show_popup) {
      fedcm_metrics_->RecordContinueOnPopupStatus(
          ContinueOnPopupStatus::kUrlNotSameOriginAndPopupNotAllowed);
    } else if (!is_same_origin) {
      fedcm_metrics_->RecordContinueOnPopupStatus(
          ContinueOnPopupStatus::kUrlNotSameOrigin);
    } else if (!can_show_popup) {
      fedcm_metrics_->RecordContinueOnPopupStatus(
          ContinueOnPopupStatus::kPopupNotAllowed);
    }

    CompleteRequestWithError(FederatedRequestResult::kIdTokenInvalidResponse,
                             TokenStatus::kIdTokenInvalidResponse,

                             /*should_delay_callback=*/false);
    return;
  }

  ShowModalDialog(DialogType::kContinueOnPopup, idp->config->config_url,
                  continue_on);
}

void RequestHandler::OnRedirectToResponseReceived(
    IdentityProviderRequestOptionsPtr idp,
    FetchStatus status,
    blink::mojom::RedirectParams::Tag method,
    const GURL& redirect_to,
    const std::string& request_body) {
  RedirectTo(idp->config->config_url, method, redirect_to, request_body);
}

void RequestHandler::RedirectTo(const GURL& idp_config_url,
                                blink::mojom::RedirectParams::Tag method,
                                const GURL& redirect_to,
                                const std::string& request_body) {
  // Navigate the top-level frame to the URL specified by the IdP.
  //
  // This is done here rather than in the callers of the RequestHandler because
  // that allows us to have a consistent experience regardless of how the token
  // was requested (e.g. via an interception or via the renderer process call).
  if (!req_->can_accept_redirect_to() || !redirect_to.SchemeIsHTTPOrHTTPS()) {
    CompleteRequestWithError(FederatedRequestResult::kIdTokenInvalidResponse,
                             TokenStatus::kIdTokenInvalidResponse,
                             /*should_delay_callback=*/false);
    return;
  }

  // can_accept_redirect_to is only true for primary main frames.
  CHECK(render_frame_host().IsInPrimaryMainFrame(), base::NotFatalUntil::M163);

  WebContentsImpl* web_contents = static_cast<WebContentsImpl*>(
      WebContents::FromRenderFrameHost(&render_frame_host()));

  if (!web_contents) {
    CompleteRequestWithError(FederatedRequestResult::kError,
                             /*token_status=*/std::nullopt,
                             /*should_delay_callback=*/false);
    return;
  }

  NavigationController::LoadURLParams params(redirect_to);
  params.transition_type = ui::PAGE_TRANSITION_LINK;
  // The IdP chose this URL, so the request must look like it came from the IdP,
  // like the redirect or form post that the IdP's page sends without
  // interception: the `Origin` header, `Sec-Fetch-Site` and which SameSite
  // cookies are sent depend on the initiator origin. Unlike FedCM pop-ups,
  // which use an opaque initiator origin, this uses the IdP's origin so that
  // the RP gets the same headers and cookies as without interception. Keep the
  // RP's frame, process, navigation state and `SiteInstance`, so the RP's
  // policies, e.g. its Connection-Allowlist, still apply.
  params.initiator_frame_token = render_frame_host().GetFrameToken();
  params.initiator_process_id = render_frame_host().GetProcess()->GetID();
  params.initiator_origin = url::Origin::Create(idp_config_url);
  params.initiator_navigation_state =
      RenderFrameHostImpl::From(&render_frame_host())
          ->GetCurrentInitiatorNavigationState();
  params.source_site_instance = render_frame_host().GetSiteInstance();
  params.referrer = Referrer(req_->intercepted_url(),
                             network::mojom::ReferrerPolicy::kDefault);
  // Pretend this was renderer initiated like the load we intercepted.
  params.is_renderer_initiated = true;
  params.has_user_gesture = req_->had_transient_user_activation();
  // This is used for "Request Desktop Site" on Android.
  if (web_contents->ShouldOverrideUserAgentForRendererInitiatedNavigation()) {
    params.override_user_agent = NavigationController::UA_OVERRIDE_TRUE;
  } else {
    params.override_user_agent = NavigationController::UA_OVERRIDE_FALSE;
  }
  if (method == blink::mojom::RedirectParams::Tag::kPost) {
    params.transition_type = ui::PAGE_TRANSITION_FORM_SUBMIT;
    params.load_type = NavigationController::LOAD_TYPE_HTTP_POST;
    // It is very important that we only allow bytes in the post data, so that
    // it is not possible to trigger file uploads that bypass security checks.
    params.post_data = network::ResourceRequestBody::CreateFromCopyOfBytes(
        base::as_byte_span(request_body));
    params.extra_headers =
        "Content-Type: application/x-www-form-urlencoded\r\n";
  }
  in_redirect_to_ = true;
  // The navigation can synchronously destroy `this`.
  base::WeakPtr<RequestHandler> weak_this = weak_ptr_factory_.GetWeakPtr();
  web_contents->GetController().LoadURLWithParams(params);
  if (!weak_this) {
    return;
  }

  CompleteRequest(FederatedRequestResult::kSuccess,
                  TokenStatus::kSuccessUsingRedirectTo,
                  /*token_error=*/std::nullopt, idp_config_url,
                  /*token_data=*/base::Value(),
                  /*should_delay_callback=*/false);
}

void RequestHandler::ShowErrorDialog(const GURL& idp_config_url,
                                     FetchStatus status,
                                     std::optional<TokenError> token_error) {
  auto it = idp_infos_.find(idp_config_url);
  CHECK(it != idp_infos_.end());
  const IdentityProviderInfo& idp_info = *it->second;

  dialog_type_ = DialogType::kError;
  config_url_ = idp_config_url;
  token_request_status_ = status;
  token_error_ = token_error;

  // TODO(crbug.com/40282657): Refactor IdentityCredentialTokenError
  if (!RunDialogCallAndCheckAlive([&]() {
        return GetDialogController()->ShowErrorDialog(
            CreateRpData(/*client_metadata_received=*/true),
            FormatOriginForDisplay(url::Origin::Create(idp_config_url)),
            idp_info.rp_context, req_->rp_mode(), idp_info.metadata,
            token_error,
            base::BindOnce(&RequestHandler::OnDismissErrorDialog,
                           weak_ptr_factory_.GetWeakPtr(), idp_config_url,
                           status),
            token_error && !token_error->url.is_empty()
                ? base::BindOnce(&RequestHandler::ShowModalDialog,
                                 weak_ptr_factory_.GetWeakPtr(),
                                 DialogType::kErrorUrlPopup, config_url_,
                                 token_error->url)
                : base::NullCallback());
      })) {
    return;
  }
  did_show_ui_ = true;
  devtools_instrumentation::DidShowFedCmDialog(render_frame_host());
}

void RequestHandler::OnTokenResponseReceived(
    IdentityProviderRequestOptionsPtr idp,
    std::optional<crypto::keypair::PrivateKey> holder_key,
    FetchStatus status,
    IdpNetworkRequestManager::TokenResult&& result) {
  CHECK(result.token.has_value() || result.error.has_value());

  verifying_dialog_result_ = identity_selection_type_ == kExplicit
                                 ? VerifyingDialogResult::kSuccessExplicit
                                 : VerifyingDialogResult::kSuccessAutoReauthn;

  bool should_show_error_ui =
      result.error || status.parse_status != ParseStatus::kSuccess;

  // The token was requested from the VC issuance endpoint.
  if (holder_key && !should_show_error_ui) {
    base::expected<base::Value, std::optional<TokenStatus>> presentation =
        PresentDelegatedCredential(*idp, *result.token, origin().Serialize(),
                                   *std::move(holder_key));
    if (!presentation.has_value()) {
      CompleteRequestWithError(FederatedRequestResult::kError,
                               presentation.error(),
                               /*should_delay_callback=*/false);
      return;
    }
    result.token = *std::move(presentation);
  }
  auto complete_request_callback =
      should_show_error_ui
          ? base::BindOnce(&RequestHandler::ShowErrorDialog,
                           weak_ptr_factory_.GetWeakPtr(),
                           idp->config->config_url, status, result.error)
          : base::BindOnce(&RequestHandler::CompleteTokenRequest,
                           weak_ptr_factory_.GetWeakPtr(),
                           idp->config->config_url, status,
                           std::move(result.token), result.error,
                           /*should_delay_callback=*/false);

  // When fetching id tokens we show a "Verify" sheet to users in case fetching
  // takes a long time due to latency etc. In case that the fetching process is
  // fast, we still want to show the "Verify" sheet for at least
  // `kTokenRequestDelay` seconds for better UX.
  // Note that for active flow, conditional flow, or when an error occurs we can
  // complete without delay.
  id_assertion_response_time_ = base::TimeTicks::Now();
  base::TimeDelta fetch_time =
      id_assertion_response_time_ - select_account_time_;
  if (should_complete_request_immediately_ ||
      req_->rp_mode() == RpMode::kActive ||
      req_->mediation_requirement() == MediationRequirement::kConditional ||
      should_show_error_ui || fetch_time >= kTokenRequestDelay) {
    std::move(complete_request_callback).Run();
    return;
  }

  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, std::move(complete_request_callback),
      kTokenRequestDelay - fetch_time);
}

void RequestHandler::MarkUserAsSignedIn(const GURL& idp_config_url,
                                        const std::string& account_id) {
  CHECK(!account_id_.empty());
  // Auto re-authentication can only be triggered when there's already a
  // sharing permission OR the IdP is exempted with 3PC access. Either way
  // we shouldn't explicitly grant permission here.
  if (identity_selection_type_ == kAutoPassive ||
      identity_selection_type_ == kAutoActive) {
    permission_delegate()->RefreshExistingSharingPermission(
        origin(), GetEmbeddingOrigin(), url::Origin::Create(idp_config_url),
        account_id);
  } else {
    // A sharing permission should only be granted after we explicitly ask for
    // user permission to sign in. It has a high bar because its extensive
    // capability such as storage access auto-grant. If a login request is
    // initiated by the embedder, a deemed sign-in user may have not granted
    // such permission via a FedCM flow yet so we skip granting the sharing
    // permission in this case.
    CHECK_EQ(identity_selection_type_, kExplicit);
    FederatedEmbedderLoginRequest* embedder_login_request =
        FederatedEmbedderLoginRequest::Get(
            WebContents::FromRenderFrameHost(&render_frame_host()));
    if (!embedder_login_request) {
      permission_delegate()->GrantSharingPermission(
          origin(), GetEmbeddingOrigin(), url::Origin::Create(idp_config_url),
          account_id);
    }
  }

  SetRequiresUserMediation(false, base::DoNothing());
}

void RequestHandler::CompleteTokenRequest(const GURL& idp_config_url,
                                          FetchStatus status,
                                          std::optional<base::Value> token,
                                          std::optional<TokenError> token_error,
                                          bool should_delay_callback) {
  CHECK(!start_time_.is_null(), base::NotFatalUntil::M163);
  constexpr char kIdAssertionUrl[] = "id assertion endpoint";
  if (status.parse_status != ParseStatus::kSuccess) {
    MaybeAddResponseCodeToConsole(render_frame_host(), kIdAssertionUrl,
                                  status.response_code);
    std::pair<FederatedRequestResult, TokenStatus> resultAndTokenStatus =
        IdAssertionFetchStatusToRequestResultAndTokenStatus(status);
    CompleteRequestWithError(resultAndTokenStatus.first,
                             resultAndTokenStatus.second,
                             should_delay_callback);
    return;
  }
  if (token_error_) {
    MaybeAddResponseCodeToConsole(render_frame_host(), kIdAssertionUrl,
                                  status.response_code);
    if (error_url_type_ && *error_url_type_ == ErrorUrlType::kCrossSite) {
      CompleteRequestWithError(
          FederatedRequestResult::kIdTokenCrossSiteIdpErrorResponse,
          TokenStatus::kIdTokenCrossSiteIdpErrorResponse,
          should_delay_callback);
      return;
    }
    CompleteRequestWithError(FederatedRequestResult::kIdTokenIdpErrorResponse,
                             TokenStatus::kIdTokenIdpErrorResponse,
                             should_delay_callback);
    return;
  }

  MarkUserAsSignedIn(idp_config_url, account_id_);

  fedcm_metrics_->RecordTokenResponseAndTurnaroundTime(
      idp_config_url, id_assertion_response_time_ - select_account_time_,
      id_assertion_response_time_ - start_time_ -
          (accounts_dialog_display_time_ -
           ready_to_display_accounts_dialog_time_));

  CompleteRequest(FederatedRequestResult::kSuccess,
                  TokenStatus::kSuccessUsingTokenInHttpResponse,
                  /*token_error=*/std::nullopt, idp_config_url,
                  std::move(*token),
                  /*should_delay_callback=*/false);
}

void RequestHandler::CompleteRequestWithError(
    blink::mojom::FederatedRequestResult result,
    std::optional<RequestIdTokenStatus> token_status,
    bool should_delay_callback) {
  CompleteRequest(result, token_status, token_error_,
                  /*selected_idp_config_url=*/std::nullopt,
                  /*token_data=*/std::nullopt, should_delay_callback);
}

void RequestHandler::CompleteRequest(
    blink::mojom::FederatedRequestResult result,
    std::optional<RequestIdTokenStatus> token_status,
    std::optional<TokenError> token_error,
    const std::optional<GURL>& selected_idp_config_url,
    std::optional<base::Value> token_data,
    bool should_delay_callback) {
  CHECK(result == FederatedRequestResult::kSuccess || !token_data.has_value(),
        base::NotFatalUntil::M163);
  if (!request_token_callback_) {
    return;
  }
  // We don't just return if `complete_request_delayed_` is true because in the
  // case of abort() we still want to invoke the callback.
  if (!complete_request_delayed_) {
    // Record metrics and console errors only the first time we complete the
    // request, even if the callback is delayed.
    RecordMetricsAndConsoleError(result, token_status, selected_idp_config_url);

    std::optional<url::Origin> idp_origin;
    if (selected_idp_config_url) {
      idp_origin = url::Origin::Create(*selected_idp_config_url);
    }

    RenderFrameHostImpl::From(&render_frame_host())
        ->delegate()
        ->OnFedCmFederatedLogin(
            FederatedRequestResultToFederatedLoginResult(result), idp_origin);

    if (token_received_callback_for_autofill_) {
      std::move(token_received_callback_for_autofill_)
          .Run(result == FederatedRequestResult::kSuccess);
    }
  }

  if (!should_delay_callback || should_complete_request_immediately_) {
    bool is_auto_selected = identity_selection_type_ != kExplicit;
    CompleteRequestInternal(result, token_error, selected_idp_config_url,
                            std::move(token_data), is_auto_selected);
  } else {
    CHECK(!complete_request_delayed_, base::NotFatalUntil::M163);
    complete_request_delayed_ = true;
    base::TimeDelta delay = GetRandomRejectionTime();
    TRACE_EVENT_INSTANT("content.fedcm", "Delaying FedCM rejection",
                        perfetto_track_, "delay", delay);
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE,
        base::BindOnce(&RequestHandler::CompleteRequestInternal,
                       weak_ptr_factory_.GetWeakPtr(),
                       FederatedRequestResult::kError,
                       /*token_error=*/std::nullopt,
                       /*selected_idp_config_url=*/std::nullopt,
                       /*token_data=*/std::nullopt, /*is_auto_selected=*/false),
        delay);
  }
}

void RequestHandler::RecordMetricsAndConsoleError(
    blink::mojom::FederatedRequestResult result,
    std::optional<RequestIdTokenStatus> token_status,
    const std::optional<GURL>& selected_idp_config_url) {
  if (accounts_dialog_shown_time_.has_value()) {
    fedcm_metrics_->RecordAccountsDialogShownDuration(
        idp_data_for_display_,
        base::TimeTicks::Now() - accounts_dialog_shown_time_.value());
  }

  if (mismatch_dialog_shown_time_.has_value()) {
    fedcm_metrics_->RecordMismatchDialogShownDuration(
        idp_data_for_display_,
        base::TimeTicks::Now() - mismatch_dialog_shown_time_.value());
  }

  if (token_status) {
    int num_idps_mismatch = std::count_if(
        idp_data_for_display_.begin(), idp_data_for_display_.end(),
        [](auto& provider) { return provider->has_login_status_mismatch; });
    std::optional<UseOtherAccountResult> use_other_account_result;
    // We know that use other account was used if and only if
    // account_ids_before_login_ is not empty.
    if (!account_ids_before_login_.empty()) {
      use_other_account_result =
          ComputeUseOtherAccountResult(result, selected_idp_config_url);
    }

    if (!verifying_dialog_result_ && has_sent_token_request_) {
      verifying_dialog_result_ =
          identity_selection_type_ == kExplicit
              ? VerifyingDialogResult::kDestroyExplicit
              : VerifyingDialogResult::kDestroyAutoReauthn;
    }

    std::optional<bool> has_signin_account;
    // Note: accounts_ does not include the ones that got filtered out. In case
    // that all accounts are filtered out, we'd show the mismatch UI and skip
    // recording the account status on the mismatch UI.
    for (const auto& account : accounts_) {
      has_signin_account = false;
      if (account->idp_claimed_login_state.value_or(
              account->browser_trusted_login_state) == LoginState::kSignIn) {
        has_signin_account = true;
        break;
      }
    }

    fedcm_metrics_->RecordRequestTokenStatus(
        *token_status, req_->mediation_requirement(), req_->idp_order(),
        num_idps_mismatch, selected_idp_config_url, req_->rp_mode(),
        use_other_account_result, verifying_dialog_result_,
        api_permission_delegate()->AreThirdPartyCookiesEnabledInSettings()
            ? ThirdPartyCookiesStatus::kEnabledInSettings
            : ThirdPartyCookiesStatus::kDisabledInSettings,
        ComputeRequesterFrameType(render_frame_host(), origin(),
                                  GetEmbeddingOrigin()),
        has_signin_account, did_show_ui_);
  }

  if (result == FederatedRequestResult::kSuccess) {
    CHECK(selected_idp_config_url);
    CHECK(fedcm_accounts_fetcher_);
    if (IsMetricsEndpointEnabled()) {
      fedcm_accounts_fetcher_->SendSuccessfulTokenRequestMetrics(
          *selected_idp_config_url,
          ready_to_display_accounts_dialog_time_ - start_time_,
          select_account_time_ - accounts_dialog_display_time_,
          id_assertion_response_time_ - select_account_time_,
          id_assertion_response_time_ - start_time_ -
              (accounts_dialog_display_time_ -
               ready_to_display_accounts_dialog_time_),
          did_show_ui_);
    }
  } else {
    AddDevToolsIssue(result);
    AddConsoleErrorMessage(result);

    // fedcm_accounts_fetcher_ could be null if configs were not fetched, e.g.
    // because of cooldown.
    if (IsMetricsEndpointEnabled() && fedcm_accounts_fetcher_) {
      fedcm_accounts_fetcher_->SendAllFailedTokenRequestMetrics(result,
                                                                did_show_ui_);
    }
  }

  if (ShouldNotifyDevtoolsForDialogType(dialog_type_)) {
    devtools_instrumentation::DidCloseFedCmDialog(render_frame_host());
  }
}

void RequestHandler::CompleteRequestInternal(
    blink::mojom::FederatedRequestResult result,
    std::optional<TokenError> token_error,
    const std::optional<GURL>& selected_idp_config_url,
    std::optional<base::Value> token_data,
    bool is_auto_selected) {
  if (!request_token_callback_) {
    return;
  }
  CleanUp();
  auto* page_data = GetPageData(render_frame_host().GetPage());
  CHECK_EQ(page_data->PendingRequestHandler(), this);
  page_data->SetPendingRequestHandler(nullptr);

  blink::mojom::TokenErrorPtr error;
  if (token_error) {
    error = blink::mojom::TokenError::New();
    error->code = token_error->code;
    error->url = token_error->url;
  }
  RequestTokenStatus status =
      FederatedRequestResultToRequestTokenStatus(result);
  std::move(request_token_callback_)
      .Run(status, selected_idp_config_url, std::move(token_data),
           std::move(error), is_auto_selected);
  request_token_callback_.Reset();

  TRACE_EVENT_END("content.fedcm", perfetto_track_);
}

void RequestHandler::CleanUp() {
  // Cancel any pending callbacks and fetches from this request. No need to
  // reset other members since this object is not reused for a new request.
  // `fedcm_metrics` is reset to force metrics recording right away instead of
  // waiting for RequestHandler destruction, which might be delayed.
  weak_ptr_factory_.InvalidateWeakPtrs();

  permission_delegate()->RemoveIdpSigninStatusObserver(this);

  fedcm_accounts_fetcher_.reset();
  network_manager_.reset();
  fedcm_metrics_.reset();
}

void RequestHandler::AddDevToolsIssue(FederatedRequestResult result) {
  CHECK_NE(result, FederatedRequestResult::kSuccess, base::NotFatalUntil::M163);

  // It would be possible to add this inspector issue on the renderer, which
  // will receive the callback. However, it is preferable to do so on the
  // browser because this is closer to the source, which means adding
  // additional metadata is easier. In addition, in the future we may only
  // need to pass a small amount of information to the renderer in the case of
  // an error, so it would be cleaner to do this by reporting the inspector
  // issue from the browser.
  auto details = blink::mojom::InspectorIssueDetails::New();
  auto federated_request_details =
      blink::mojom::FederatedRequestIssueDetails::New(result);
  details->federated_request_details = std::move(federated_request_details);
  render_frame_host().ReportInspectorIssue(
      blink::mojom::InspectorIssueInfo::New(
          blink::mojom::InspectorIssueCode::kFederatedAuthRequestIssue,
          std::move(details)));
}

void RequestHandler::AddConsoleErrorMessage(FederatedRequestResult result) {
  render_frame_host().AddMessageToConsole(
      blink::mojom::ConsoleMessageLevel::kError,
      GetConsoleErrorMessageFromResult(result));
}

url::Origin RequestHandler::GetEmbeddingOrigin() const {
  return render_frame_host().GetMainFrame()->GetLastCommittedOrigin();
}

DialogController* RequestHandler::GetDialogController() {
  return request_service_->GetOrCreateDialogController();
}

bool RequestHandler::RunDialogCallAndCheckAlive(
    base::FunctionRef<bool()> callback) {
  // Showing a FedCM UI may cause the tab to drop fullscreen or lose focus,
  // during which the frame may be detached and this RequestHandler destroyed.
  // Check that the RequestHandler is still alive before returning true.
  base::WeakPtr<RequestHandler> weak_this = weak_ptr_factory_.GetWeakPtr();
  if (!callback()) {
    return false;
  }
  return weak_this != nullptr;
}

base::WeakPtr<RequestHandler> RequestHandler::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void RequestHandler::OnClose() {
  CHECK(request_service_->GetDialogController());
  if (!RunDialogCallAndCheckAlive([&]() {
        request_service_->GetDialogController()->CloseModalDialog();
        return true;
      })) {
    return;
  }

  // If we have not gotten a signin status change, abort the flow.
  // The same goes if we did get a status change but the accounts fetch
  // failed.
  if ((idps_user_tried_to_signin_to_.empty() ||
       (fetch_data_.pending_idps.empty() &&
        !fetch_data_.did_succeed_for_at_least_one_idp)) &&
      dialog_type_ == DialogType::kLoginToIdpPopup) {
    CompleteRequestWithError(FederatedRequestResult::kError,
                             TokenStatus::kLoginPopupClosedWithoutSignin,
                             /*should_delay_callback=*/false);
    return;
  }

  // When IdentityProvider.close is called in the continuation popup, we
  // should abort the flow.
  if (dialog_type_ == DialogType::kContinueOnPopup) {
    fedcm_metrics_->RecordContinueOnPopupResult(
        ContinueOnPopupResult::kClosedByIdentityProviderClose);
    // Popups always get dismissed with reason kOther, so we never embargo.
    CompleteRequestWithError(
        FederatedRequestResult::kError,
        TokenStatus::kContinuationPopupClosedByIdentityProviderClose,
        /*should_delay_callback=*/false);
    return;
  }
}

bool RequestHandler::OnResolve(GURL idp_config_url,
                               const std::optional<std::string>& account_id,
                               blink::mojom::ResolveTokenParamsPtr params) {
  // Close the pop-up window post user permission.
  auto* controller = request_service_->GetDialogController();
  if (!controller) {
    return false;
  }

  // IdentityProvider.resolve() is only allowed for continuation API.
  if (dialog_type_ != DialogType::kContinueOnPopup) {
    return false;
  }

  if (!RunDialogCallAndCheckAlive([&]() {
        controller->CloseModalDialog();
        return true;
      })) {
    return false;
  }

  MarkUserAsSignedIn(idp_config_url, account_id.value_or(account_id_));

  fedcm_metrics_->RecordContinueOnResponseAndTurnaroundTime(
      id_assertion_response_time_ - select_account_time_,
      base::TimeTicks::Now() - start_time_ -
          (accounts_dialog_display_time_ -
           ready_to_display_accounts_dialog_time_));
  fedcm_metrics_->RecordContinueOnPopupResult(
      ContinueOnPopupResult::kTokenReceived);

  if (params->is_redirect_to() && req_->can_accept_redirect_to()) {
    const auto& redirect_to = params->get_redirect_to();
    if (redirect_to->is_get()) {
      RedirectTo(idp_config_url, blink::mojom::RedirectParams::Tag::kGet,
                 redirect_to->get_get()->url, "");
    } else {
      CHECK(redirect_to->is_post(), base::NotFatalUntil::M163);
      RedirectTo(idp_config_url, blink::mojom::RedirectParams::Tag::kPost,
                 redirect_to->get_post()->url,
                 redirect_to->get_post()->request_body);
    }
    return true;
  }

  if (!params->is_token()) {
    // This could happen if we get a redirect request but interception is
    // disabled, for example when we have no active embedder initiated login.
    return false;
  }

  const base::Value& token = params->get_token();
  CompleteRequest(FederatedRequestResult::kSuccess,
                  TokenStatus::kSuccessUsingIdentityProviderResolve,
                  /*token_error=*/std::nullopt, idp_config_url, token.Clone(),
                  /*should_delay_callback=*/false);
  return true;
}

void RequestHandler::OnOriginMismatch(Method method,
                                      const url::Origin& expected,
                                      const url::Origin& actual) {
  const char* method_string = method == Method::kClose ? "close" : "resolve";
  std::string error_messsage = base::StringPrintf(
      "IdentityProvider.%s called from incorrect origin '%s'; expected '%s'",
      method_string, actual.Serialize().c_str(), expected.Serialize().c_str());
  render_frame_host().AddMessageToConsole(
      blink::mojom::ConsoleMessageLevel::kError, error_messsage);
}

void RequestHandler::OnIntentResolved(const std::string& token) {
  blink::mojom::ResolveTokenParamsPtr params =
      blink::mojom::ResolveTokenParams::NewToken(base::Value(token));
  OnResolve(config_url_, std::nullopt, std::move(params));
}

void RequestHandler::CompleteRequestWithNativeAppError(
    const GURL& idp_config_url,
    const TokenError* error) {
  if (error) {
    // A native identity provider application is no more trusted than an IdP
    // HTTP response, so its error URL gets the exact same treatment: it is
    // resolved against `idp_config_url` and non-HTTP(S) or cross-site URLs are
    // dropped rather than being surfaced to the RP. Unlike the HTTP response,
    // the URL here arrives already parsed, so a relative or unparsable value
    // shows up as an invalid `GURL` and is discarded without calling
    // `GURL::spec()`.
    const std::string* error_url_spec =
        error->url.is_valid() ? &error->url.spec() : nullptr;
    auto [error_url, error_url_type] =
        webid::GetErrorUrlAndType(error_url_spec, idp_config_url);
    token_error_ = TokenError{error->code, error_url};

    if (error_url_type && *error_url_type == ErrorUrlType::kCrossSite) {
      CompleteRequestWithError(
          FederatedRequestResult::kIdTokenCrossSiteIdpErrorResponse,
          TokenStatus::kIdTokenCrossSiteIdpErrorResponse,
          /*should_delay_callback=*/false);
      return;
    }
  }
  CompleteRequestWithError(FederatedRequestResult::kIdTokenIdpErrorResponse,
                           TokenStatus::kIdTokenIdpErrorResponse,
                           /*should_delay_callback=*/false);
}

void RequestHandler::OnNativeAppUiResult(
    const GURL& idp_config_url,
    DialogController::NativeAppResult result) {
  if (!request_token_callback_) {
    return;
  }
  if (result.type == DialogController::NativeAppResult::Type::kToken) {
    // TODO(crbug.com/549228397): Add a dedicated TokenStatus type for
    // native app UI success (e.g. kSuccessUsingNativeAppToken) instead of
    // reusing kSuccessUsingTokenInHttpResponse.
    CompleteRequest(FederatedRequestResult::kSuccess,
                    TokenStatus::kSuccessUsingTokenInHttpResponse,
                    /*token_error=*/std::nullopt, idp_config_url,
                    base::Value(result.token),
                    /*should_delay_callback=*/false);
    return;
  }
  if (result.type == DialogController::NativeAppResult::Type::kError) {
    CompleteRequestWithNativeAppError(idp_config_url,
                                      base::OptionalToPtr(result.error));
    return;
  }
  // kLoginFinished is not expected for native app UI. Complete with error to
  // ensure the request does not hang.
  CompleteRequestWithError(FederatedRequestResult::kError,
                           TokenStatus::kLoginPopupClosedWithoutSignin,
                           /*should_delay_callback=*/false);
}

void RequestHandler::OnNativeAppResult(
    DialogType dialog_type,
    const GURL& idp_config_url,
    DialogController::NativeAppResult result) {
  if (!request_token_callback_) {
    return;
  }
  if (result.type == DialogController::NativeAppResult::Type::kToken) {
    if (dialog_type != DialogType::kContinueOnPopup) {
      CompleteRequestWithError(FederatedRequestResult::kError,
                               TokenStatus::kLoginPopupClosedWithoutSignin,
                               /*should_delay_callback=*/false);
      return;
    }
    OnIntentResolved(result.token);
  } else if (result.type == DialogController::NativeAppResult::Type::kError) {
    CompleteRequestWithNativeAppError(idp_config_url,
                                      base::OptionalToPtr(result.error));
  } else if (result.type ==
             DialogController::NativeAppResult::Type::kLoginFinished) {
    if (dialog_type != DialogType::kLoginToIdpPopup) {
      CompleteRequestWithError(FederatedRequestResult::kError,
                               TokenStatus::kContinuationPopupClosedByUser,
                               /*should_delay_callback=*/false);
      return;
    }
    OnNativeAppLoginFinished(idp_config_url);
  }
}

void RequestHandler::OnNativeAppLoginFinished(const GURL& idp_config_url) {
  if (!RunDialogCallAndCheckAlive([&]() {
        GetDialogController()->CloseModalDialog();
        return true;
      })) {
    return;
  }
  permission_delegate()->RemoveIdpSigninStatusObserver(this);
  permission_delegate()->SetIdpSigninStatus(
      url::Origin::Create(idp_config_url), /*is_signed_in=*/true, std::nullopt);
  idps_user_tried_to_signin_to_.insert(idp_config_url);
  FetchEndpointsForIdps({idp_config_url});
}

FederatedApiPermissionStatus RequestHandler::GetApiPermissionStatus() {
  CHECK(api_permission_delegate(), base::NotFatalUntil::M163);
  return api_permission_delegate()->GetApiPermissionStatus(
      GetEmbeddingOrigin());
}

bool RequestHandler::ShouldNotifyDevtoolsForDialogType(DialogType type) {
  return type != DialogType::kNone && type != DialogType::kLoginToIdpPopup &&
         type != DialogType::kContinueOnPopup &&
         type != DialogType::kErrorUrlPopup;
}

void RequestHandler::AcceptAccountsDialogForDevtools(
    const GURL& config_url,
    const IdentityRequestAccount& account) {
  bool is_sign_in = account.idp_claimed_login_state.value_or(
                        account.browser_trusted_login_state) ==
                    IdentityRequestAccount::LoginState::kSignIn;
  OnAccountSelected(config_url, account.id, is_sign_in);
}

void RequestHandler::DismissAccountsDialogForDevtools(bool should_embargo) {
  // We somewhat arbitrarily pick a reason that does/does not trigger
  // cooldown.
  DialogController::DismissReason reason =
      should_embargo ? DialogController::DismissReason::kCloseButton
                     : DialogController::DismissReason::kOther;
  OnDialogDismissed(reason);
}

void RequestHandler::AcceptConfirmIdpLoginDialogForDevtools() {
  CHECK(login_url_.is_valid(), base::NotFatalUntil::M163);
  LoginToIdP(/*can_append_hints=*/true, config_url_, login_url_);
}

void RequestHandler::DismissConfirmIdpLoginDialogForDevtools() {
  // These values match what HandleAccountsFetchFailure passes.
  OnDismissFailureDialog(DialogController::DismissReason::kOther);
}

bool RequestHandler::UseAnotherAccountForDevtools(
    const IdentityProviderData& provider) {
  if (!provider.idp_metadata.supports_add_account) {
    return false;
  }
  LoginToIdP(/*can_append_hints=*/true, provider.idp_metadata.config_url,
             provider.idp_metadata.idp_login_url);
  return true;
}

bool RequestHandler::HasMoreDetailsButtonForDevtools() {
  return token_error_ && token_error_->url.is_valid();
}

void RequestHandler::ClickErrorDialogGotItForDevtools() {
  CHECK(token_error_, base::NotFatalUntil::M163);
  OnDismissErrorDialog(config_url_, token_request_status_,
                       DialogController::DismissReason::kGotItButton);
}

void RequestHandler::ClickErrorDialogMoreDetailsForDevtools() {
  CHECK(token_error_ && token_error_->url.is_valid(),
        base::NotFatalUntil::M163);
  if (!RunDialogCallAndCheckAlive([&]() {
        ShowModalDialog(DialogType::kErrorUrlPopup, config_url_,
                        token_error_->url);
        return true;
      })) {
    return;
  }
  OnDismissErrorDialog(config_url_, token_request_status_,
                       DialogController::DismissReason::kMoreDetailsButton);
}

void RequestHandler::DismissErrorDialogForDevtools() {
  OnDismissErrorDialog(config_url_, token_request_status_,
                       DialogController::DismissReason::kOther);
}

bool RequestHandler::GetAccountForAutoReauthn(
    IdentityProviderDataPtr* out_idp_data,
    IdentityRequestAccountPtr* out_account) {
  for (const auto& idp_info : idp_infos_) {
    if (idp_info.second->data->has_login_status_mismatch) {
      // If we need to show IDP login status mismatch UI, we cannot
      // auto-reauthenticate a user even if there really is a single returning
      // account.
      return false;
    }
  }
  for (const auto& account : accounts_) {
    if (account->idp_claimed_login_state.value_or(
            account->browser_trusted_login_state) == LoginState::kSignUp ||
        account->is_filtered_out) {
      continue;
    }
    // account.idp_claimed_login_state will be set to kSignIn if the client is
    // on the `approved_clients` list provided by IDP. However, in this case we
    // have to trust the browser observed sign-in unless the IDP can be
    // exempted. For example, they have third party cookies access on the RP
    // site.
    if (!HasSharingPermissionOrIdpHasThirdPartyCookiesAccess(
            render_frame_host(),
            /*provider_url=*/
            account->identity_provider->idp_metadata.config_url,
            GetEmbeddingOrigin(), origin(), account->id, permission_delegate(),
            api_permission_delegate())) {
      continue;
    }

    if (*out_account) {
      return false;
    }
    *out_idp_data = account->identity_provider;
    *out_account = account;
  }

  if (*out_account) {
    return true;
  }

  return false;
}

bool RequestHandler::ShouldFailBeforeFetchingAccounts(const GURL& config_url) {
  if (req_->mediation_requirement() != MediationRequirement::kSilent) {
    return false;
  }

  bool is_auto_reauthn_blocked_by_embedder =
      auto_reauthn_permission_delegate()->IsAutoReauthnDisabledByEmbedder(
          WebContents::FromRenderFrameHost(&render_frame_host()));
  if (is_auto_reauthn_blocked_by_embedder) {
    render_frame_host().AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kError,
        "Silent mediation issue: ongoing actor task in the tab.");
  }

  bool is_auto_reauthn_setting_enabled =
      auto_reauthn_permission_delegate()->IsAutoReauthnSettingEnabled();
  if (!is_auto_reauthn_setting_enabled) {
    render_frame_host().AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kError,
        "Silent mediation issue: the user has disabled auto re-authn.");
  }

  bool is_auto_reauthn_embargoed =
      auto_reauthn_permission_delegate()->IsAutoReauthnEmbargoed(
          GetEmbeddingOrigin());
  if (is_auto_reauthn_embargoed) {
    render_frame_host().AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kError,
        "Silent mediation issue: auto re-authn is in quiet period because it "
        "was recently used on this site.");
  }

  bool has_sharing_permission_for_any_account =
      HasSharingPermissionOrIdpHasThirdPartyCookiesAccess(
          render_frame_host(), config_url, GetEmbeddingOrigin(), origin(),
          /*account_id=*/std::nullopt, permission_delegate(),
          api_permission_delegate());

  if (!has_sharing_permission_for_any_account) {
    render_frame_host().AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kError,
        "Silent mediation issue: the user has not used FedCM on this site with "
        "this identity provider.");
  }

  bool requires_user_mediation = RequiresUserMediation();
  if (requires_user_mediation) {
    render_frame_host().AddMessageToConsole(
        blink::mojom::ConsoleMessageLevel::kError,
        "Silent mediation issue: preventSilentAccess() has been invoked on the "
        "site.");
  }

  if (requires_user_mediation || !is_auto_reauthn_setting_enabled ||
      is_auto_reauthn_embargoed || !has_sharing_permission_for_any_account ||
      is_auto_reauthn_blocked_by_embedder) {
    // Record the relevant auto reauthn metrics before aborting the FedCM flow.
    fedcm_metrics_->RecordAutoReauthnMetrics(
        /*has_single_returning_account=*/std::nullopt,
        /*auto_signin_account=*/nullptr,
        /*auto_reauthn_success=*/false, !is_auto_reauthn_setting_enabled,
        is_auto_reauthn_embargoed, is_auto_reauthn_blocked_by_embedder,
        requires_user_mediation);
    return true;
  }
  return false;
}

bool RequestHandler::RequiresUserMediation() {
  return auto_reauthn_permission_delegate()->RequiresUserMediation(origin());
}

void RequestHandler::SetRequiresUserMediation(bool requires_user_mediation,
                                              base::OnceClosure callback) {
  request_service_->SetRequiresUserMediation(requires_user_mediation,
                                             std::move(callback));
}

void RequestHandler::LoginToIdP(bool can_append_hints,
                                const GURL& idp_config_url,
                                GURL login_url) {
  const auto it = token_request_get_infos_.find(idp_config_url);
  CHECK(it != token_request_get_infos_.end());
  login_url_ = login_url;
  if (can_append_hints) {
    // Before invoking UI, append the query parameters to the `idp_login_url` if
    // needed.
    MaybeAppendQueryParameters(
        {it->second.provider->login_hint, it->second.provider->domain_hint},
        &login_url);
  }

  if (dialog_type_ == DialogType::kLoginToIdpPopup) {
    ShowModalDialog(DialogType::kLoginToIdpPopup, idp_config_url, login_url);
    return;
  }

  permission_delegate()->AddIdpSigninStatusObserver(this);

  account_ids_before_login_.clear();
  for (const auto& account : accounts_) {
    if (account->identity_provider->idp_metadata.idp_login_url == login_url) {
      account_ids_before_login_.insert(account->id);
    }
  }

  ShowModalDialog(DialogType::kLoginToIdpPopup, idp_config_url, login_url);
}

void RequestHandler::MaybeShowActiveModeModalDialog(const GURL& idp_config_url,
                                                    const GURL& idp_login_url) {
  if (idp_infos_.size() > 1) {
    // TODO(crbug.com/40283218): handle the active flow and the
    // Multi IdP API (what should happen if you are logged in to some
    // IdPs but not to others).
    // TODO(crbug.com/326987150): This is temporary so we should degrade
    // gracefully.
    return;
  }

  // We fail sooner before, but just to double check, we assert that
  // we are inside a user gesture here again.
  CHECK(req_->had_transient_user_activation());
  // TODO(crbug.com/40283219): we should probably make idp_login_url
  // optional instead of empty.
  LoginToIdP(/*can_append_hints=*/false, idp_config_url, idp_login_url);
  return;
}

void RequestHandler::RecordErrorMetrics(
    IdentityProviderRequestOptionsPtr idp,
    TokenResponseType token_response_type,
    std::optional<ErrorDialogType> error_dialog_type,
    std::optional<ErrorUrlType> error_url_type) {
  fedcm_metrics_->RecordErrorMetricsBeforeShowingErrorDialog(
      token_response_type, error_dialog_type, error_url_type,
      idp->config->config_url);

  if (error_url_type) {
    // This is used to determine if we need to use the cross-site specific
    // devtools issue when failing the request.
    error_url_type_ = error_url_type;
  }
}

void RequestHandler::MaybeShowNativeAppUi(
    std::unique_ptr<IdentityProviderInfo> idp_info) {
  CHECK(idp_info);
  const GURL& idp_config_url = idp_info->provider->config->config_url;
  IdentityProviderInfo* info = idp_info.get();
  idp_infos_[idp_config_url] = std::move(idp_info);

  const std::string idp_for_display = FormatUrlToSite(idp_config_url);
  info->data = base::MakeRefCounted<IdentityProviderData>(
      idp_for_display, info->metadata,
      ClientMetadata{GURL(), GURL(), GURL(), gfx::Image()}, info->rp_context,
      info->format, GetDisclosureFields(info->provider->fields),
      /*has_login_status_mismatch=*/false);
  idp_data_for_display_ = {info->data};

  // Build the parameters destined for the IdP with the very same helper that
  // builds the id_assertion_endpoint POST body. A native application stands in
  // for that endpoint, so it must see an identical parameter set, and routing
  // both through one function means new request parameters reach native
  // applications automatically instead of having to be copied here by hand.
  //
  // `account_id` and `disclosure_shown_for` are intentionally empty: the
  // application runs its own account chooser and disclosure UI, so the browser
  // has neither a selected account nor a record of what was disclosed at the
  // time the request is handed off.
  std::string assertion_params = webid::ComputeUrlEncodedTokenPostData(
      render_frame_host(), info->provider->config->client_id,
      info->provider->nonce, /*account_id=*/std::string(),
      /*is_auto_reauthn=*/false, GetRpMode(), info->provider->fields,
      /*disclosure_shown_for=*/{},
      info->provider->params_json.value_or(std::string()),
      info->provider->config->federation);

  NativeAppRequestOptions request_options(
      idp_config_url, GetEmbeddingOrigin(), assertion_params,
      info->provider->login_hint, info->provider->domain_hint);

  auto dismiss_callback = base::BindOnce(&RequestHandler::OnDialogDismissed,
                                         weak_ptr_factory_.GetWeakPtr());
  auto result_callback =
      base::BindOnce(&RequestHandler::OnNativeAppUiResult,
                     weak_ptr_factory_.GetWeakPtr(), idp_config_url);

  if (!GetDialogController()->ShowNativeAppUi(request_options,
                                              std::move(dismiss_callback),
                                              std::move(result_callback))) {
    CompleteRequestWithError(FederatedRequestResult::kError,
                             TokenStatus::kUnhandledRequest,
                             /*should_delay_callback=*/false);
  }
}

std::unique_ptr<Metrics> RequestHandler::CreateFedCmMetrics() {
  // Ensure the lifecycle state as GetPageUkmSourceId doesn't support the
  // prerendering page. As FederatedAithRequest runs behind the
  // BrowserInterfaceBinders, the service doesn't receive any request while
  // prerendering, and the CHECK should always meet the condition.
  CHECK(!render_frame_host().IsInLifecycleState(
      RenderFrameHost::LifecycleState::kPrerendering));

  return std::make_unique<Metrics>(render_frame_host().GetPageUkmSourceId());
}

bool RequestHandler::IsNewlyLoggedIn(const IdentityRequestAccount& account) {
  if (login_url_.is_empty() ||
      login_url_ != account.identity_provider->idp_metadata.idp_login_url) {
    return false;
  }
  // Exclude filtered out accounts so they are not shown at the top.
  return !account.is_filtered_out &&
         !account_ids_before_login_.contains(account.id);
}

bool RequestHandler::IsMultiIdpActiveMode() const {
  return IsActiveModeMultipleIdentityProvidersEnabled() &&
         req_->rp_mode() == RpMode::kActive &&
         token_request_get_infos_.size() > 1u;
}

bool RequestHandler::IsUsingAmbient() const {
  if (req_->rp_mode() != RpMode::kPassive) {
    return false;
  }

  // The UI reports whether it used the ambient bubble, which supports any
  // number of identity providers and accounts.
  if (DialogController* dialog_controller =
          request_service_->GetDialogController();
      dialog_controller && dialog_controller->IsAmbientBubbleUsed()) {
    return true;
  }

  // Otherwise, predict whether the UI uses the omnibox chip, which only
  // supports a single account from a single identity provider.
  if (req_->idp_order().size() != 1u) {
    return false;
  }

  bool is_ambient_enabled =
      IsFedCmAmbientUIEnabled() ||
      passive_dialog_volume_ == DialogController::PassiveDialogVolume::kAmbient;
  if (!is_ambient_enabled) {
    return false;
  }

  return accounts_.size() == 1u;
}

RelyingPartyData RequestHandler::CreateRpData(
    bool client_metadata_received) const {
  // We want to show the iframe origin if any IDP requests it.
  bool show_iframe_origin = false;
  for (const auto& entry : idp_infos_) {
    if (entry.second->client_is_third_party_to_top_frame_origin) {
      show_iframe_origin = true;
      break;
    }
  }
  std::u16string iframe_origin;
  if (show_iframe_origin) {
    iframe_origin = base::UTF8ToUTF16(FormatOriginForDisplay(origin()));
  }
  bool display_strings_may_change =
      !client_metadata_received &&
      !net::SchemefulSite::IsSameSite(origin(), GetEmbeddingOrigin());
  return RelyingPartyData(
      base::UTF8ToUTF16(GetTopFrameOriginForDisplay(GetEmbeddingOrigin())),
      iframe_origin, display_strings_may_change);
}

FederatedIdentityApiPermissionContextDelegate*
RequestHandler::api_permission_delegate() const {
  return request_service_->api_permission_delegate_;
}

FederatedIdentityAutoReauthnPermissionContextDelegate*
RequestHandler::auto_reauthn_permission_delegate() const {
  return request_service_->auto_reauthn_permission_delegate_;
}

FederatedIdentityPermissionContextDelegate*
RequestHandler::permission_delegate() const {
  return request_service_->permission_delegate_;
}

}  // namespace content::webid
