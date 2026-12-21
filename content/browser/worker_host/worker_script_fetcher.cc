// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/worker_host/worker_script_fetcher.h"

#include <variant>

#include "base/auto_reset.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/task/single_thread_task_runner.h"
#include "content/browser/connection_allowlist_utils.h"
#include "content/browser/data_url_loader_factory.h"
#include "content/browser/devtools/devtools_agent_host_impl.h"
#include "content/browser/devtools/devtools_instrumentation.h"
#include "content/browser/devtools/devtools_session.h"
#include "content/browser/devtools/network_service_devtools_observer.h"
#include "content/browser/devtools/render_frame_devtools_agent_host.h"
#include "content/browser/file_system/file_system_url_loader_factory.h"
#include "content/browser/loader/browser_initiated_resource_request.h"
#include "content/browser/loader/file_url_loader_factory.h"
#include "content/browser/loader/url_loader_factory_utils.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/policy_container_host.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_preferences_util.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/service_worker/service_worker_main_resource_handle.h"
#include "content/browser/storage_partition_impl.h"
#include "content/browser/url_loader_factory_params_helper.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/browser/worker_host/dedicated_worker_host.h"
#include "content/browser/worker_host/network_restrictions_worker_throttle.h"
#include "content/browser/worker_host/worker_script_loader.h"
#include "content/browser/worker_host/worker_script_loader_factory.h"
#include "content/common/features.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/child_process_host.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/global_request_id.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/shared_cors_origin_access_list.h"
#include "content/public/browser/url_loader_throttles.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui_url_loader_factory.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/referrer.h"
#include "content/public/common/url_constants.h"
#include "content/public/common/url_utils.h"
#include "ipc/constants.mojom.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "net/base/isolation_info.h"
#include "net/base/net_errors.h"
#include "net/http/http_request_headers.h"
#include "net/storage_access_api/status.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/cpp/constants.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/ip_address_space_util.h"
#include "services/network/public/cpp/permissions_policy/permissions_policy.h"
#include "services/network/public/cpp/record_ontransfersizeupdate_utils.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/mojom/client_security_state.mojom.h"
#include "services/network/public/mojom/early_hints.mojom.h"
#include "services/network/public/mojom/network_service.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/blink/public/common/loader/throttling_url_loader.h"
#include "third_party/blink/public/common/loader/url_loader_factory_bundle.h"
#include "third_party/blink/public/common/loader/url_loader_throttle.h"
#include "third_party/blink/public/common/renderer_preferences/renderer_preferences.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom.h"

namespace content {

namespace {

const net::NetworkTrafficAnnotationTag kWorkerScriptLoadTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("worker_script_load",
                                        R"(
      semantics {
        sender: "Web Worker Script Load"
        description:
          "This request is issued by Web Worker to fetch its main script."
        trigger:
          "Calling new Worker() or SharedWorker()."
        data: "Anything the initiator wants to send."
        destination: OTHER
      }
      policy {
        cookies_allowed: YES
        cookies_store: "user"
        setting: "This request can be prevented by disabling JavaScript."
        chrome_policy {
          URLBlocklist {
            URLBlocklist: { entries: '*' }
          }
        }
        chrome_policy {
          URLAllowlist {
            URLAllowlist { }
          }
        }
      }
)");

// TODO(nhiroki): Align this function with AddAdditionalRequestHeaders() in
// navigation_request.cc, FrameFetchContext, and WorkerFetchContext.
void AddAdditionalRequestHeaders(network::ResourceRequest* resource_request,
                                 BrowserContext* browser_context) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);

  // TODO(nhiroki): Return early when the request is neither HTTP nor HTTPS
  // (i.e., Blob URL or Data URL). This should be checked by
  // SchemeIsHTTPOrHTTPS(), but currently cross-origin workers on extensions
  // are allowed and the check doesn't work well. See https://crbug.com/867302.

  // Set the "Accept" header.
  resource_request->headers.SetHeaderIfMissing(
      net::HttpRequestHeaders::kAccept, network::kDefaultAcceptHeaderValue);

  blink::RendererPreferences renderer_preferences;
  UpdateRendererPreferencesForWorkerHelper(browser_context,
                                           &renderer_preferences);
  UpdateAdditionalHeadersForBrowserInitiatedRequest(
      &resource_request->headers, browser_context,
      /*should_update_existing_headers=*/false, renderer_preferences,
      BrowserInitiatedRequestSource::kWorkerScript);
}

// Build `PolicyContainerPolicies` from the worker script response headers or
// inherit from the creator for local schemes.
PolicyContainerPolicies ComputePolicyContainerPoliciesForWorker(
    const GURL& final_response_url,
    network::mojom::URLResponseHead* response_head,
    const PolicyContainerPolicies* creator_policies) {
  PolicyContainerPolicies policies;
  if (final_response_url.SchemeIsLocal() && creator_policies) {
    policies = creator_policies->Clone();
  } else if (response_head && response_head->parsed_headers) {
    policies =
        PolicyContainerPolicies(final_response_url, response_head, nullptr);
  }
  policies.connection_allowlists = GetConnectionAllowlistsForWorker(
      final_response_url, response_head, creator_policies,
      final_response_url.SchemeIsLocal());
  return policies;
}

