// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_url_loader_factory_interceptor.h"

#include "base/memory/self_deleting.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/unguessable_token.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/webui_url_constants.h"
#include "components/contextual_tasks/public/features.h"
#include "components/embedder_support/user_agent_utils.h"
#include "components/omnibox/common/logger.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/child_process_id_util.h"
#include "extensions/buildflags/buildflags.h"
#include "google_apis/gaia/gaia_urls.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "net/base/backoff_entry.h"
#include "net/base/isolation_info.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_request_headers.h"
#include "services/network/public/cpp/cors/cors_error_status.h"
#include "services/network/public/cpp/header_util.h"
#include "services/network/public/cpp/initiator_lock_compatibility.h"
#include "services/network/public/cpp/originating_process_id.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/self_deleting_url_loader_factory.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/cors.mojom.h"
#include "services/network/public/mojom/early_hints.mojom.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/blink/public/common/user_agent/user_agent_metadata.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_EXTENSIONS)
#include "extensions/browser/guest_view/web_view/web_view_guest.h"
#endif

namespace contextual_tasks {

namespace {

const char* const kAuthTokenAllowList[] = {
    "google.com",
    "googlers.com",  // For local servers.
};

const char* const kAuthTokenDenyList[] = {
    "lh3.google.com",
};

const char kAuthorizationHeader[] = "Authorization";
const char kBearerPrefix[] = "Bearer ";
const char kOneGoogleIdentifier[] = "onegoogle";

bool ShouldAddAuthHeader(const GURL& url) {
  // Don't add the Authorization header to OGB URLs, since they don't support
  // OAuth. Attaching an OAuth token can result in 403 errors.
  if (url.spec().contains(kOneGoogleIdentifier)) {
    return false;
  }

  // Don't add the Authorization header to any domain in the deny list.
  for (const char* domain : kAuthTokenDenyList) {
    if (url.DomainIs(domain)) {
      return false;
    }
  }

  // Only add the Authorization header to domains in the allow list.
  for (const char* domain : kAuthTokenAllowList) {
    if (url.DomainIs(domain)) {
      return true;
    }
  }
  return false;
}

// Used to determine if a CORS error is due to a preflight request and retry
// the request without the Authorization header if so.
bool IsPreflightError(network::mojom::CorsError error) {
  switch (error) {
    case network::mojom::CorsError::kPreflightInvalidStatus:
    case network::mojom::CorsError::kPreflightDisallowedRedirect:
    case network::mojom::CorsError::kPreflightWildcardOriginNotAllowed:
    case network::mojom::CorsError::kPreflightMissingAllowOriginHeader:
    case network::mojom::CorsError::kPreflightMultipleAllowOriginValues:
    case network::mojom::CorsError::kPreflightInvalidAllowOriginValue:
    case network::mojom::CorsError::kPreflightAllowOriginMismatch:
    case network::mojom::CorsError::kPreflightInvalidAllowCredentials:
    case network::mojom::CorsError::kInvalidAllowMethodsPreflightResponse:
    case network::mojom::CorsError::kInvalidAllowHeadersPreflightResponse:
    case network::mojom::CorsError::kMethodDisallowedByPreflightResponse:
    case network::mojom::CorsError::kHeaderDisallowedByPreflightResponse:
      return true;
    default:
      return false;
  }
}

// A URLLoader that intercepts the response and retries the request without
// the Authorization header if the preflight request fails. This is necessary
// because adding the Authorization header transforms the request from a simple
// request to a preflighted request, which some servers aren't expecting. If the
// preflight request fails, it's likely because the server isn't expecting it,
// so retrying without the Authorization header should succeed.
class ContextualTasksURLLoader : public network::mojom::URLLoader,
                                 public network::mojom::URLLoaderClient {
 public:
  ContextualTasksURLLoader(
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation,
      mojo::PendingRemote<network::mojom::URLLoaderFactory> target_factory)
      : client_(std::move(client)),
        request_id_(request_id),
        options_(options),
        request_(request),
        traffic_annotation_(traffic_annotation) {
    target_factory_.Bind(std::move(target_factory));
    StartRequest();
  }

  ContextualTasksURLLoader(const ContextualTasksURLLoader&) = delete;
  ContextualTasksURLLoader& operator=(const ContextualTasksURLLoader&) = delete;

  ~ContextualTasksURLLoader() override = default;

  // network::mojom::URLLoader:
  void FollowRedirect(
      network::HttpRequestHeadersUpdateParams headers_update_params,
      const std::optional<GURL>& new_url) override {
    if (target_loader_) {
      target_loader_->FollowRedirect(std::move(headers_update_params), new_url);
    }
  }

  void SetPriority(net::RequestPriority priority,
                   int32_t intra_priority_value) override {
    if (target_loader_) {
      target_loader_->SetPriority(priority, intra_priority_value);
    }
  }

  // network::mojom::URLLoaderClient:
  void OnReceiveEarlyHints(network::mojom::EarlyHintsPtr early_hints) override {
    client_->OnReceiveEarlyHints(std::move(early_hints));
  }

  void OnReceiveResponse(
      network::mojom::URLResponseHeadPtr head,
      mojo::ScopedDataPipeConsumerHandle body,
      std::optional<mojo_base::BigBuffer> cached_metadata) override {
    client_->OnReceiveResponse(std::move(head), std::move(body),
                               std::move(cached_metadata));
  }

  void OnReceiveRedirect(const net::RedirectInfo& redirect_info,
                         network::mojom::URLResponseHeadPtr head) override {
    client_->OnReceiveRedirect(redirect_info, std::move(head));
  }

  void OnUploadProgress(int64_t current_position,
                        int64_t total_size,
                        base::OnceCallback<void()> callback) override {
    client_->OnUploadProgress(current_position, total_size,
                              std::move(callback));
  }

  void OnTransferSizeUpdated(int32_t transfer_size_diff) override {
    client_->OnTransferSizeUpdated(transfer_size_diff);
  }

  void OnComplete(const network::URLLoaderCompletionStatus& status) override {
    if (should_retry_ && status.cors_error_status &&
        IsPreflightError(status.cors_error_status->cors_error)) {
      should_retry_ = false;
      // Retry without auth header.
      request_.headers.RemoveHeader(kAuthorizationHeader);

      // Reset target loader and client receiver.
      target_loader_.reset();
      client_receiver_.reset();

      StartRequest();
      return;
    }
    client_->OnComplete(status);
  }

 private:
  void StartRequest() {
    mojo::PendingRemote<network::mojom::URLLoaderClient> client_remote;
    client_receiver_.Bind(client_remote.InitWithNewPipeAndPassReceiver());

    target_factory_->CreateLoaderAndStart(
        target_loader_.BindNewPipeAndPassReceiver(), request_id_, options_,
        request_, std::move(client_remote), traffic_annotation_);
  }

  mojo::Remote<network::mojom::URLLoaderClient> client_;
  int32_t request_id_;
  uint32_t options_;
  network::ResourceRequest request_;
  net::MutableNetworkTrafficAnnotationTag traffic_annotation_;
  mojo::Remote<network::mojom::URLLoaderFactory> target_factory_;

  mojo::Receiver<network::mojom::URLLoaderClient> client_receiver_{this};
  mojo::Remote<network::mojom::URLLoader> target_loader_;

  bool should_retry_ = true;
};

class ContextualTasksProxyingURLLoaderFactory
    : public network::SelfDeletingURLLoaderFactory {
 public:
  ContextualTasksProxyingURLLoaderFactory(
      mojo::PendingReceiver<network::mojom::URLLoaderFactory> loader_receiver,
      mojo::PendingRemote<network::mojom::URLLoaderFactory> target_factory,
      ContextualTasksUiService* ui_service,
      base::WeakPtr<content::WebContents> web_contents,
      bool is_navigation,
      network::OriginatingProcessId process_id,
      net::IsolationInfo isolation_info,
      bool is_outermost_main_frame,
      base::UnguessableToken network_restrictions_id,
      base::SelfDeletingPassKey key)
      : network::SelfDeletingURLLoaderFactory(std::move(loader_receiver), key),
        ui_service_(ui_service ? ui_service->GetWeakPtr() : nullptr),
        web_contents_(web_contents),
        is_navigation_(is_navigation),
        process_id_(process_id),
        isolation_info_(std::move(isolation_info)),
        is_outermost_main_frame_(is_outermost_main_frame),
        network_restrictions_id_(network_restrictions_id),
        is_initially_signed_in_(
            ui_service &&
            ui_service->IsSignedInForWebContentsOnInit(web_contents.get())) {
    target_factory_.Bind(std::move(target_factory));
    target_factory_.set_disconnect_handler(base::BindOnce(
        &ContextualTasksProxyingURLLoaderFactory::OnTargetFactoryDisconnected,
        base::Unretained(this)));

    if (base::FeatureList::IsEnabled(
            kContextualTasksSendFullVersionListEnabled)) {
      blink::UserAgentMetadata ua_metadata =
          embedder_support::GetUserAgentMetadata();
      ch_ua_full_version_list_ = ua_metadata.SerializeBrandFullVersionList();
    }
  }

  // network::mojom::URLLoaderFactory:
  void CreateLoaderAndStart(
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      int32_t request_id,
      uint32_t options,
      const network::ResourceRequest& request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      const net::MutableNetworkTrafficAnnotationTag& traffic_annotation)
      override {
    // Reject non-navigation requests that attempt to set fields reserved for
    // trusted callers (`trusted_params`, restricted `load_flags`, or
    // `net_log_create_info`), or whose `request_initiator` is incompatible with
    // the originating frame lock. Browser-initiated navigations
    // (`URLLoaderFactoryType::kNavigation`) legitimately populate
    // `trusted_params` and have no `request_initiator`.
    if (!is_navigation_) {
      if (request.trusted_params.has_value()) {
        mojo::Remote<network::mojom::URLLoaderClient>(std::move(client))
            ->OnComplete(
                network::URLLoaderCompletionStatus(net::ERR_INVALID_ARGUMENT));
        ReportBadMessage(
            "ContextualTasksProxyingURLLoaderFactory: Untrusted caller making "
            "trusted request");
        return;
      }
      if (request.load_flags &
          ~network::GetAllowedLoadFlagsForUntrustedRequests()) {
        mojo::Remote<network::mojom::URLLoaderClient>(std::move(client))
            ->OnComplete(
                network::URLLoaderCompletionStatus(net::ERR_INVALID_ARGUMENT));
        ReportBadMessage(
            "ContextualTasksProxyingURLLoaderFactory: Untrusted caller using "
            "restricted load flag");
        return;
      }
      if (request.net_log_create_info.has_value()) {
        mojo::Remote<network::mojom::URLLoaderClient>(std::move(client))
            ->OnComplete(
                network::URLLoaderCompletionStatus(net::ERR_INVALID_ARGUMENT));
        ReportBadMessage(
            "ContextualTasksProxyingURLLoaderFactory: net_log_create_info "
            "field is not expected.");
        return;
      }
      switch (network::VerifyRequestInitiatorLock(
          isolation_info_.frame_origin(), request.request_initiator)) {
        case network::InitiatorLockCompatibility::kCompatibleLock:
        case network::InitiatorLockCompatibility::kBrowserProcess:
          break;
        case network::InitiatorLockCompatibility::kNoLock:
          mojo::Remote<network::mojom::URLLoaderClient>(std::move(client))
              ->OnComplete(network::URLLoaderCompletionStatus(
                  net::ERR_INVALID_ARGUMENT));
          return;
        case network::InitiatorLockCompatibility::kNoInitiator:
          mojo::Remote<network::mojom::URLLoaderClient>(std::move(client))
              ->OnComplete(network::URLLoaderCompletionStatus(
                  net::ERR_INVALID_ARGUMENT));
          ReportBadMessage(
              "ContextualTasksProxyingURLLoaderFactory: no initiator in a "
              "renderer request");
          return;
        case network::InitiatorLockCompatibility::kIncorrectLock:
          mojo::Remote<network::mojom::URLLoaderClient>(std::move(client))
              ->OnComplete(network::URLLoaderCompletionStatus(
                  net::ERR_INVALID_ARGUMENT));
          ReportBadMessage(
              "ContextualTasksProxyingURLLoaderFactory: lock VS initiator "
              "mismatch");
          return;
      }
    }

    network::ResourceRequest modified_request = request;
    if (base::FeatureList::IsEnabled(
            kContextualTasksSendFullVersionListEnabled) &&
        !ch_ua_full_version_list_.empty()) {
      modified_request.headers.SetHeader("Sec-CH-UA-Full-Version-List",
                                         ch_ua_full_version_list_);
    }

    if (!ui_service_) {
      OMNIBOX_LOG("nav_trace") << "ContextualTasks navigation trace: CreateLoaderAndStart "
                 "proceeding immediately, no ui_service_";
      target_factory_->CreateLoaderAndStart(
          std::move(loader), request_id, options, modified_request,
          std::move(client), traffic_annotation);
      return;
    }

    // Only intercept HTTP/HTTPS requests.
    if (!modified_request.url.SchemeIs(url::kHttpsScheme)) {
      OMNIBOX_LOG("nav_trace") << "ContextualTasks navigation trace: CreateLoaderAndStart "
                 "proceeding, scheme is not HTTPS";
      target_factory_->CreateLoaderAndStart(
          std::move(loader), request_id, options, modified_request,
          std::move(client), traffic_annotation);
      return;
    }

    // Only intercept requests if the request was initiated by an allowed
    // origin, or is a browser-initiated navigation (no initiator).
    if (modified_request.request_initiator.has_value() &&
        !ShouldAddAuthHeader(modified_request.request_initiator->GetURL())) {
      target_factory_->CreateLoaderAndStart(
          std::move(loader), request_id, options, modified_request,
          std::move(client), traffic_annotation);
      return;
    }

    // For non-navigation requests, verify that the originating frame has an
    // allowed HTTPS origin and matches `request_initiator` (which excludes
    // opaque `data:` origins that `VerifyRequestInitiatorLock` permits).
    if (!is_navigation_) {
      if (!web_contents_ || !isolation_info_.frame_origin().has_value() ||
          !modified_request.request_initiator.has_value()) {
        target_factory_->CreateLoaderAndStart(
            std::move(loader), request_id, options, modified_request,
            std::move(client), traffic_annotation);
        return;
      }
      const url::Origin& frame_origin = *isolation_info_.frame_origin();
      if (frame_origin.scheme() != url::kHttpsScheme ||
          !ShouldAddAuthHeader(frame_origin.GetURL()) ||
          !modified_request.request_initiator->IsSameOriginWith(frame_origin)) {
        target_factory_->CreateLoaderAndStart(
            std::move(loader), request_id, options, modified_request,
            std::move(client), traffic_annotation);
        return;
      }

      // Intercept List Accounts API CORS requests and re-issue them in the main
      // storage partition using a renderer-locked URLLoaderFactory.
      if ((modified_request.mode == network::mojom::RequestMode::kCors ||
           modified_request.mode ==
               network::mojom::RequestMode::kCorsWithForcedPreflight) &&
          modified_request.url.host() ==
              GaiaUrls::GetInstance()->gaia_origin().host() &&
          modified_request.url.path() ==
              GaiaUrls::GetInstance()->ListAccountsURLWithSource("").path()) {
        if (network::ContainsForbiddenSecurityHeader(
                modified_request.headers)) {
          mojo::Remote<network::mojom::URLLoaderClient>(std::move(client))
              ->OnComplete(network::URLLoaderCompletionStatus(
                  net::ERR_INVALID_ARGUMENT));
          ReportBadMessage(
              "ContextualTasksProxyingURLLoaderFactory: Forbidden Sec- header "
              "from renderer");
          return;
        }
        modified_request.trusted_params.reset();
        modified_request.devtools_request_id.reset();
        modified_request.headers.RemoveHeader(net::HttpRequestHeaders::kOrigin);
        modified_request.cors_exempt_headers.Clear();
        modified_request.request_initiator = frame_origin;
        modified_request.site_for_cookies = isolation_info_.site_for_cookies();
        modified_request.load_flags |= net::LOAD_DO_NOT_SAVE_COOKIES;
        modified_request.redirect_mode = network::mojom::RedirectMode::kError;
        modified_request.allows_device_bound_sessions = false;

        if (!main_partition_factory_ ||
            !main_partition_factory_.is_connected()) {
          main_partition_factory_.reset();
          Profile* profile =
              Profile::FromBrowserContext(web_contents_->GetBrowserContext());
          content::StoragePartition* main_partition =
              profile->GetDefaultStoragePartition();
          auto params = network::mojom::URLLoaderFactoryParams::New();
          params->process_id = process_id_;
          params->request_initiator_origin_lock =
              isolation_info_.frame_origin();
          params->isolation_info = isolation_info_;
          // Set `is_trusted = true` so `CorsURLLoaderFactory` permits the
          // browser-injected `net::LOAD_DO_NOT_SAVE_COOKIES` load flag above.
          // All `!is_trusted` validations (`trusted_params`, untrusted
          // `load_flags`, and `net_log_create_info`) are enforced on the
          // incoming `request` at the top of `CreateLoaderAndStart`, while
          // `params->process_id = process_id_` (`!is_browser()`) and
          // `params->is_orb_enabled = true` enforce all renderer-process
          // security checks.
          params->is_trusted = true;
          params->is_orb_enabled = true;
          params->automatically_assign_isolation_info = false;
          params->is_outermost_main_frame = is_outermost_main_frame_;
          params->network_restrictions_id = network_restrictions_id_;
          params->prefer_factory_site_for_cookies = true;
          main_partition->GetNetworkContext()->CreateURLLoaderFactory(
              main_partition_factory_.BindNewPipeAndPassReceiver(),
              std::move(params));
        }

        main_partition_factory_->CreateLoaderAndStart(
            std::move(loader), request_id, options, modified_request,
            std::move(client), traffic_annotation);
        return;
      }
    }

    // If the request doesn't need the Authorization header, create the loader
    // and start immediately.
    if (!ShouldAddAuthHeader(modified_request.url)) {
      OMNIBOX_LOG("nav_trace") << "ContextualTasks navigation trace: CreateLoaderAndStart "
                 "proceeding, no auth header needed";
      target_factory_->CreateLoaderAndStart(
          std::move(loader), request_id, options, modified_request,
          std::move(client), traffic_annotation);
      return;
    }

    // Only request an Authorization header if the user was signed in when the
    // WebUI initialized and remains signed in with valid credentials. If the
    // sign-in state changed mid-session, prompt the user to reload.
    const bool is_currently_signed_in =
        ui_service_->IsSignedInToBrowserWithValidCredentials();
    if (!is_initially_signed_in_ || !is_currently_signed_in) {
      if (is_initially_signed_in_ != is_currently_signed_in) {
        ui_service_->ShowOauthErrorDialogForWebContents(web_contents_);
      }
      OMNIBOX_LOG("nav_trace")
          << "ContextualTasks navigation trace: CreateLoaderAndStart "
             "proceeding without auth token (initially_signed_in="
          << is_initially_signed_in_
          << ", currently_signed_in=" << is_currently_signed_in << ")";
      target_factory_->CreateLoaderAndStart(
          std::move(loader), request_id, options, modified_request,
          std::move(client), traffic_annotation);
      return;
    }

    OMNIBOX_LOG("nav_trace") << "ContextualTasks navigation trace: CreateLoaderAndStart "
               "asking ContextualTasksUiService for AccessToken";
    ui_service_->GetAccessToken(
        base::BindOnce(
            &ContextualTasksProxyingURLLoaderFactory::OnAccessTokenReceived,
            weak_factory_.GetWeakPtr(), std::move(loader), request_id, options,
            modified_request, std::move(client), traffic_annotation),
        web_contents_);
  }

 private:
  ~ContextualTasksProxyingURLLoaderFactory() override = default;

  void OnTargetFactoryDisconnected() { DisconnectReceiversAndDestroy(); }

  void OnAccessTokenReceived(
      mojo::PendingReceiver<network::mojom::URLLoader> loader,
      int32_t request_id,
      uint32_t options,
      network::ResourceRequest request,
      mojo::PendingRemote<network::mojom::URLLoaderClient> client,
      net::MutableNetworkTrafficAnnotationTag traffic_annotation,
      const std::string& token) {
    OMNIBOX_LOG("nav_trace") << "ContextualTasks navigation trace: ProxyingURLLoaderFactory "
               "OnAccessTokenReceived with token empty="
            << (token.empty() ? "true" : "false");
    if (!token.empty()) {
      std::optional<std::string> existing_auth =
          request.headers.GetHeader(kAuthorizationHeader);
      // Do not override the auth header if it already exists to avoid breaking
      // features that rely on adding their own auth header.
      if (!existing_auth.has_value()) {
        request.headers.SetHeader(kAuthorizationHeader, kBearerPrefix + token);
      }
    }

    // Clone the target factory to pass to the custom URLLoader.
    mojo::PendingRemote<network::mojom::URLLoaderFactory> target_factory_clone;
    target_factory_->Clone(
        target_factory_clone.InitWithNewPipeAndPassReceiver());

    // Create and start a new custom URLLoader which will handle the request.
    // Mainly, the loader will retry the request without the Authorization
    // header if the preflight request fails.
    mojo::MakeSelfOwnedReceiver(
        std::make_unique<ContextualTasksURLLoader>(
            request_id, options, request, std::move(client), traffic_annotation,
            std::move(target_factory_clone)),
        std::move(loader));
  }

  std::string ch_ua_full_version_list_;

  mojo::Remote<network::mojom::URLLoaderFactory> target_factory_;
  mojo::Remote<network::mojom::URLLoaderFactory> main_partition_factory_;
  base::WeakPtr<ContextualTasksUiService> ui_service_;
  base::WeakPtr<content::WebContents> web_contents_;
  const bool is_navigation_;
  const network::OriginatingProcessId process_id_;
  const net::IsolationInfo isolation_info_;
  const bool is_outermost_main_frame_;
  const base::UnguessableToken network_restrictions_id_;
  const bool is_initially_signed_in_;
  base::WeakPtrFactory<ContextualTasksProxyingURLLoaderFactory> weak_factory_{
      this};
};

}  // namespace

void MaybeInterceptURLLoaderFactory(
    content::RenderFrameHost* frame,
    content::ContentBrowserClient::URLLoaderFactoryType type,
    network::URLLoaderFactoryBuilder& factory_builder) {
  if (!frame ||
      (type !=
           content::ContentBrowserClient::URLLoaderFactoryType::kNavigation &&
       type != content::ContentBrowserClient::URLLoaderFactoryType::
                   kDocumentSubResource)) {
    return;
  }

  content::WebContents* owner_web_contents = nullptr;

#if BUILDFLAG(ENABLE_EXTENSIONS)
  // Check if this is a WebView guest.
  extensions::WebViewGuest* guest =
      extensions::WebViewGuest::FromRenderFrameHost(frame);
  if (!guest) {
    return;
  }

  // Check if the owner is the Contextual Tasks WebUI.
  owner_web_contents = guest->owner_web_contents();
#endif

  if (!owner_web_contents) {
    return;
  }

  const GURL& owner_url = owner_web_contents->GetLastCommittedURL();
  if (owner_url.scheme() != content::kChromeUIScheme ||
      owner_url.host() != chrome::kChromeUIContextualTasksHost) {
    OMNIBOX_LOG("nav_trace") << "ContextualTasks navigation trace: "
               "MaybeInterceptURLLoaderFactory owner_url is not "
               "chrome://contextual-tasks";
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(frame->GetProcess()->GetBrowserContext());
  ContextualTasksUiService* ui_service =
      ContextualTasksUiServiceFactory::GetForBrowserContext(profile);

  if (!ui_service) {
    OMNIBOX_LOG("nav_trace") << "ContextualTasks navigation trace: "
               "MaybeInterceptURLLoaderFactory ui_service is null";
    return;
  }

  const bool is_navigation =
      type == content::ContentBrowserClient::URLLoaderFactoryType::kNavigation;
  net::IsolationInfo isolation_info =
      frame->GetPendingIsolationInfoForSubresources();
  if (!is_navigation && !isolation_info.frame_origin().has_value()) {
    return;
  }

  // Insert the proxy factory.
  auto [receiver, remote] = factory_builder.Append();

  OMNIBOX_LOG("nav_trace") << "ContextualTasks navigation trace: "
             "MaybeInterceptURLLoaderFactory creating proxy factory";
  base::MakeSelfDeleting<ContextualTasksProxyingURLLoaderFactory>(
      std::move(receiver), std::move(remote), ui_service,
      owner_web_contents->GetWeakPtr(), is_navigation,
      content::ToOriginatingProcessId(frame->GetProcess()->GetID()),
      std::move(isolation_info), !frame->GetParentOrOuterDocument(),
      frame->GetNetworkRestrictionsID());
}

}  // namespace contextual_tasks