void DidCreateScriptLoader(
    WorkerScriptFetcher::CompletionCallback callback,
    std::unique_ptr<blink::PendingURLLoaderFactoryBundle>
        subresource_loader_factories,
    const network::mojom::ClientSecurityStatePtr& client_security_state,
    std::optional<GlobalRenderFrameHostId> ancestor_render_frame_host_id,
    const base::UnguessableToken& devtools_worker_token,
    const GURL& initial_request_url,
    std::optional<PolicyContainerPolicies> creator_policies,
    bool strip_ssl_info,
    blink::mojom::WorkerMainScriptLoadParamsPtr main_script_load_params,
    const network::URLLoaderCompletionStatus* completion_status) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK_NE(main_script_load_params.is_null(), completion_status == nullptr,
           base::NotFatalUntil::M160);
  TRACE_EVENT("loading", "DidCreateScriptLoader");

  // Figure out the final response URL.
  GURL final_response_url;
  network::mojom::IPAddressSpace response_address_space =
      network::mojom::IPAddressSpace::kUnknown;

  // The load succeeded iff `main_script_load_params` is not nullptr.
  if (main_script_load_params) {
    final_response_url = WorkerScriptFetcher::DetermineFinalResponseUrl(
        initial_request_url, main_script_load_params.get());

    response_address_space = network::CalculateResourceAddressSpace(
        final_response_url,
        main_script_load_params->response_head->remote_endpoint);
  } else if (completion_status->cors_error_status) {
    response_address_space =
        completion_status->cors_error_status->resource_address_space;
  }

  if (client_security_state && ancestor_render_frame_host_id) {
    // Attempt to log the private network access on the ancestor RFHI, if still
    // alive. There is no content/ API to log a `WebFeature` use for a worker.
    auto* ancestor_render_frame_host =
        RenderFrameHostImpl::FromID(*ancestor_render_frame_host_id);
    if (ancestor_render_frame_host &&
        network::IsLessPublicAddressSpace(
            response_address_space, client_security_state->ip_address_space)) {
      GetContentClient()->browser()->LogWebFeatureForCurrentPage(
          ancestor_render_frame_host,
          blink::mojom::WebFeature::kPrivateNetworkAccessFetchedWorkerScript);
    }
  }

  // The load succeeded iff `main_script_load_params` is not nullptr.
  if (main_script_load_params) {
    devtools_instrumentation::OnWorkerMainScriptResponseReceived(
        devtools_worker_token, initial_request_url, final_response_url,
        *main_script_load_params);
    WorkerScriptFetcher::MaybeStripSslInfoForRenderer(strip_ssl_info,
                                                      *main_script_load_params);

    // Note: Unlike in the spec, the referrer policy will be lazily calculated
    // by the renderer in `(Shared/Dedicated)WorkerGlobalScope::Initialize()`.
    // https://html.spec.whatwg.org/C/#creating-a-policy-container-from-a-fetch-response
    PolicyContainerPolicies policies = ComputePolicyContainerPoliciesForWorker(
        final_response_url, main_script_load_params->response_head.get(),
        base::OptionalToPtr(creator_policies));

    std::move(callback).Run(std::make_optional<WorkerScriptFetcherResult>(
        std::move(subresource_loader_factories),
        std::move(main_script_load_params), std::move(policies),
        final_response_url));
  } else {
    std::move(callback).Run(std::nullopt);
  }
}

bool ShouldCreateWebUILoader(RenderFrameHostImpl* creator_render_frame_host) {
  if (!creator_render_frame_host) {
    return false;
  }

  if (creator_render_frame_host->GetWebUI() == nullptr) {
    return false;
  }

  auto requesting_scheme =
      creator_render_frame_host->GetLastCommittedOrigin().scheme();
  if (requesting_scheme == kChromeUIScheme) {
    return true;
  }
  if (requesting_scheme == kChromeUIUntrustedScheme) {
    return true;
  }
  if (requesting_scheme == kChromeDevToolsScheme) {
    return true;
  }
  return false;
}

}  // namespace

WorkerScriptFetcherResult::WorkerScriptFetcherResult(
    std::unique_ptr<blink::PendingURLLoaderFactoryBundle>
        subresource_loader_factories,
    blink::mojom::WorkerMainScriptLoadParamsPtr main_script_load_params,
    PolicyContainerPolicies policy_container_policies,
    const GURL& final_response_url)
    : subresource_loader_factories(std::move(subresource_loader_factories)),
      main_script_load_params(std::move(main_script_load_params)),
      policy_container_policies(std::move(policy_container_policies)),
      final_response_url(final_response_url) {
  CHECK(this->main_script_load_params);
  CHECK(this->main_script_load_params->response_head);
  CHECK(this->main_script_load_params->response_head->parsed_headers);
}

WorkerScriptFetcherResult::WorkerScriptFetcherResult(
    WorkerScriptFetcherResult&& other) = default;
WorkerScriptFetcherResult& WorkerScriptFetcherResult::operator=(
    WorkerScriptFetcherResult&& other) = default;
WorkerScriptFetcherResult::~WorkerScriptFetcherResult() = default;

void WorkerScriptFetcher::CreateAndStart(
    int worker_process_id,
    const DedicatedOrSharedWorkerToken& worker_token,
    const GURL& initial_request_url,
    RenderFrameHostImpl& ancestor_render_frame_host,
    RenderFrameHostImpl* creator_render_frame_host,
    DedicatedWorkerHost* creator_worker,
    const net::SiteForCookies& site_for_cookies,
    const url::Origin& request_initiator,
    const blink::StorageKey& request_initiator_storage_key,
    const net::IsolationInfo& trusted_isolation_info,
    network::mojom::ClientSecurityStatePtr client_security_state,
    network::mojom::CredentialsMode credentials_mode,
    blink::mojom::FetchClientSettingsObjectPtr
        outside_fetch_client_settings_object,
    network::mojom::RequestDestination request_destination,
    bool file_url_support,
    scoped_refptr<ServiceWorkerContextWrapper> service_worker_context,
    ServiceWorkerMainResourceHandle* service_worker_handle,
    scoped_refptr<network::SharedURLLoaderFactory> blob_url_loader_factory,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_override,
    StoragePartitionImpl* storage_partition,
    const std::string& storage_domain,
    const base::UnguessableToken& devtools_worker_token,
    bool require_cross_site_request_for_cookies,
    net::StorageAccessApiStatus storage_access_api_status,
    const base::UnguessableToken& worker_network_restrictions_id,
    const base::UnguessableToken& creator_network_restrictions_id,
    std::optional<PolicyContainerPolicies> creator_policies,
    CompletionCallback callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(client_security_state, base::NotFatalUntil::M160);
  CHECK(storage_partition, base::NotFatalUntil::M160);
  DCHECK(request_destination == network::mojom::RequestDestination::kWorker ||
         request_destination ==
             network::mojom::RequestDestination::kSharedWorker)
      << static_cast<int>(request_destination);

  BrowserContext* browser_context = storage_partition->browser_context();
  if (!browser_context || browser_context->ShutdownStarted()) {
    // The browser is shutting down. Just drop this request.
    return;
  }

  // TODO(crbug.com/41472712): Filesystem URL support on shared workers
  // are now broken.
  bool filesystem_url_support =
      request_destination == network::mojom::RequestDestination::kWorker;

  // Set up the factory bundle for non-NetworkService URLs, e.g.,
  // chrome-extension:// URLs. One factory bundle is consumed by the browser
  // for WorkerScriptLoaderFactory, and one is sent to the renderer for
  // subresource loading.
  std::unique_ptr<blink::PendingURLLoaderFactoryBundle>
      factory_bundle_for_browser = CreateFactoryBundle(
          LoaderType::kMainResource, worker_process_id, storage_partition,
          storage_domain, file_url_support, filesystem_url_support,
          creator_render_frame_host, request_initiator_storage_key,
          request_destination);
  std::unique_ptr<blink::PendingURLLoaderFactoryBundle>
      subresource_loader_factories = CreateFactoryBundle(
          LoaderType::kSubResource, worker_process_id, storage_partition,
          storage_domain, file_url_support, filesystem_url_support,
          creator_render_frame_host, request_initiator_storage_key,
          request_destination);

  // Create a resource request for initiating worker script fetch from the
  // browser process.
  std::unique_ptr<network::ResourceRequest> resource_request;

  // Determine the referrer for the worker script request based on the spec.
  // https://w3c.github.io/webappsec-referrer-policy/#determine-requests-referrer
  Referrer sanitized_referrer = Referrer::SanitizeForRequest(
      initial_request_url,
      Referrer(outside_fetch_client_settings_object->outgoing_referrer,
               outside_fetch_client_settings_object->policy_container_policies
                   ->referrer_policy));

  resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->url = initial_request_url;
  resource_request->site_for_cookies = site_for_cookies;
  resource_request->request_initiator = request_initiator;
  resource_request->referrer = sanitized_referrer.url;

  // DevTools throttling profiles are only associated with local frame roots,
  // not each individual frame. If the creator is a worker on the other hand,
  // we should use its token for throttling.
  if (creator_worker) {  // a nested dedicated worker
    resource_request->throttling_profile_id =
        creator_worker->GetDevToolsToken().value();
  } else {
    RenderFrameHostImpl* local_root_rfh = creator_render_frame_host;
    while (!local_root_rfh->is_local_root()) {
      local_root_rfh = local_root_rfh->GetParent();
    }
    CHECK(local_root_rfh);
    resource_request->throttling_profile_id =
        local_root_rfh->GetDevToolsFrameToken();
  }
  resource_request->referrer_policy = Referrer::ReferrerPolicyForUrlRequest(
      outside_fetch_client_settings_object->policy_container_policies
          ->referrer_policy);
  resource_request->destination = request_destination;
  resource_request->credentials_mode = credentials_mode;
  // To be used for the first party context check.
  resource_request->trusted_params = network::ResourceRequest::TrustedParams();
  resource_request->trusted_params->isolation_info =
      ancestor_render_frame_host.GetStorageKey().ToPartialNetIsolationInfo();
  resource_request->storage_access_api_status = storage_access_api_status;
  if (auto* web_contents =
          WebContentsImpl::FromRenderFrameHostImpl(&ancestor_render_frame_host);
      web_contents &&
      web_contents->DoesWebContentsDisallowServiceWorkerControl()) {
    resource_request->skip_service_worker = true;
  }

  // TODO(https://crbug.com/406525486): Permissions policies for workers are
  // currently not supported so an all-blocking permissions policy is set.
  // Propagate the actual permissions policy once it is available.
  resource_request->permissions_policy =
      *network::PermissionsPolicy::CreateFromParsedPolicy(
          {}, url::Origin::Create(resource_request->url));

  // For a classic worker script request:
  // https://html.spec.whatwg.org/C/#fetch-a-classic-worker-script
  // Step 1: "Let request be a new request whose ..., mode is "same-origin",
  // ..."
  //
  // For a module worker script request:
  // https://html.spec.whatwg.org/C/#fetch-a-single-module-script
  // Step 6: "If destination is "worker" or "sharedworker" and the top-level
  // module fetch flag is set, then set request's mode to "same-origin"."
  resource_request->mode = network::mojom::RequestMode::kSameOrigin;

  switch (request_destination) {
    case network::mojom::RequestDestination::kWorker:
      resource_request->resource_type =
          static_cast<int>(blink::mojom::ResourceType::kWorker);
      break;
    case network::mojom::RequestDestination::kSharedWorker:
      resource_request->resource_type =
          static_cast<int>(blink::mojom::ResourceType::kSharedWorker);
      break;
    default:
      NOTREACHED() << static_cast<int>(request_destination);
  }

  // Upgrade the request to an a priori authenticated URL, if appropriate.
  // https://w3c.github.io/webappsec-upgrade-insecure-requests/#upgrade-request
  resource_request->upgrade_if_insecure =
      outside_fetch_client_settings_object->insecure_requests_policy ==
      blink::mojom::InsecureRequestsPolicy::kUpgrade;

  AddAdditionalRequestHeaders(resource_request.get(), browser_context);

  // Notify that the request for fetching the main worker script is about to
  // start to DevTools. It fires `Network.onRequestWillBeSent` event. For
  // dedicated workers, `creator_render_frame_host` can be null when a worker
  // is nested. So reports to DevTools in the ancestor's frame instead. For
  // shared workers, `ancestor_render_frame_host` and
  // `creator_render_frame_host` are always same.
  devtools_instrumentation::OnWorkerMainScriptRequestWillBeSent(
      ancestor_render_frame_host, creator_worker, devtools_worker_token,
      *resource_request);

  WorkerScriptFetcher::CreateScriptLoader(
      worker_process_id, worker_token, request_initiator_storage_key,
      initial_request_url, ancestor_render_frame_host,
      creator_render_frame_host, creator_worker, trusted_isolation_info,
      std::move(client_security_state), std::move(resource_request),
      std::move(factory_bundle_for_browser),
      std::move(subresource_loader_factories),
      std::move(service_worker_context), service_worker_handle,
      std::move(blob_url_loader_factory),
      std::move(url_loader_factory_override), devtools_worker_token,
      require_cross_site_request_for_cookies, worker_network_restrictions_id,
      creator_network_restrictions_id, std::move(creator_policies),
      std::move(callback));
}

void WorkerScriptFetcher::CreateScriptLoader(
    int worker_process_id,
    const DedicatedOrSharedWorkerToken& worker_token,
    const blink::StorageKey& worker_storage_key,
    const GURL& initial_request_url,
    RenderFrameHostImpl& ancestor_render_frame_host,
    RenderFrameHostImpl* creator_render_frame_host,
    const DedicatedWorkerHost* creator_worker,
    const net::IsolationInfo& trusted_isolation_info,
    network::mojom::ClientSecurityStatePtr client_security_state,
    std::unique_ptr<network::ResourceRequest> resource_request,
    std::unique_ptr<blink::PendingURLLoaderFactoryBundle>
        factory_bundle_for_browser_info,
    std::unique_ptr<blink::PendingURLLoaderFactoryBundle>
        subresource_loader_factories,
    scoped_refptr<ServiceWorkerContextWrapper> service_worker_context,
    ServiceWorkerMainResourceHandle* service_worker_handle,
    scoped_refptr<network::SharedURLLoaderFactory> blob_url_loader_factory,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_override,
    const base::UnguessableToken& devtools_worker_token,
    bool require_cross_site_request_for_cookies,
    const base::UnguessableToken& worker_network_restrictions_id,
    const base::UnguessableToken& creator_network_restrictions_id,
    std::optional<PolicyContainerPolicies> creator_policies,
    WorkerScriptFetcher::CompletionCallback callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(client_security_state, base::NotFatalUntil::M160);
  TRACE_EVENT("loading", "WorkerScriptFetcher::CreateScriptLoader");

  RenderProcessHost* factory_process =
      RenderProcessHost::FromID(worker_process_id);
  CHECK(factory_process,
        base::NotFatalUntil::M160);  // Checked by callers of the Start method.

  BrowserContext* browser_context = factory_process->GetBrowserContext();
  CHECK(browser_context,
        base::NotFatalUntil::M160);  // Checked in the Start method.

  // Do not enforce COEP or Document-Isolation-Policy on the main script fetch.
  client_security_state->cross_origin_embedder_policy =
      network::CrossOriginEmbedderPolicy();
  client_security_state->document_isolation_policy =
      network::DocumentIsolationPolicy();

  // Create the URL loader factory for WorkerScriptLoaderFactory to use to load
  // the main script.
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory;
  if (blob_url_loader_factory) {
    // If we have a blob_url_loader_factory just use that directly rather than
    // creating a new URLLoaderFactoryBundle.
    url_loader_factory = std::move(blob_url_loader_factory);
  } else if (url_loader_factory_override) {
    // For unit tests.
    url_loader_factory = std::move(url_loader_factory_override);
  } else {
    // Add the default factory to the bundle for browser.
    CHECK(factory_bundle_for_browser_info, base::NotFatalUntil::M160);
    mojo::PendingRemote<network::mojom::URLLoaderNetworkServiceObserver>
        url_loader_network_observer;
    mojo::PendingRemote<network::mojom::DevToolsObserver> devtools_observer;
    // If we have a |creator_render_frame_host| associate the load with that
    // RenderFrameHostImpl. Note that |factory_process| may be different than
    // the |creator_render_frame_host|'s RenderProcessHost.
    if (creator_render_frame_host) {
      url_loader_network_observer =
          factory_process->GetStoragePartition()
              ->CreateURLLoaderNetworkObserverForFrame(
                  content::GlobalRenderFrameHostId(
                      creator_render_frame_host->GetProcess()->GetID(),
                      creator_render_frame_host->GetRoutingID()));
    }

    auto* frame_devtools_host =
        RenderFrameDevToolsAgentHost::GetFor(&ancestor_render_frame_host);
    if (frame_devtools_host) {
      devtools_observer = NetworkServiceDevToolsObserver::MakeSelfOwned(
          frame_devtools_host->GetId());
    }

    const url::Origin& request_initiator = *resource_request->request_initiator;
    // TODO(crbug.com/40122194): Pass the Mojo remote which is connected
    // to the COEP reporter in DedicatedWorkerHost.
    // TODO(crbug.com/382243021): Pass the Mojo remote connected to a DIP
    // reporter in DedicatedWorkerHost.
    network::mojom::URLLoaderFactoryParamsPtr factory_params =
        URLLoaderFactoryParamsHelper::CreateForWorker(
            factory_process, request_initiator, trusted_isolation_info,
            /*coep_reporter=*/mojo::NullRemote(),
            /*dip_reporter*/ mojo::NullRemote(),
            std::move(url_loader_network_observer),
            std::move(devtools_observer), client_security_state.Clone(),
            creator_network_restrictions_id, /*debug_tag=*/"CreateScriptLoader",
            require_cross_site_request_for_cookies,
            /*is_for_service_worker=*/false);
    // We are sure the URLLoaderFactory made with the param is only used within
    // `WorkerScriptFetcher` in the browser process. We can mark this trusted
    // safely.
    factory_params->is_trusted = true;

    bool bypass_redirect_checks = false;
    // TODO(crbug.com/40139181): The UKM ID could be computed.
    constexpr ukm::SourceIdObj source_id = ukm::kInvalidSourceIdObj;
    url_loader_factory::CreateAndConnectToPendingReceiver(
        factory_bundle_for_browser_info->pending_default_factory()
            .InitWithNewPipeAndPassReceiver(),
        ContentBrowserClient::URLLoaderFactoryType::kWorkerMainResource,
        url_loader_factory::TerminalParams::ForNetworkContext(
            factory_process->GetStoragePartition()->GetNetworkContext(),
            std::move(factory_params),
            url_loader_factory::HeaderClientOption::kAllow,
            url_loader_factory::FactoryOverrideOption::kAllow),
        url_loader_factory::ContentClientParams(
            browser_context, creator_render_frame_host,
            factory_process->GetDeprecatedID(), request_initiator,
            net::IsolationInfo(), source_id, &bypass_redirect_checks),
        devtools_instrumentation::WillCreateURLLoaderFactoryParams::
            ForWorkerMainScript(resource_request->destination, creator_worker,
                                devtools_worker_token,
                                ancestor_render_frame_host));

    factory_bundle_for_browser_info->set_bypass_redirect_checks(
        bypass_redirect_checks);
    url_loader_factory = base::MakeRefCounted<blink::URLLoaderFactoryBundle>(
        std::move(factory_bundle_for_browser_info));
  }

  // Start loading a web worker main script.
  // TODO(nhiroki): Figure out what we should do in |wc_getter| for loading web
  // worker's main script. Returning the WebContents of the closest ancestor's
  // frame is a possible option, but it doesn't work when a shared worker
  // creates a dedicated worker after the closest ancestor's frame is gone. The
  // frame tree node ID has the same issue.
  base::RepeatingCallback<WebContents*()> wc_getter =
      base::BindRepeating([]() -> WebContents* { return nullptr; });
  FrameTreeNodeId frame_tree_node_id = FrameTreeNodeId();
#if BUILDFLAG(IS_FUCHSIA)
  // To make `WebEngineContentBrowserClient::CreateURLLoaderThrottles()`
  // returns throttles, valid `frame_tree_node_id` and `wc_getter` should
  // be passed. See crbug.com/40244093#comment17.
  // Upon `UrlRequestRewriteDoesNotAddHeadersForSharedWorkers`, SharedWorkers
  // are not expected to return throttles and excluded.
  //
  // In case of the corner case a shared worker creates a dedicated worker after
  // the closest ancestor's frame is gone, `wc_getter` will returns nullptr,
  // and `WebEngineContentBrowserClient::CreateURLLoaderThrottles()` also
  // returns {}.
  if (std::holds_alternative<blink::DedicatedWorkerToken>(worker_token)) {
    frame_tree_node_id = ancestor_render_frame_host.GetFrameTreeNodeId();
    wc_getter = base::BindRepeating(&WebContents::FromFrameTreeNodeId,
                                    frame_tree_node_id);
  }
#endif
  std::vector<std::unique_ptr<blink::URLLoaderThrottle>> throttles =
      CreateContentBrowserURLLoaderThrottles(
          *resource_request, browser_context, wc_getter,
          nullptr /* navigation_ui_data */, frame_tree_node_id,
          /*navigation_id=*/std::nullopt);

  if (!worker_network_restrictions_id.is_empty() && creator_policies) {
    if (auto throttle = NetworkRestrictionsWorkerThrottle::Create(
            static_cast<StoragePartitionImpl*>(
                factory_process->GetStoragePartition())
                ->GetWeakPtr(),
            worker_network_restrictions_id, creator_policies->Clone(),
            ancestor_render_frame_host.GetWeakPtr(),
            /*is_service_worker=*/false)) {
      throttles.push_back(std::move(throttle));
    }
  }

  // Create a BrowserContext getter using |service_worker_context|.
  // This context is aware of shutdown and safely returns a nullptr
  // instead of a destroyed BrowserContext in that case.
  auto browser_context_getter =
      base::BindRepeating(&ServiceWorkerContextWrapper::browser_context,
                          std::move(service_worker_context));

  const bool capture_devtools_record =
      base::FeatureList::IsEnabled(
          network::features::kDevToolsNetworkEventsInBrowser) &&
      DevToolsSession::GetRootSessionCount() > 0;
  // Request load timing and SSLInfo so the browser-side worker main script
  // store can populate connection and security fields even when the creator
  // target has no enabled NetworkHandler. Strip SSLInfo before forwarding to
  // the renderer if DevTools did not already request it via
  // devtools_request_id.
  bool strip_ssl_info = false;
  if (capture_devtools_record) {
    resource_request->enable_load_timing = true;
    strip_ssl_info = !resource_request->devtools_request_id.has_value();
  }

  // This fetcher will delete itself. See the class level comment.
  // TODO(crbug.com/379869738) Remove FromUnsafeValue.
  auto* script_fetcher = new WorkerScriptFetcher(
      std::make_unique<WorkerScriptLoaderFactory>(
          ChildProcessId::FromUnsafeValue(worker_process_id), worker_token,
          worker_storage_key, trusted_isolation_info, service_worker_handle,
          browser_context_getter, std::move(url_loader_factory)),
      std::move(resource_request), strip_ssl_info,
      base::BindOnce(DidCreateScriptLoader, std::move(callback),
                     std::move(subresource_loader_factories),
                     std::move(client_security_state),
                     ancestor_render_frame_host.GetGlobalId(),
                     devtools_worker_token, initial_request_url,
                     std::move(creator_policies), strip_ssl_info));
  script_fetcher->Start(std::move(throttles));
}

std::unique_ptr<blink::PendingURLLoaderFactoryBundle>
WorkerScriptFetcher::CreateFactoryBundle(
    LoaderType loader_type,
    int worker_process_id,
    StoragePartitionImpl* storage_partition,
    const std::string& storage_domain,
    bool file_support,
    bool filesystem_url_support,
    RenderFrameHostImpl* creator_render_frame_host,
    const blink::StorageKey& request_initiator_storage_key,
    network::mojom::RequestDestination request_destination) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);

  ContentBrowserClient::NonNetworkURLLoaderFactoryMap non_network_factories;
  non_network_factories.emplace(url::kDataScheme,
                                DataURLLoaderFactory::Create());
  if (filesystem_url_support) {
    non_network_factories.emplace(
        url::kFileSystemScheme,
        CreateFileSystemURLLoaderFactory(
            worker_process_id, FrameTreeNodeId(),
            storage_partition->GetFileSystemContext(), storage_domain,
            request_initiator_storage_key));
  }
  if (file_support) {
    // USER_VISIBLE because worker script fetch may affect the UI.
    base::TaskPriority file_factory_priority = base::TaskPriority::USER_VISIBLE;
    non_network_factories.emplace(
        url::kFileScheme, FileURLLoaderFactory::Create(
                              storage_partition->browser_context()->GetPath(),
                              storage_partition->browser_context()
                                  ->GetSharedCorsOriginAccessList(),
                              file_factory_priority));
  }

  switch (loader_type) {
    case LoaderType::kMainResource:
      GetContentClient()
          ->browser()
          ->RegisterNonNetworkWorkerMainResourceURLLoaderFactories(
              storage_partition->browser_context(),
              request_initiator_storage_key.origin(), request_destination,
              &non_network_factories);
      break;
    case LoaderType::kSubResource:
      GetContentClient()
          ->browser()
          ->RegisterNonNetworkSubresourceURLLoaderFactories(
              worker_process_id, IPC::mojom::kRoutingIdNone,
              request_initiator_storage_key.origin(), &non_network_factories);
      break;
  }

  // Create WebUI loader for chrome://, chrome-untrusted://, or devtools://
  // workers from WebUI frames of the same scheme.
  if (ShouldCreateWebUILoader(creator_render_frame_host)) {
    auto requesting_scheme =
        creator_render_frame_host->GetLastCommittedOrigin().scheme();
    non_network_factories.emplace(
        requesting_scheme, CreateWebUIURLLoaderFactory(
                               creator_render_frame_host, requesting_scheme,
                               /*allowed_hosts=*/base::flat_set<std::string>(),
                               request_initiator_storage_key.origin()));
  }

  auto factory_bundle =
      std::make_unique<blink::PendingURLLoaderFactoryBundle>();
  for (auto& pair : non_network_factories) {
    const std::string& scheme = pair.first;
    mojo::PendingRemote<network::mojom::URLLoaderFactory>& pending_remote =
        pair.second;
    factory_bundle->pending_scheme_specific_factories().emplace(
        scheme, std::move(pending_remote));
  }

  return factory_bundle;
}

// LINT.IfChange(DetermineFinalResponseUrl)
GURL WorkerScriptFetcher::DetermineFinalResponseUrl(
    const GURL& initial_request_url,
    blink::mojom::WorkerMainScriptLoadParams* main_script_load_params) {
  CHECK(main_script_load_params, base::NotFatalUntil::M160);

  // Local-scheme requests never produce redirects or service worker responses
  // (enforced in `WorkerScriptLoader` and
  // `WorkerScriptFetcher::OnReceiveRedirect`).
  if (initial_request_url.SchemeIsLocal()) {
    return initial_request_url;
  }

  network::mojom::URLResponseHead* url_response_head =
      main_script_load_params->response_head.get();

  // First check the URL list from the service worker.
  if (!url_response_head->url_list_via_service_worker.empty()) {
    CHECK(url_response_head->was_fetched_via_service_worker,
          base::NotFatalUntil::M160);
    return url_response_head->url_list_via_service_worker.back();
  }

  // Then check the list of redirects.
  if (!main_script_load_params->redirect_infos.empty()) {
    return main_script_load_params->redirect_infos.back().new_url;
  }

  // No redirection happened. The initial request URL was used for the response.
  return initial_request_url;
}
// LINT.ThenChange(//third_party/blink/renderer/core/workers/dedicated_worker.cc:DetermineFinalResponseUrl)

// static
PolicyContainerPolicies
WorkerScriptFetcher::ComputePolicyContainerPoliciesForTesting(
    const GURL& final_response_url,
    network::mojom::URLResponseHead* response_head,
    const PolicyContainerPolicies* creator_policies) {
  return ComputePolicyContainerPoliciesForWorker(
      final_response_url, response_head, creator_policies);
}

WorkerScriptFetcher::WorkerScriptFetcher(
    std::unique_ptr<WorkerScriptLoaderFactory> script_loader_factory,
    std::unique_ptr<network::ResourceRequest> resource_request,
    bool send_ssl_info,
    CreateAndStartCallback callback)
    : script_loader_factory_(std::move(script_loader_factory)),
      request_id_(GlobalRequestID::MakeBrowserInitiated().request_id),
      resource_request_(std::move(resource_request)),
      callback_(std::move(callback)),
      send_ssl_info_(send_ssl_info) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
}

WorkerScriptFetcher::~WorkerScriptFetcher() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
}

void WorkerScriptFetcher::Start(
    std::vector<std::unique_ptr<blink::URLLoaderThrottle>> throttles) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);

  auto shared_url_loader_factory =
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          script_loader_factory_.get());

  url_loader_ = blink::ThrottlingURLLoader::CreateLoader(
      std::move(throttles), this, kWorkerScriptLoadTrafficAnnotation,
      /*client_receiver_delegate=*/nullptr);
  // A throttle can cancel the request synchronously inside Start(), which
  // invokes OnComplete() before Start() returns. Defer completion while
  // `is_starting_` is set so this fetcher outlives Start() and callers of
  // CreateAndStart() (such as SharedWorkerServiceImpl::CreateWorker()) never
  // see their callback run re-entrantly.
  base::AutoReset<bool> is_starting(&is_starting_, true);
  url_loader_->Start(std::move(shared_url_loader_factory), request_id_,
                     send_ssl_info_
                         ? network::mojom::kURLLoadOptionSendSSLInfoWithResponse
                         : network::mojom::kURLLoadOptionNone,
                     resource_request_.get(),
                     base::SingleThreadTaskRunner::GetCurrentDefault(),
                     /*cors_exempt_header_list=*/std::nullopt);
}

void WorkerScriptFetcher::OnReceiveEarlyHints(
    network::mojom::EarlyHintsPtr early_hints) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
}

void WorkerScriptFetcher::OnReceiveResponse(
    network::mojom::URLResponseHeadPtr response_head,
    mojo::ScopedDataPipeConsumerHandle body,
    std::optional<mojo_base::BigBuffer> cached_metadata) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(!cached_metadata, base::NotFatalUntil::M160);
  // Responses arrive over mojo, never synchronously inside Start().
  CHECK(!is_starting_);
  if (!body) {
    return;
  }

  CHECK(!main_script_load_params_);
  CHECK(url_loader_);
  main_script_load_params_ = blink::mojom::WorkerMainScriptLoadParams::New();
  main_script_load_params_->request_id = request_id_;
  main_script_load_params_->response_head = std::move(response_head);
  main_script_load_params_->response_body = std::move(body);
  // The main script was served by a request interceptor or the default
  // network loader.
  main_script_load_params_->url_loader_client_endpoints = url_loader_->Unbind();
  main_script_load_params_->redirect_infos = std::move(redirect_infos_);
  main_script_load_params_->redirect_response_heads =
      std::move(redirect_response_heads_);

  // Currently `parsed_headers` is null when FileURLLoader is used.
  if (main_script_load_params_->response_head->parsed_headers) {
    std::move(callback_).Run(std::move(main_script_load_params_),
                             nullptr /* completion_status */);
    if (base::WeakPtr<WorkerScriptLoader> script_loader =
            script_loader_factory_->GetScriptLoader()) {
      script_loader->OnFetcherCallbackCalled();
    }
    delete this;
    return;
  }

  GetNetworkService()->ParseHeaders(
      resource_request_->url, main_script_load_params_->response_head->headers,
      base::BindOnce(&WorkerScriptFetcher::DidParseHeaders,
                     weak_factory_.GetWeakPtr()));
}

void WorkerScriptFetcher::OnReceiveRedirect(
    const net::RedirectInfo& redirect_info,
    network::mojom::URLResponseHeadPtr response_head) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  // Redirects arrive asynchronously, never synchronously inside Start().
  CHECK(!is_starting_);

  const GURL& current_url = redirect_infos_.empty()
                                ? resource_request_->url
                                : redirect_infos_.back().new_url;
  if ((current_url.SchemeIsLocal() ||
       !IsSafeRedirectTarget(current_url, redirect_info.new_url)) &&
      base::FeatureList::IsEnabled(
          features::kWorkerScriptLocalSchemeRedirectCheck)) {
    // Reset `url_loader_` before `OnComplete()` deletes `this` so that
    // `ThrottlingURLLoader`'s `WeakWrapperSharedURLLoaderFactory` does not
    // outlive `script_loader_factory_`.
    url_loader_.reset();
    OnComplete(network::URLLoaderCompletionStatus(net::ERR_UNSAFE_REDIRECT));
    return;
  }

  redirect_infos_.push_back(redirect_info);
  redirect_response_heads_.push_back(std::move(response_head));
  url_loader_->FollowRedirect(/*headers_update_params=*/{});
}

void WorkerScriptFetcher::OnUploadProgress(int64_t current_position,
                                           int64_t total_size,
                                           OnUploadProgressCallback callback) {
  NOTREACHED();
}

void WorkerScriptFetcher::OnTransferSizeUpdated(int32_t transfer_size_diff) {
  network::RecordOnTransferSizeUpdatedUMA(
      network::OnTransferSizeUpdatedFrom::kWorkerScriptFetcher);
  NOTREACHED();
}

void WorkerScriptFetcher::OnComplete(
    const network::URLLoaderCompletionStatus& status) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);

  // Successful completion must be passed to `url_loader_client_endpoints` and
  // shouldn't reach here, because in successful fetch `url_loader_->Unbind()`
  // should be called in `WorkerScriptFetcher::OnReceiveResponse` and thus
  // subsequent URLLoaderClient mojo calls shouldn't reach to
  // `WorkerScriptFetcher`.
  CHECK_NE(status.error_code, net::OK);

  if (is_starting_) {
    // A throttle canceled the request synchronously inside Start(). Report it
    // from a separate task so `this` is not deleted mid-Start() and callers of
    // CreateAndStart() are not re-entered while still on the stack.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&WorkerScriptFetcher::OnComplete,
                                  weak_factory_.GetWeakPtr(), status));
    return;
  }

  std::move(callback_).Run(/*main_script_load_params=*/nullptr, &status);
  if (base::WeakPtr<WorkerScriptLoader> script_loader =
          script_loader_factory_->GetScriptLoader()) {
    script_loader->OnFetcherCallbackCalled();
  }
  delete this;
}

void WorkerScriptFetcher::DidParseHeaders(
    network::mojom::ParsedHeadersPtr parsed_headers) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M160);
  CHECK(main_script_load_params_, base::NotFatalUntil::M160);

  main_script_load_params_->response_head->parsed_headers =
      std::move(parsed_headers);

  std::move(callback_).Run(std::move(main_script_load_params_),
                           nullptr /* completion_status */);
  if (base::WeakPtr<WorkerScriptLoader> script_loader =
          script_loader_factory_->GetScriptLoader()) {
    script_loader->OnFetcherCallbackCalled();
  }
  delete this;
}

// static
void WorkerScriptFetcher::MaybeStripSslInfoForRenderer(
    bool strip_ssl_info,
    blink::mojom::WorkerMainScriptLoadParams& main_script_load_params) {
  if (!strip_ssl_info) {
    return;
  }
  for (auto& redirect_head : main_script_load_params.redirect_response_heads) {
    if (redirect_head) {
      redirect_head->ssl_info.reset();
    }
  }
  if (main_script_load_params.response_head) {
    main_script_load_params.response_head->ssl_info.reset();
  }
}

}  // namespace content
