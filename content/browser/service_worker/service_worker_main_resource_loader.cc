// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/service_worker/service_worker_main_resource_loader.h"

#include <optional>
#include <sstream>
#include <string>
#include <utility>

#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/time/time.h"
#include "base/timer/elapsed_timer.h"
#include "base/trace_event/common/trace_event_common.h"
#include "base/trace_event/trace_event.h"
#include "content/browser/loader/navigation_url_loader.h"
#include "content/browser/loader/response_head_update_params.h"
#include "content/browser/renderer_host/frame_tree_node.h"
#include "content/browser/renderer_host/navigation_request.h"
#include "content/browser/renderer_host/policy_container_host.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/browser/service_worker/service_worker_client.h"
#include "content/browser/service_worker/service_worker_container_host.h"
#include "content/browser/service_worker/service_worker_context_core.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/service_worker/service_worker_loader_helpers.h"
#include "content/browser/service_worker/service_worker_metrics.h"
#include "content/browser/service_worker/service_worker_synthetic_response_manager.h"
#include "content/browser/service_worker/service_worker_version.h"
#include "content/common/features.h"
#include "content/common/fetch/fetch_request_type_converters.h"
#include "content/common/service_worker/race_network_request_url_loader_client.h"
#include "content/common/service_worker/service_worker_resource_loader.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "net/base/load_flags.h"
#include "net/base/load_timing_info.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_status_code.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "services/network/public/cpp/constants.h"
#include "services/network/public/cpp/cross_origin_embedder_policy.h"
#include "services/network/public/cpp/document_isolation_policy.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/sri_message_signatures.h"
#include "services/network/public/cpp/timing_allow_origin_parser.h"
#include "services/network/public/mojom/fetch_api.mojom.h"
#include "services/network/public/mojom/service_worker_router_info.mojom.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/service_worker/service_worker_loader_helpers.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_database.mojom-forward.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_fetch_handler_bypass_option.mojom-shared.h"
#include "third_party/blink/public/mojom/service_worker/service_worker_fetch_response_callback.mojom.h"
#include "third_party/blink/public/mojom/use_counter/metrics/web_feature.mojom-shared.h"
#include "third_party/perfetto/include/perfetto/tracing/track.h"
#include "third_party/perfetto/include/perfetto/tracing/track_event_args.h"

namespace content {

namespace {

// LINT.IfChange(ServiceWorkerFetchHandlerInitiatorType)
enum class ServiceWorkerFetchHandlerInitiatorType {
  kFetchHandler = 0,
  kRaceNetworkAndFetchHandler = 1,
  kMaxValue = kRaceNetworkAndFetchHandler,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/service/enums.xml:ServiceWorkerFetchHandlerInitiatorType)

perfetto::NamedTrack GetTracingTrack(
    const ServiceWorkerMainResourceLoader* loader) {
  return perfetto::NamedTrack::FromPointer(
      "content::ServiceWorkerMainResourceLoader", loader);
}

using SyntheticResponseStatus =
    ServiceWorkerSyntheticResponseManager::SyntheticResponseStatus;
using SyntheticResponseEligibility =
    ServiceWorkerMetrics::SyntheticResponseEligibility;

const char kHistogramLoadTiming[] =
    "ServiceWorker.LoadTiming.MainFrame.MainResource";

std::string ComposeFetchEventResultString(
    ServiceWorkerFetchDispatcher::FetchEventResult result,
    const blink::mojom::FetchAPIResponse& response) {
  if (result == ServiceWorkerFetchDispatcher::FetchEventResult::kShouldFallback)
    return "Fallback to network";
  std::stringstream stream;
  stream << "Got response (status_code: " << response.status_code
         << " status_text: '" << response.status_text << "')";
  return stream.str();
}

const std::string_view ComposeNavigationTypeString(
    const network::ResourceRequest& resource_request) {
  return (resource_request.request_initiator &&
          resource_request.request_initiator->IsSameOriginWith(
              resource_request.url))
             ? "SameOriginNavigation"
             : "CrossOriginNavigation";
}

void MaybeSetHeaderReceivedTiming(net::LoadTimingInfo& timing) {
  if (timing.receive_headers_start.is_null()) {
    timing.receive_headers_start = base::TimeTicks::Now();
    timing.receive_headers_end = timing.receive_headers_start;
  }
}

constexpr char kHistogramSyntheticResponseEligibility[] =
    "ServiceWorker.SyntheticResponse.Eligibility";
constexpr char kHistogramHasSearchPrefetchCache[] =
    "ServiceWorker.SyntheticResponse.HasSearchPrefetchCache";

void RecordSyntheticResponseEligibility(
    SyntheticResponseEligibility eligibility) {
  base::UmaHistogramEnumeration(kHistogramSyntheticResponseEligibility,
                                eligibility);
}

void RecordHasSearchPrefetchCache(bool has_cache) {
  base::UmaHistogramBoolean(kHistogramHasSearchPrefetchCache, has_cache);
}

void MaybeSetFetchHandlerBypassOptionForsyntheticResponse(
  ServiceWorkerClient* client,
    blink::mojom::ServiceWorkerFetchHandlerBypassOption option) {
  CHECK(client);
  static const bool bypass_subresource(
      blink::features::kServiceWorkerSyntheticResponseBypassSubresource.Get());
  if (bypass_subresource) {
    client->set_fetch_handler_bypass_option(option);
  }
}

void RecordAutoPreloadDispatchResult(
    ServiceWorkerAutoPreloadDispatchResult result,
    bool is_outermost_main_frame = false) {
  base::UmaHistogramEnumeration("ServiceWorker.AutoPreload.DispatchResult",
                                result);
  if (is_outermost_main_frame) {
    base::UmaHistogramEnumeration(
        "ServiceWorker.AutoPreload.MainFrame.DispatchResult", result);
  }
}

}  // namespace

// This class waits for completion of a stream response from the service worker.
// It calls ServiceWorkerMainResourceLoader::CommitCompleted() upon completion
// of the response.
class ServiceWorkerMainResourceLoader::StreamWaiter
    : public blink::mojom::ServiceWorkerStreamCallback {
 public:
  StreamWaiter(ServiceWorkerMainResourceLoader* owner,
               mojo::PendingReceiver<blink::mojom::ServiceWorkerStreamCallback>
                   callback_receiver)
      : owner_(owner), receiver_(this, std::move(callback_receiver)) {
    receiver_.set_disconnect_handler(
        base::BindOnce(&StreamWaiter::OnAborted, base::Unretained(this)));
  }

  StreamWaiter(const StreamWaiter&) = delete;
  StreamWaiter& operator=(const StreamWaiter&) = delete;

  // Implements mojom::ServiceWorkerStreamCallback.
  void OnCompleted() override {
    // Destroys |this|.
    owner_->CommitCompleted(net::OK, "Stream has completed.");
  }
  void OnAborted() override {
    // Destroys |this|.
    owner_->CommitCompleted(net::ERR_ABORTED, "Stream has aborted.");
  }

 private:
  raw_ptr<ServiceWorkerMainResourceLoader> owner_;
  mojo::Receiver<blink::mojom::ServiceWorkerStreamCallback> receiver_;
};

ServiceWorkerMainResourceLoader::ServiceWorkerMainResourceLoader(
    NavigationLoaderInterceptor::FallbackCallback fallback_callback,
    std::string fetch_event_client_id,
    base::WeakPtr<ServiceWorkerClient> service_worker_client,
    base::TimeTicks find_registration_start_time)
    : fallback_callback_(std::move(fallback_callback)),
      service_worker_client_(std::move(service_worker_client)),
      is_browser_startup_completed_(
          GetContentClient()->browser()->IsBrowserStartupComplete()),
      frame_tree_node_type_(
          service_worker_client_->GetFrameTreeNodeTypeStringBeforeCommit()),
      find_registration_start_time_(std::move(find_registration_start_time)),
      fetch_event_client_id_(std::move(fetch_event_client_id)) {
  TRACE_EVENT(
      "ServiceWorker",
      "ServiceWorkerMainResourceLoader::ServiceWorkerMainResourceLoader",
      perfetto::Flow::FromPointer(this));

  scoped_refptr<ServiceWorkerVersion> active_worker =
      service_worker_client_->controller();
  if (active_worker) {
    auto running_status = active_worker->running_status();
    initial_service_worker_status_ = ConvertToServiceWorkerStatus(
        running_status, active_worker->IsWarmingUp(),
        active_worker->IsWarmedUp());
    response_head_->initial_service_worker_status =
        initial_service_worker_status_;
    base::WeakPtr<ServiceWorkerContextCore> core = active_worker->context();
    if (running_status == blink::EmbeddedWorkerStatus::kStopping && core) {
      base::UmaHistogramBoolean(
          "ServiceWorker.LoadTiming.MainFrame.MainResource."
          "ServiceWorkerIsStopped.WaitingForWarmUp",
          core->IsWaitingForWarmUp(active_worker->key()));
    }
  }

  response_head_->load_timing.request_start = base::TimeTicks::Now();
  response_head_->load_timing.request_start_time = base::Time::Now();
}

ServiceWorkerMainResourceLoader::~ServiceWorkerMainResourceLoader() {
  TRACE_EVENT(
      "ServiceWorker",
      "ServiceWorkerMainResourceLoader::~ServiceWorkerMainResourceLoader",
      perfetto::TerminatingFlow::FromPointer(this));
}

void ServiceWorkerMainResourceLoader::DetachedFromRequest() {
  is_detached_ = true;
  // Clear |fallback_callback_| since it's no longer safe to invoke it because
  // the bound object has been destroyed.
  fallback_callback_.Reset();
  CheckLifecycle();
}

base::WeakPtr<ServiceWorkerMainResourceLoader>
ServiceWorkerMainResourceLoader::AsWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

void ServiceWorkerMainResourceLoader::StartRequest(
    mojo::PendingReceiver<network::mojom::URLLoader> loader,
    int32_t request_id,
    uint32_t options,
    const network::ResourceRequest& request,
    mojo::PendingRemote<network::mojom::URLLoaderClient> client,
    const net::MutableNetworkTrafficAnnotationTag& traffic_annotation) {
  TRACE_EVENT("ServiceWorker", "ServiceWorkerMainResourceLoader::StartRequest",
              perfetto::Flow::FromPointer(this), "url", request.url.spec());
  // Downloads ("Save link as", <a download>) arrive here with destination
  // kEmpty per the Fetch spec — they are main resources even though they
  // aren't frames/workers. See crbug.com/40410035.
  CHECK(blink::ServiceWorkerLoaderHelpers::IsMainRequestDestination(
            request.destination) ||
            request.destination == network::mojom::RequestDestination::kEmpty,
        base::NotFatalUntil::M159);
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  request_id_ = request_id;
  options_ = options;
  resource_request_ = request;
  traffic_annotation_ = traffic_annotation;

  if (service_worker_client_ &&
      service_worker_client_->fetch_request_window_id()) {
    resource_request_.fetch_window_id =
        std::make_optional(service_worker_client_->fetch_request_window_id());
  }

  CHECK(!receiver_.is_bound(), base::NotFatalUntil::M159);
  CHECK(!url_loader_client_.is_bound(), base::NotFatalUntil::M159);
  receiver_.Bind(std::move(loader));
  receiver_.set_disconnect_handler(
      base::BindOnce(&ServiceWorkerMainResourceLoader::OnConnectionClosed,
                     base::Unretained(this)));
  url_loader_client_.Bind(std::move(client));

  TransitionToStatus(Status::kStarted);
  CHECK_EQ(commit_responsibility(), FetchResponseFrom::kNoResponseYet);

  if (!service_worker_client_) {
    // We lost |service_worker_client_| (for the client) somehow before
    // dispatching FetchEvent.
    CommitCompleted(net::ERR_ABORTED, "No container host");
    return;
  }

  scoped_refptr<ServiceWorkerVersion> active_worker =
      service_worker_client_->controller();
  if (!active_worker) {
    CommitCompleted(net::ERR_FAILED, "No active worker");
    return;
  }

  base::WeakPtr<ServiceWorkerContextCore> core = active_worker->context();
  if (!core) {
    CommitCompleted(net::ERR_ABORTED, "No service worker context");
    return;
  }
  scoped_refptr<ServiceWorkerContextWrapper> context = core->wrapper();
  CHECK(context, base::NotFatalUntil::M159);

  if (MaybeStartSyntheticNetworkRequest(context, active_worker)) {
    return;
  }

  RaceNetworkRequestMode race_network_request_mode =
      RaceNetworkRequestMode::kDefault;
  std::optional<network::mojom::ServiceWorkerRouterSourceType> source_type;
  // Check if registered static router rules match the request.
  if (active_worker->router_evaluator()) {
    CHECK(active_worker->router_evaluator()->IsValid());
    auto running_status = active_worker->running_status();
    auto worker_status = ConvertToServiceWorkerStatus(
        running_status, active_worker->IsWarmingUp(),
        active_worker->IsWarmedUp());

    // Set router information of matched rule for DevTools.
    response_head_->service_worker_router_info =
        network::mojom::ServiceWorkerRouterInfo::New();
    auto* router_info = response_head_->service_worker_router_info.get();
    router_info->route_rule_num =
        active_worker->router_evaluator()->rules().rules.size();
    router_info->evaluation_worker_status = worker_status;

    base::ElapsedTimer router_evaluation_timer;
    response_head_->load_timing.service_worker_router_evaluation_start =
        router_evaluation_timer.start_time();
    auto eval_result = active_worker->router_evaluator()->Evaluate(
        resource_request_, running_status);
    router_info->router_evaluation_time = router_evaluation_timer.Elapsed();
    // ServiceWorkerStaticRouter_Evaluate is counted only here.
    // That is because when the static routing API is used, this code will
    // always be executed even for no fetch handler case and an empty fetch
    // handler case.  Otherwise, the static routing API won't be applied for
    // them not only here but also in the subresource load.
    active_worker->CountFeature(
        blink::mojom::WebFeature::kServiceWorkerStaticRouter_Evaluate);
    if (eval_result) {  // matched the rule.
      const auto& sources = eval_result->sources;
      source_type = sources[0].type;
      set_matched_router_source_type(*source_type);
      router_info->rule_id_matched = eval_result->id;
      router_info->matched_source_type = source_type;

      switch (*source_type) {
        case network::mojom::ServiceWorkerRouterSourceType::kNetwork: {
          response_head_->service_worker_router_info->actual_source_type =
              network::mojom::ServiceWorkerRouterSourceType::kNetwork;
          // `initial_service_worker_status_` should be set if `active_worker`
          // exists.
          CHECK(initial_service_worker_status_.has_value());
          ResponseHeadUpdateParams head_update_params;
          head_update_params.router_info =
              std::move(response_head_->service_worker_router_info);
          head_update_params.load_timing_info = response_head_->load_timing;
          head_update_params.initial_service_worker_status =
              initial_service_worker_status_.value();
          head_update_params.is_synthetic_response_dry_run_mode =
              is_synthetic_response_used_;
          Fallback(std::move(head_update_params));

          // If the kServiceWorkerStaticRouterStartServiceWorker feature is
          // enabled, it starts the ServiceWorker manually since we don't
          // instantiate ServiceWorkerFetchDispatcher, which involves the
          // ServiceWorker startup.
          // This is done asynchronously because this is for subresources and
          // not on the critical path for main resource loading.
          if (base::FeatureList::IsEnabled(
                  features::kServiceWorkerStaticRouterStartServiceWorker)) {
            base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
                FROM_HERE,
                base::BindOnce(
                    [](scoped_refptr<ServiceWorkerVersion> active_worker) {
                      if (active_worker->running_status() !=
                          blink::EmbeddedWorkerStatus::kRunning) {
                        active_worker->StartWorker(
                            ServiceWorkerMetrics::EventType::STATIC_ROUTER,
                            base::DoNothing());
                      }
                    },
                    active_worker));
          }
          return;
        }
        case network::mojom::ServiceWorkerRouterSourceType::
            kRaceNetworkAndFetchEvent:
          race_network_request_mode = RaceNetworkRequestMode::kForced;
          break;
        case network::mojom::ServiceWorkerRouterSourceType::kFetchEvent:
          race_network_request_mode = RaceNetworkRequestMode::kSkipped;
          break;
        case network::mojom::ServiceWorkerRouterSourceType::kCache:
          CreateAndRunCacheMatcher(sources[0].cache_source->cache_name,
                                   active_worker);
          return;
        case network::mojom::ServiceWorkerRouterSourceType::
            kRaceNetworkAndCache: {
          race_network_request_mode = RaceNetworkRequestMode::kForced;
          CreateAndRunCacheMatcher(
              sources[0].race_network_and_cache_source->cache_source.cache_name,
              active_worker);
          break;
        }
      }
    }
  }

  if (!source_type.has_value() ||
      *source_type !=
          network::mojom::ServiceWorkerRouterSourceType::kRaceNetworkAndCache) {
    // Dispatch the fetch event.
    fetch_dispatcher_ = std::make_unique<ServiceWorkerFetchDispatcher>(
        blink::mojom::FetchAPIRequest::From(resource_request_),
        resource_request_.destination, /*client_id=*/fetch_event_client_id_,
        /*resulting_client_id=*/
        service_worker_client_->client_uuid_for_resulting_client_id(),
        active_worker,
        base::BindOnce(&ServiceWorkerMainResourceLoader::DidPrepareFetchEvent,
                       weak_factory_.GetWeakPtr(), active_worker,
                       active_worker->running_status()),
        base::BindOnce(&ServiceWorkerMainResourceLoader::DidDispatchFetchEvent,
                       weak_factory_.GetWeakPtr()));
  }

  if (service_worker_client_->IsContainerForWindowClient()) {
    MaybeDispatchPreload(race_network_request_mode, context, active_worker);
  }

  if (race_network_request_mode == RaceNetworkRequestMode::kForced) {
    CHECK(source_type.has_value());
    switch (*source_type) {
      case network::mojom::ServiceWorkerRouterSourceType::kNetwork:
      case network::mojom::ServiceWorkerRouterSourceType::kCache:
      case network::mojom::ServiceWorkerRouterSourceType::kFetchEvent:
        NOTREACHED();
      case network::mojom::ServiceWorkerRouterSourceType::
          kRaceNetworkAndFetchEvent:
        break;
      case network::mojom::ServiceWorkerRouterSourceType::kRaceNetworkAndCache:
        return;
    }
  }
  // Record worker start time here as |fetch_dispatcher_| will start a service
  // worker if there is no running service worker.
  response_head_->load_timing.service_worker_start_time =
      base::TimeTicks::Now();
  fetch_dispatcher_->Run();
}

void ServiceWorkerMainResourceLoader::MaybeDispatchPreload(
    RaceNetworkRequestMode race_network_request_mode,
    scoped_refptr<ServiceWorkerContextWrapper> context_wrapper,
    scoped_refptr<ServiceWorkerVersion> version) {
  CHECK(service_worker_client_);
  switch (race_network_request_mode) {
    case RaceNetworkRequestMode::kForced:
      if (StartRaceNetworkRequest(
              context_wrapper, version,
              base::BindOnce(&ServiceWorkerMainResourceLoader::CheckLifecycle,
                             weak_factory_.GetWeakPtr()))) {
        SetDispatchedPreloadType(DispatchedPreloadType::kRaceNetworkRequest);
      }
      break;
    case RaceNetworkRequestMode::kDefault:
      // Prioritize NavigationPreload than AutoPreload.
      // https://github.com/explainers-by-googlers/service-worker-auto-preload#how-is-it-different-from-the-navigation-preload-api
      if (MaybeStartNavigationPreload(context_wrapper)) {
        return;
      }
      {
        bool auto_preload_dispatched =
            MaybeStartAutoPreload(context_wrapper, version);
        base::UmaHistogramBoolean("ServiceWorker.AutoPreload.Dispatched",
                                  auto_preload_dispatched);
        if (resource_request_.is_outermost_main_frame) {
          base::UmaHistogramBoolean(
              "ServiceWorker.AutoPreload.MainFrame.Dispatched",
              auto_preload_dispatched);
        }
        if (auto_preload_dispatched) {
          return;
        }
      }
      break;
    case RaceNetworkRequestMode::kSkipped:
      MaybeStartNavigationPreload(context_wrapper);
      break;
  }
}

bool ServiceWorkerMainResourceLoader::MaybeStartAutoPreload(
    scoped_refptr<ServiceWorkerContextWrapper> context,
    scoped_refptr<ServiceWorkerVersion> version) {
  // AutoPreload is triggered only if the scheme is HTTP or HTTPS.
  // Bail out early without recording UMA for other schemes (e.g.
  // chrome-extension://) to avoid polluting the metrics.
  if (!resource_request_.url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }

  if (!base::FeatureList::IsEnabled(features::kServiceWorkerAutoPreload)) {
    RecordAutoPreloadDispatchResult(
        ServiceWorkerAutoPreloadDispatchResult::kFeatureDisabled,
        resource_request_.is_outermost_main_frame);
    return false;
  }

  if (!GetContentClient()->browser()->IsServiceWorkerAutoPreloadAllowed(
          context->browser_context())) {
    RecordAutoPreloadDispatchResult(
        ServiceWorkerAutoPreloadDispatchResult::kNotAllowedByBrowser,
        resource_request_.is_outermost_main_frame);
    return false;
  }

  // AutoPreload is triggered only in a main frame.
  if (!resource_request_.is_outermost_main_frame) {
    RecordAutoPreloadDispatchResult(
        ServiceWorkerAutoPreloadDispatchResult::kNotOutermostMainFrame,
        /*is_outermost_main_frame=*/false);
    return false;
  }

  // We should not start AutoPreload for requests initiated by <webview>.
  // <webview> initiated requests have a dedicated storage partition.
  if (base::FeatureList::IsEnabled(
          features::kOptimizeWebRequestProxyForServiceWorkerAutoPreload) &&
      context->storage_partition()->IsGuest()) {
    RecordAutoPreloadDispatchResult(
        ServiceWorkerAutoPreloadDispatchResult::kGuestStoragePartition,
        /*is_outermost_main_frame=*/true);
    return false;
  }

  // If WebRequest API is used in this browser context, do not start AutoPreload
  // because the auto preload request may not be actually consumed and canceled.
  // WebRequest API itercepts it as a failed request, and calls
  // `OnErrorOccurred()`, while that is not actually an error.
  if (GetContentClient()->browser()->HasWebRequestAPIProxy(
          context->browser_context())) {
    RecordAutoPreloadDispatchResult(
        ServiceWorkerAutoPreloadDispatchResult::kWebRequestAPIProxy,
        /*is_outermost_main_frame=*/true);
    return false;
  }

  if (version->running_status() == blink::EmbeddedWorkerStatus::kRunning) {
    return false;
  }

  bool result = StartRaceNetworkRequest(context, version, base::DoNothing());
  if (result) {
    version->CountFeature(blink::mojom::WebFeature::kServiceWorkerAutoPreload);
    SetDispatchedPreloadType(DispatchedPreloadType::kAutoPreload);
    // When the AutoPreload is triggered, set the commit responsibility
    // because the response is always committed by the fetch handler
    // regardless of the race result, except for the case when the fetch
    // handler result is fallback. The fallback case is handled after
    // receiving the fetch handler result.
    SetCommitResponsibility(FetchResponseFrom::kServiceWorker);
    RecordAutoPreloadDispatchResult(
        ServiceWorkerAutoPreloadDispatchResult::kDispatched,
        /*is_outermost_main_frame=*/true);
  } else {
    RecordAutoPreloadDispatchResult(
        ServiceWorkerAutoPreloadDispatchResult::kStartFailed,
        /*is_outermost_main_frame=*/true);
  }

  return result;
}

bool ServiceWorkerMainResourceLoader::StartRaceNetworkRequest(
    scoped_refptr<ServiceWorkerContextWrapper> context,
    scoped_refptr<ServiceWorkerVersion> version,
    base::OnceCallback<void()> clone_completed_for_fetch_handler_callback) {
  // Set fetch_handler_bypass_option to tell the renderer that
  // RaceNetworkRequest is enabled.
  service_worker_client_->set_fetch_handler_bypass_option(
      blink::mojom::ServiceWorkerFetchHandlerBypassOption::kRaceNetworkRequest);

  // RaceNetworkRequest only supports GET method.
  if (resource_request_.method != net::HttpRequestHeaders::kGetMethod) {
    return false;
  }

  // RaceNetworkRequest is triggered only if the scheme is HTTP or HTTPS.
  // crbug.com/1477990
  if (!resource_request_.url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }

  if (!service_worker_client_) {
    return false;
  }
  // Create URLLoader related assets to handle the request triggered by
  // RaceNetworkRequset.
  mojo::PendingRemote<network::mojom::URLLoaderClient> forwarding_client;
  // A race network request is initiated by the browser to race against the
  // service worker's fetch handler. Just like a standard frame navigation, it
  // does not carry a factory-level network restrictions ID, as it is subjected
  // to Connection Allowlists via NavigationRequest instead.
  forwarded_race_network_request_url_loader_factory_.emplace(
      forwarding_client.InitWithNewPipeAndPassReceiver(),
      service_worker_client_->CreateNetworkURLLoaderFactory(
          ServiceWorkerClient::CreateNetworkURLLoaderFactoryType::
              kRaceNetworkRequest,
          context->storage_partition(), resource_request_,
          network::GetNoOpNetworkRestrictionsId()),
      /*is_main_resource=*/true);
  CHECK(!race_network_request_url_loader_client_);
  race_network_request_url_loader_client_.emplace(
      resource_request_.url, AsWeakPtr(), std::move(forwarding_client),
      std::move(clone_completed_for_fetch_handler_callback));

  // If the initial state is not kWaitForBody, that means creating data pipes
  // failed. Do not start RaceNetworkRequest this case.
  switch (race_network_request_url_loader_client_->state()) {
    case ServiceWorkerRaceNetworkRequestURLLoaderClient::State::kWaitForBody:
      break;
    default:
      return false;
  }

  mojo::PendingRemote<network::mojom::URLLoaderFactory> remote_factory;
  forwarded_race_network_request_url_loader_factory_->Clone(
      remote_factory.InitWithNewPipeAndPassReceiver());
  if (fetch_dispatcher_) {
    fetch_dispatcher_->set_race_network_request_token(
        base::UnguessableToken::Create());
    fetch_dispatcher_->set_race_network_request_loader_factory(
        std::move(remote_factory));
  }

  mojo::PendingRemote<network::mojom::URLLoaderClient> client_to_pass;
  race_network_request_url_loader_client_->Bind(&client_to_pass);
  CHECK(!race_network_request_url_loader_factory_);
  // This is also for the race network request, so we pass
  // network::GetNoOpNetworkRestrictionsId().
  race_network_request_url_loader_factory_ =
      service_worker_client_->CreateNetworkURLLoaderFactory(
          ServiceWorkerClient::CreateNetworkURLLoaderFactoryType::
              kRaceNetworkRequest,
          context->storage_partition(), resource_request_,
          network::GetNoOpNetworkRestrictionsId());

  // Perform fetch
  CHECK_EQ(commit_responsibility(), FetchResponseFrom::kNoResponseYet);
  race_network_request_url_loader_factory_->CreateLoaderAndStart(
      forwarded_race_network_request_url_loader_factory_
          ->InitURLLoaderNewPipeAndPassReceiver(),
      GlobalRequestID::MakeBrowserInitiated().request_id,
      // Since RaceNetworkRequest may not involve the fetch handler for the
      // navigation, requests SSLInfo here to be attached with the response.
      // This is required to show the HTTPS padlock by the browser.
      NavigationURLLoader::GetURLLoaderOptions(
          resource_request_.is_outermost_main_frame),
      resource_request_, std::move(client_to_pass),
      net::MutableNetworkTrafficAnnotationTag(
          ServiceWorkerRaceNetworkRequestURLLoaderClient::
              NetworkTrafficAnnotationTag()));

  return true;
}

bool ServiceWorkerMainResourceLoader::MaybeStartNavigationPreload(
    scoped_refptr<ServiceWorkerContextWrapper> context_wrapper) {
  if (fetch_dispatcher_ &&
      fetch_dispatcher_->MaybeStartNavigationPreload(
          resource_request_, context_wrapper, service_worker_client_)) {
    SetDispatchedPreloadType(DispatchedPreloadType::kNavigationPreload);
    return true;
  }

  return false;
}

void ServiceWorkerMainResourceLoader::CommitResponseBody(
    const network::mojom::URLResponseHeadPtr& response_head,
    mojo::ScopedDataPipeConsumerHandle response_body,
    std::optional<mojo_base::BigBuffer> cached_metadata) {
  TransitionToStatus(Status::kSentBody);

  // When a `response_head` is not `response_head_`, set the
  // `service_worker_router_info` and relevant fields in `load_timing` manually
  // to pass the correct routing information. Currently, this is only applicable
  // to when `race-network-and-fetch` is specified, and when this method is
  // called from `ServiceWorkerRaceNetworkRequestURLLoaderClient`.
  if (response_head_.get() != response_head.get()) {
    if (response_head_->service_worker_router_info) {
      response_head->service_worker_router_info =
          std::move(response_head_->service_worker_router_info);
    }

    if (!response_head_->load_timing.service_worker_router_evaluation_start
             .is_null()) {
      response_head->load_timing.service_worker_router_evaluation_start =
          response_head_->load_timing.service_worker_router_evaluation_start;
    }
    response_head->initial_service_worker_status =
        initial_service_worker_status_;

    // Update receive_headers_start and receive_headers_end to record
    // histograms.
    if (response_head_->load_timing.receive_headers_start.is_null()) {
      CHECK(!response_head->load_timing.receive_headers_start.is_null());
      response_head_->load_timing.receive_headers_start =
          response_head->load_timing.receive_headers_start;
      response_head_->load_timing.receive_headers_end =
          response_head->load_timing.receive_headers_end;
    }
  }

  auto head = response_head.Clone();
  if (response_head_.get() == response_head.get() &&
      cache_storage_side_data_writer_) {
    auto side_data_writer = std::move(cache_storage_side_data_writer_);
    if (CanForwardCacheStorageSideDataWriter()) {
      head->cache_storage_side_data_writer = std::move(side_data_writer);
    }
  }

  url_loader_client_->OnReceiveResponse(
      std::move(head), std::move(response_body), std::move(cached_metadata));
}

void ServiceWorkerMainResourceLoader::CommitEmptyResponseAndComplete() {
  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  if (CreateDataPipe(nullptr, producer_handle, consumer_handle) !=
      MOJO_RESULT_OK) {
    CommitCompleted(net::ERR_INSUFFICIENT_RESOURCES,
                    "Can't create empty data pipe");
    return;
  }

  producer_handle.reset();  // The data pipe is empty.
  CommitResponseBody(response_head_, std::move(consumer_handle), std::nullopt);
  CommitCompleted(net::OK, "No body exists.");
}

void ServiceWorkerMainResourceLoader::CommitCompleted(
    int error_code,
    const char* reason,
    std::optional<network::mojom::BlockedByResponseReason>
        blocked_by_response_reason) {
  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerMainResourceLoader::CommitCompleted",
              perfetto::Flow::FromPointer(this), "error_code",
              net::ErrorToString(error_code), "reason", TRACE_STR_COPY(reason));

  CHECK(url_loader_client_.is_bound(), base::NotFatalUntil::M159);
  TransitionToStatus(Status::kCompleted);
  if (error_code == net::OK) {
    switch (commit_responsibility()) {
      case FetchResponseFrom::kNoResponseYet:
      case FetchResponseFrom::kSubresourceLoaderIsHandlingRedirect:
      case FetchResponseFrom::kAutoPreloadHandlingFallback:
        NOTREACHED();
      case FetchResponseFrom::kServiceWorker:
        RecordTimingMetricsForFetchHandlerHandledCase();
        break;
      case FetchResponseFrom::kWithoutServiceWorker:
        if (dispatched_preload_type() ==
            DispatchedPreloadType::kRaceNetworkRequest) {
          RecordTimingMetricsForRaceNetworkRequestCase();
        }
        break;
    }
  }

  // |stream_waiter_| calls this when done.
  stream_waiter_.reset();

  network::URLLoaderCompletionStatus status(error_code);
  status.blocked_by_response_reason = blocked_by_response_reason;
  url_loader_client_->OnComplete(status);
}

void ServiceWorkerMainResourceLoader::DidPrepareFetchEvent(
    scoped_refptr<ServiceWorkerVersion> version,
    blink::EmbeddedWorkerStatus initial_worker_status) {
  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerMainResourceLoader::DidPrepareFetchEvent",
              perfetto::Flow::FromPointer(this), "initial_worker_status",
              EmbeddedWorkerInstance::StatusToString(initial_worker_status));

  devtools_attached_ = version->embedded_worker()->devtools_attached();
}

void ServiceWorkerMainResourceLoader::DidDispatchFetchEvent(
    blink::ServiceWorkerStatusCode status,
    ServiceWorkerFetchDispatcher::FetchEventResult fetch_result,
    blink::mojom::FetchAPIResponsePtr response,
    blink::mojom::ServiceWorkerStreamHandlePtr body_as_stream,
    blink::mojom::ServiceWorkerFetchEventTimingPtr timing,
    blink::mojom::ServiceWorkerFetchHandlerErrorsPtr errors,
    scoped_refptr<ServiceWorkerVersion> version) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerMainResourceLoader::DidDispatchFetchEvent",
              perfetto::Flow::FromPointer(this), "status",
              blink::ServiceWorkerStatusToString(status), "result",
              ComposeFetchEventResultString(fetch_result, *response));

  // When kRaceNetworkRequest preload is triggered, it's possible that the
  // response is already committed without waiting for the fetch event result.
  // Invalidate and destruct if the class already detached from the request.
  did_dispatch_event_ = true;
  if (is_detached_ && status_ == Status::kCompleted) {
    CheckLifecycle();
    return;
  }

  MaybeRecordFetchHandlerErrorUkm(errors);

  bool is_fallback =
      fetch_result ==
      ServiceWorkerFetchDispatcher::FetchEventResult::kShouldFallback;

  // When AutoPreload is dispatched, set the fetch handler end time and record
  // loading metrics.
  if (dispatched_preload_type() == DispatchedPreloadType::kAutoPreload) {
    race_network_request_url_loader_client_
        ->MaybeRecordResponseReceivedToFetchHandlerEndTiming(
            base::TimeTicks::Now(), /*is_fallback=*/is_fallback);
  }

  // To determine the actual source type  when static routing API is used,
  // we first set the `actual_source_type` to `kNetwork`, since it is where
  // we fallback, or when we face an error. We will switch back the
  // `actual_source_type` when we are confident that the source will be on that
  // route.
  if (response_head_->service_worker_router_info &&
      response_head_->service_worker_router_info->matched_source_type) {
    response_head_->service_worker_router_info->actual_source_type =
        network::mojom::ServiceWorkerRouterSourceType::kNetwork;
  }

  bool is_race_network_request_aborted = false;
  if (race_network_request_url_loader_client_) {
    switch (race_network_request_url_loader_client_->state()) {
      case ServiceWorkerRaceNetworkRequestURLLoaderClient::State::kAborted:
        is_race_network_request_aborted = true;
        break;
      default:
        break;
    }
  }

  // Transition the state if the fetch result is fallback. This is a special
  // treatment for the case when RaceNetworkRequest and AutoPreload successfully
  // dispatched the network request.
  if (is_fallback && !is_race_network_request_aborted) {
    switch (commit_responsibility()) {
      case FetchResponseFrom::kNoResponseYet:
        // If the RaceNetworkRequest or AutoPreload is triggered but the
        // response is not handled yet, ask RaceNetworkRequestURLLoaderClient to
        // handle the response regardless of the response status not to dispatch
        // additional network request for fallback.
        switch (dispatched_preload_type()) {
          case DispatchedPreloadType::kRaceNetworkRequest:
          case DispatchedPreloadType::kAutoPreload:
            SetCommitResponsibility(FetchResponseFrom::kWithoutServiceWorker);
            break;
          default:
            break;
        }
        break;
      case FetchResponseFrom::kServiceWorker:
        switch (dispatched_preload_type()) {
          case DispatchedPreloadType::kAutoPreload:
            // If the AutoPreload is triggered and the response is already
            // received, but the fetch result is fallback, set the intermediate
            // state to let RaceNetworkRequestURLLoaderClient to commit the
            // response.
            SetCommitResponsibility(
                FetchResponseFrom::kAutoPreloadHandlingFallback);
            break;
          default:
            break;
        }
        break;
      case FetchResponseFrom::kWithoutServiceWorker:
        break;
      case FetchResponseFrom::kSubresourceLoaderIsHandlingRedirect:
      case FetchResponseFrom::kAutoPreloadHandlingFallback:
        NOTREACHED();
    }
  }

  switch (commit_responsibility()) {
    case FetchResponseFrom::kNoResponseYet:
      SetCommitResponsibility(FetchResponseFrom::kServiceWorker);
      break;
    case FetchResponseFrom::kServiceWorker:
      break;
    case FetchResponseFrom::kWithoutServiceWorker:
      // If the response of RaceNetworkRequest is already handled, discard the
      // fetch handler result but consume data pipes here not to make data for
      // the fetch handler being stuck.
      if (!body_as_stream.is_null() && body_as_stream->stream.is_valid() &&
          race_network_request_url_loader_client_) {
        race_network_request_url_loader_client_->DrainData(
            std::move(body_as_stream->stream));
      }
      return;
    case FetchResponseFrom::kAutoPreloadHandlingFallback:
      // |kAutoPreloadHandlingFallback| is the intermediate state to transfer
      // the commit responsibility from the fetch handler to the network
      // request (kServiceWorker). If the fetch handler result is fallback,
      // manually set the network request (kWithoutServiceWorker).
      SetCommitResponsibility(FetchResponseFrom::kWithoutServiceWorker);
      // If the network request is faster than the fetch handler, the response
      // from the network is processed but not committed. We have to explicitly
      // commit and complete the response. Otherwise
      // |ServiceWorkerRaceNetworkRequestURLLoaderClient::CommitResponse()| will
      // be called.
      race_network_request_url_loader_client_
          ->CommitAndCompleteResponseIfDataTransferFinished();
      return;
    case FetchResponseFrom::kSubresourceLoaderIsHandlingRedirect:
      NOTREACHED();
  }

  // Cancel the in-flight request processing for the fallback.
  if (commit_responsibility() == FetchResponseFrom::kServiceWorker &&
      race_network_request_url_loader_client_) {
    race_network_request_url_loader_client_->CancelWriteData(
        commit_responsibility());
  }
  RecordFetchResponseFrom();

  CHECK_EQ(status_, Status::kStarted, base::NotFatalUntil::M159);

  ServiceWorkerMetrics::RecordFetchEventStatus(true /* is_main_resource */,
                                               status);
  if (!service_worker_client_) {
    // The navigation or shared worker startup is cancelled. Just abort.
    CommitCompleted(net::ERR_ABORTED, "No container host");
    return;
  }

  fetch_event_timing_ = std::move(timing);

  if (status != blink::ServiceWorkerStatusCode::kOk) {
    // Dispatching the event to the service worker failed. Do a last resort
    // attempt to load the page via network as if there was no service worker.
    // It'd be more correct and simpler to remove this path and show an error
    // page, but the risk is that the user will be stuck if there's a persistent
    // failure.
    // The `SubresourceLoaderParams` previously returned by `loader_callback`
    // will be reset by `NavigationURLLoaderImpl` by detecting the controller
    // lost.
    service_worker_client_->NotifyControllerLost();
    Fallback(ResponseHeadUpdateParams());
    return;
  }

  if (IsMatchedRouterSourceType(
          network::mojom::ServiceWorkerRouterSourceType::kCache) ||
      IsMatchedRouterSourceType(network::mojom::ServiceWorkerRouterSourceType::
                                    kRaceNetworkAndCache)) {
    CHECK(cache_matcher_);
    CHECK(response_head_->service_worker_router_info);
    response_head_->load_timing.service_worker_cache_lookup_start =
        cache_matcher_->cache_lookup_start();
    response_head_->service_worker_router_info->cache_lookup_time =
        cache_matcher_->cache_lookup_duration();

    // Block invalid responses from the static router.
    network::CrossOriginEmbedderPolicy cross_origin_embedder_policy;
    network::mojom::CrossOriginEmbedderPolicyReporter*
        cross_origin_embedder_policy_reporter = nullptr;
    network::DocumentIsolationPolicy document_isolation_policy;
    network::mojom::DocumentIsolationPolicyReporter*
        document_isolation_policy_reporter = nullptr;
    // For main resource navigations, container_host() is not yet created
    // prior to response commit. Policy container policies will default to
    // empty, but IsValidStaticRouterResponse will still validate the response
    // type (e.g. rejecting opaque responses for navigation mode).
    if (service_worker_client_ && service_worker_client_->container_host()) {
      ServiceWorkerContainerHostForClient* container_host =
          service_worker_client_->container_host();
      cross_origin_embedder_policy = container_host->policy_container_policies()
                                         .cross_origin_embedder_policy;
      cross_origin_embedder_policy_reporter =
          container_host->cross_origin_embedder_policy_reporter().get();
      document_isolation_policy =
          container_host->policy_container_policies().document_isolation_policy;
      document_isolation_policy_reporter =
          container_host->document_isolation_policy_reporter().get();
    }
    if (!IsValidStaticRouterResponse(
            resource_request_, response, cross_origin_embedder_policy,
            cross_origin_embedder_policy_reporter, document_isolation_policy,
            document_isolation_policy_reporter) &&
        base::FeatureList::IsEnabled(
            features::kServiceWorkerStaticRouterOpaqueCheck)) {
      CommitCompleted(net::ERR_FAILED, "Invalid response from static router");
      return;
    }
  }

  // Record the timing of when the fetch event is dispatched on the worker
  // thread, when the fetch start for service worker should exist.
  // This means that the static routing API is not used, or the API is used
  // with `fetch-event` or `race`. This is used for
  // PerformanceResourceTiming#fetchStart and
  // PerformanceResourceTiming#requestStart.
  if (ShouldRecordServiceWorkerFetchStart() || is_synthetic_response_used_) {
    response_head_->load_timing.service_worker_ready_time =
        fetch_event_timing_->dispatch_event_time;
    // Exposed as PerformanceResourceTiming#requestStart.
    response_head_->load_timing.send_start =
        fetch_event_timing_->dispatch_event_time;
    // Recorded for the DevTools.
    response_head_->load_timing.send_end =
        fetch_event_timing_->dispatch_event_time;
  }

  // Records the metrics only if the code has been executed successfully in
  // the service workers because we aim to see the fallback ratio and timing.
  RecordFetchEventHandlerMetrics(fetch_result);

  if (is_fallback) {
    TransitionToStatus(Status::kCompleted);
    RecordTimingMetricsForNetworkFallbackCase();

    CHECK(initial_service_worker_status_.has_value());
    ResponseHeadUpdateParams head_update_params;
    head_update_params.load_timing_info = response_head_->load_timing;
    head_update_params.router_info =
        std::move(response_head_->service_worker_router_info);
    head_update_params.initial_service_worker_status =
        initial_service_worker_status_.value();
    Fallback(std::move(head_update_params));
    return;
  }

  CHECK_EQ(fetch_result,
           ServiceWorkerFetchDispatcher::FetchEventResult::kGotResponse,
           base::NotFatalUntil::M159);

  // A response with status code 0 is Blink telling us to respond with
  // network error.
  if (response->status_code == 0) {
    // TODO(falken): Use more specific errors. Or just add ERR_SERVICE_WORKER?
    CommitCompleted(net::ERR_FAILED, "Zero response status");
    return;
  }

  // Determine the actual route type of static routing API when it is used.
  // If `race-network-and-fetch` was specified, we are setting `kFetchEvent`
  // since executing this code means that the fetch event won.
  // If `race-network-and-cache` was specified, set `kCache`as the
  // `actual_source_type`, since the cache won the race. For other
  // cases (`kCache`, `kFetchEvent`), the `matched_source_type` will be the
  // `actual_source_type`.
  if (auto* route_info = response_head_->service_worker_router_info.get()) {
    if (route_info->matched_source_type &&
        *route_info->matched_source_type ==
            network::mojom::ServiceWorkerRouterSourceType::
                kRaceNetworkAndFetchEvent) {
      route_info->actual_source_type =
          network::mojom::ServiceWorkerRouterSourceType::kFetchEvent;
    } else if (route_info->matched_source_type &&
               *route_info->matched_source_type ==
                   network::mojom::ServiceWorkerRouterSourceType::
                       kRaceNetworkAndCache) {
      route_info->actual_source_type =
          network::mojom::ServiceWorkerRouterSourceType::kCache;
    } else {
      route_info->actual_source_type = route_info->matched_source_type;
    }
  }

  StartResponse(std::move(response), std::move(version),
                std::move(body_as_stream));
}

void ServiceWorkerMainResourceLoader::DidDispatchFetchEventForSyntheticResponse(
    blink::ServiceWorkerStatusCode status,
    ServiceWorkerFetchDispatcher::FetchEventResult fetch_result,
    blink::mojom::FetchAPIResponsePtr response,
    blink::mojom::ServiceWorkerStreamHandlePtr body_as_stream,
    blink::mojom::ServiceWorkerFetchEventTimingPtr timing,
    blink::mojom::ServiceWorkerFetchHandlerErrorsPtr errors,
    scoped_refptr<ServiceWorkerVersion> version) {
  // When it's ready, the header which the service worker locally storead is
  // passed to the client. To let this information to the renderer, set
  // `from_synthetic_response` to `response_head_`.
  response_head_->from_synthetic_response = true;
  DidDispatchFetchEvent(status, fetch_result, std::move(response),
                        std::move(body_as_stream), std::move(timing),
                        std::move(errors), std::move(version));
}

void ServiceWorkerMainResourceLoader::Fallback(
    ResponseHeadUpdateParams response_header_params) {
  CHECK(url_loader_client_.is_bound());
  CHECK(receiver_.is_bound());
  if (status_ != Status::kCompleted) {
    TransitionToStatus(Status::kCompleted);
  }
  mojo::PendingRemote<network::mojom::URLLoaderClient> client =
      url_loader_client_.Unbind();
  mojo::PendingReceiver<network::mojom::URLLoader> receiver =
      receiver_.Unbind();

  if (fallback_callback_) {
    // Running the fallback callback may synchronously destroy the owner of
    // `this`, which in turn calls `DetachedFromRequest()`. Since `receiver_`
    // is no longer bound at this point, that triggers `delete this`.
    base::WeakPtr<ServiceWorkerMainResourceLoader> weak_this = AsWeakPtr();
    network::mojom::URLLoaderFactory* factory =
        std::move(fallback_callback_).Run(std::move(response_header_params));
    if (!weak_this) {
      return;
    }
    if (factory) {
      // Fallback to the default factory, and pass the original parameters/mojo
      // pipes of the initial request received in `StartRequest()`.
      factory->CreateLoaderAndStart(std::move(receiver), request_id_, options_,
                                    resource_request_, std::move(client),
                                    traffic_annotation_);
      return;
    }
  }

  // The fallback factory isn't available. The pending remote/receiver are
  // destroyed here and the loading is terminated.
}

void ServiceWorkerMainResourceLoader::FallbackForSyntheticResponse(
    blink::mojom::ServiceWorkerFetchHandlerBypassOption bypass_option,
    bool is_dry_run_mode) {
  MaybeSetFetchHandlerBypassOptionForsyntheticResponse(
      service_worker_client_.get(), bypass_option);
  ResponseHeadUpdateParams head_update_params;
  head_update_params.load_timing_info = response_head_->load_timing;
  if (initial_service_worker_status_.has_value()) {
    head_update_params.initial_service_worker_status =
        initial_service_worker_status_.value();
  }
  head_update_params.is_synthetic_response_dry_run_mode = is_dry_run_mode;
  Fallback(std::move(head_update_params));
}

bool ServiceWorkerMainResourceLoader::MaybeStartSyntheticNetworkRequest(
    scoped_refptr<ServiceWorkerContextWrapper> context_wrapper,
    scoped_refptr<ServiceWorkerVersion> version) {
  // Synthetic responses apply only to synthetic registrations (`id <=
  // kSyntheticResponseServiceWorkerRegistrationId`); real registrations use
  // non-negative IDs. Bail out before embedder preload interception or
  // eligibility histograms so real service workers never have prefetches
  // hijacked, fetch handlers bypassed, or controlled responses marked with
  // `from_synthetic_response` (crbug.com/582423396).
  if (!service_worker_client_ || !resource_request_.is_outermost_main_frame ||
      !version ||
      version->registration_id() >
          blink::mojom::kSyntheticResponseServiceWorkerRegistrationId ||
      !service_worker_loader_helpers::IsEligibleForSyntheticResponse(
          context_wrapper->browser_context(),
          context_wrapper->storage_partition(), resource_request_.url)) {
    return false;
  }
  const int kReloadFlags = net::LOAD_VALIDATE_CACHE | net::LOAD_BYPASS_CACHE;
  if (resource_request_.load_flags & kReloadFlags) {
    // Synthetic response is not enabled in reloading the page.
    RecordSyntheticResponseEligibility(
        SyntheticResponseEligibility::kNotEligibleByReload);
    return false;
  }
  if (resource_request_.load_flags & net::LOAD_SKIP_CACHE_VALIDATION) {
    // Back/forward history navigations and tab restores set
    // `net::LOAD_SKIP_CACHE_VALIDATION` to prefer cached content without
    // revalidation. Synthetic response must not intercept these navigations.
    return false;
  }

  // Check if an embedder-level interceptor (like Search Prefetch) wants to
  // handle this request.
  //
  // NOTE: We must take the handler here rather than just checking if it
  // exists. Some interceptors (specifically Search Prefetch) destructively
  // remove the cached response from memory when queried. If we only checked
  // for existence and then let the request fall back to the default network
  // stack, the cache would be empty when the network stack tries to claim it.
  // Instead, we take ownership of the callback and execute it directly during
  // Fallback().
  //
  // This is a temporary workaround to fix the Search Prefetch case. After the
  // Search Prefetch migration to DSEv2, we will remove this as the unified
  // prefetch cache used by DSEv2 supports responses from service workers.
  std::optional<ContentBrowserClient::URLLoaderRequestHandler> handler =
      service_worker_client_->TakeInterceptingPreloadHandler(resource_request_);
  if (handler.has_value()) {
    RecordHasSearchPrefetchCache(true);
    RecordSyntheticResponseEligibility(
        SyntheticResponseEligibility::kNotEligibleByIntercepted);
    CHECK(url_loader_client_.is_bound());
    CHECK(receiver_.is_bound());
    // Set fetch handler bypass option here to let the renderer know that the
    // service worker should not handle any subresources.
    MaybeSetFetchHandlerBypassOptionForsyntheticResponse(
        service_worker_client_.get(),
        blink::mojom::ServiceWorkerFetchHandlerBypassOption::
            kSyntheticResponse);
    mojo::PendingRemote<network::mojom::URLLoaderClient> client_to_pass =
        url_loader_client_.Unbind();
    if (blink::features::
            kServiceWorkerSyntheticResponseCaptureInterceptedHeaders.Get() &&
        !service_worker_loader_helpers::
            IsSyntheticResponseDryRunModeEnabled()) {
      // Observe `OnReceiveResponse` on the client pipe only; `receiver_` stays
      // bound to the preload loader so the body is never buffered here.
      client_to_pass = ServiceWorkerSyntheticResponseManager::
          MaybeWrapClientToStoreResponseHeaders(version,
                                                std::move(client_to_pass));
    }
    std::move(handler.value())
        .Run(resource_request_, receiver_.Unbind(), std::move(client_to_pass));
    return true;
  }

  // SyntheticResponse synthesizes headers without `request_cookies`. Fall back
  // to the network when the navigation requires `request_cookies` (e.g. initial
  // prerender navigations for activation beacons) before recording
  // `HasSearchPrefetchCache` / `Eligibility` and before dry-run handling so
  // both histograms stay paired and dry-run control/treatment stay aligned
  // while keeping subresource bypass active.
  if (resource_request_.trusted_params &&
      resource_request_.trusted_params->include_request_cookies_with_response) {
    FallbackForSyntheticResponse(
        blink::mojom::ServiceWorkerFetchHandlerBypassOption::
            kSyntheticResponse);
    return true;
  }

  RecordHasSearchPrefetchCache(false);

  if (service_worker_loader_helpers::IsSyntheticResponseDryRunModeEnabled()) {
    if (version->GetResponseHeadForSyntheticResponse()) {
      // With dry-run mode, update `is_synthetic_response_used_` here. This will
      // update the actual response head through `ResponseHeadUpdateParams` and
      // pass the information to the renderer.
      //
      // TODO(crbug.com/456965135): This is experiment only restriction. Remove
      // this after the experiment. In the OTR mode, don't set this flag since
      // it let the renderer expects CSPs are inserted via <meta> tag, not from
      // the header. The OTR profile doesn't send the signal of synthetic
      // response feature to the server.
      if (!context_wrapper->browser_context()->IsOffTheRecord()) {
        is_synthetic_response_used_ = true;
      }
      RecordSyntheticResponseEligibility(
          SyntheticResponseEligibility::kEligible);
    } else {
      // If dry-run mode, do not dispatch a network request for the synthetic
      // response. Instead, set a fake response headers to
      // `ServiceWorkerVersion` if it doesn't exist in order to simulate the
      // next navigation is eligible for the synthetic response.
      network::mojom::URLResponseHeadPtr fake_response_head =
          network::mojom::URLResponseHead::New();
      version->SetResponseHeadForSyntheticResponse(
          std::move(fake_response_head));
      RecordSyntheticResponseEligibility(
          SyntheticResponseEligibility::kNotEligibleByNoHeaderStored);
    }
    FallbackForSyntheticResponse(
        blink::mojom::ServiceWorkerFetchHandlerBypassOption::
            kSyntheticResponseDryRunMode,
        /*is_dry_run_mode=*/is_synthetic_response_used_);
    return true;
  }

  is_synthetic_response_used_ = true;

  // Always decode on the network service side, since the renderer is not
  // involved with processing the synthetic response.
  //
  // TODO(crbug.com/352578800): When the renderer side decoding is enabled, we
  // need to plumb `client_side_content_decoding_types` in `URLResponseHead`
  // from `response_head` in `OnReceiveResponse()` to `response_head_` in
  // `ServiceWorkerMainResourceLoader`. To achieve that,
  // `ServiceWorkerSyntheticResponseManager` should be updated not to use
  // `blink::mojom::FetchAPIResponse` to handle the response, because
  // `blink::mojom::FetchAPIResponse` doesn't have a corresponding field of
  // `client_side_content_decoding_types`. The necessary field for decoding will
  // be lost under the current implementation.
  //
  // Note that `ServiceWorkerMainResourceLoader` doesn't dispatch a fetch event
  // if `ServiceWorkerSyntheticResponseManager::StartRequest()` is called. This
  // means `resource_request_` is used by
  // `ServiceWorkerSyntheticResponseManager` only, not used for sending other
  // network request purpose anymore.
  resource_request_.client_side_content_decoding_enabled = false;

  // Initiate the network request. If the request URL is eligible for the
  // SyntheticResponse feature, the request is always expected to be called.
  //
  // Here is how the response is used:
  // - In the initial navigation, there is no local response header to be
  //   returned early to the client. The response of this request will be used
  //   to store the header clone and pass through to the client.
  // - The response header is kept on memory by ServiceWorkerVersion. Subsequent
  //   navigations use it as a initial response locally and pass it to the
  //   client with an empty body.
  // - In subsequent navigations, append the response body to the response.
  synthetic_response_manager_.emplace(version);
  synthetic_response_manager_->InitiateRequest(
      service_worker_client_.get(), context_wrapper->storage_partition(),
      resource_request_,
      base::BindRepeating(&ServiceWorkerMainResourceLoader::
                              OnReceiveResponseFromSyntheticNetworkRequest,
                          weak_factory_.GetWeakPtr()),
      base::BindOnce(&ServiceWorkerMainResourceLoader::
                         OnReceiveRedirectFromSyntheticNetworkRequest,
                     weak_factory_.GetWeakPtr()),
      base::BindOnce(
          &ServiceWorkerMainResourceLoader::OnCompleteSyntheticNetworkRequest,
          weak_factory_.GetWeakPtr()));

  if (synthetic_response_manager_->MaybeStartSyntheticResponse(
          base::BindOnce(&ServiceWorkerMainResourceLoader::
                             DidDispatchFetchEventForSyntheticResponse,
                         weak_factory_.GetWeakPtr()))) {
    RecordSyntheticResponseEligibility(SyntheticResponseEligibility::kEligible);
  } else {
    // When it's not ready, the header is not stored yet. That means we don't
    // create a synthetic response locally, and wait for the response from the
    // network.
    RecordSyntheticResponseEligibility(
        SyntheticResponseEligibility::kNotEligibleByNoHeaderStored);
  }

  MaybeSetFetchHandlerBypassOptionForsyntheticResponse(
      service_worker_client_.get(),
      blink::mojom::ServiceWorkerFetchHandlerBypassOption::kSyntheticResponse);

  return true;
}

void ServiceWorkerMainResourceLoader::
    OnReceiveResponseFromSyntheticNetworkRequest(
        network::mojom::URLResponseHeadPtr response_head,
        mojo::ScopedDataPipeConsumerHandle body) {
  CHECK(synthetic_response_manager_);
  // When `kNotReady`, the response is not returned with the local response
  // yet. Return the response from the network to the client here.
  CHECK_EQ(synthetic_response_manager_->Status(),
           SyntheticResponseStatus::kNotReady);
  // TODO(crbug.com/442270046): Make a centerized method to set required fields
  // in `load_timing`.
  response_head->load_timing.request_start =
      response_head_->load_timing.request_start;
  response_head->load_timing.request_start_time =
      response_head_->load_timing.request_start_time;
  MaybeSetHeaderReceivedTiming(response_head->load_timing);
  SetCommitResponsibility(FetchResponseFrom::kWithoutServiceWorker);
  CHECK(url_loader_client_.is_bound());
  CommitResponseBody(response_head, std::move(body), std::nullopt);
}

void ServiceWorkerMainResourceLoader::
    OnReceiveRedirectFromSyntheticNetworkRequest(
        const net::RedirectInfo& redirect_info,
        network::mojom::URLResponseHeadPtr response_head) {
  CHECK(url_loader_client_.is_bound());
  url_loader_client_->OnReceiveRedirect(redirect_info,
                                        std::move(response_head));
}

void ServiceWorkerMainResourceLoader::OnCompleteSyntheticNetworkRequest(
    const network::URLLoaderCompletionStatus& status) {
  CHECK(synthetic_response_manager_);
  if (status_ == Status::kCompleted) {
    // Already completed by the stream response for the fallback.
    return;
  }
  CommitCompleted(status.error_code, "Synthetic response");
}

void ServiceWorkerMainResourceLoader::StartResponse(
    blink::mojom::FetchAPIResponsePtr response,
    scoped_refptr<ServiceWorkerVersion> version,
    blink::mojom::ServiceWorkerStreamHandlePtr body_as_stream) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);
  CHECK_EQ(status_, Status::kStarted, base::NotFatalUntil::M159);

  blink::ServiceWorkerLoaderHelpers::SaveResponseInfo(*response,
                                                      response_head_.get());
  cache_storage_side_data_writer_ =
      std::move(response->cache_storage_side_data_writer);

  response_head_->did_service_worker_navigation_preload =
      dispatched_preload_type() == DispatchedPreloadType::kNavigationPreload;
  MaybeSetHeaderReceivedTiming(response_head_->load_timing);
  response_source_ = response->response_source;
  if (ShouldRecordServiceWorkerFetchStart()) {
    response_head_->load_timing.service_worker_fetch_start =
        fetch_event_timing_->dispatch_event_time;
    response_head_->load_timing.service_worker_respond_with_settled =
        fetch_event_timing_->respond_with_settled_time;
  }

  // Synthetic and same-origin responses are same-origin to the requesting
  // client if the request initiator is same-origin with the request URL, so
  // the timing allow check passes unless the response was fetched via a
  // redirect chain that failed the TAO check. Filtered responses wrap a
  // cross-origin response for which the timing allow check must not be
  // assumed to have passed unless the response passed the TAO check and the
  // Timing-Allow-Origin check passes for the request initiator.
  if (resource_request_.request_initiator && response->timing_allow_passed &&
      ((resource_request_.request_initiator->IsSameOriginWith(
            resource_request_.url) &&
        (response_head_->response_type ==
             network::mojom::FetchResponseType::kBasic ||
         response_head_->response_type ==
             network::mojom::FetchResponseType::kDefault)) ||
       PassesTimingAllowOriginCheck(*response,
                                    *resource_request_.request_initiator))) {
    response_head_->timing_allow_passed = true;
  }

  // Make the navigated page inherit the SSLInfo from its controller service
  // worker's script. This affects the HTTPS padlock, etc, shown by the
  // browser. See https://crbug.com/392409 for details about this design.
  // TODO(horo): When we support mixed-content (HTTP) no-cors requests from a
  // ServiceWorker, we have to check the security level of the responses.
  CHECK(version->GetMainScriptResponse(), base::NotFatalUntil::M159);
  response_head_->ssl_info = version->GetMainScriptResponse()->ssl_info;

#ifndef NDEBUG
  // This check is failing against real users. If you found out why, please add
  // a regression test.
  CHECK(version->policy_container_host());
#endif
  // TODO(https://crbug.com/339200481): Find out why some ServiceWorker versions
  // have null policy container host.
  if (version->policy_container_host()) {
    response_head_->client_address_space =
        version->policy_container_host()->ip_address_space();
  }

  // Handle a redirect response. ComputeRedirectInfo returns non-null redirect
  // info if the given response is a redirect.
  std::optional<net::RedirectInfo> redirect_info =
      blink::ServiceWorkerLoaderHelpers::ComputeRedirectInfo(resource_request_,
                                                             *response_head_);
  if (redirect_info) {
    TRACE_EVENT("ServiceWorker",
                "ServiceWorkerMainResourceLoader::StartResponse",
                perfetto::Flow::FromPointer(this), "result", "redirect",
                "redirect url", redirect_info->new_url.spec());
    HandleRedirect(*redirect_info, response_head_);
    return;
  }

  // SRI verification applies to the final response, not redirect hops.
  if (std::optional<network::mojom::BlockedByResponseReason> blocked_reason =
          network::MaybeBlockResponseForSRIMessageSignature(
              resource_request_, *response_head_,
              resource_request_.expected_public_keys)) {
    CommitCompleted(net::ERR_BLOCKED_BY_RESPONSE,
                    "SRI message signature mismatch", blocked_reason);
    return;
  }

  CHECK(url_loader_client_.is_bound());

  // Handle a stream response body.
  if (!body_as_stream.is_null() && body_as_stream->stream.is_valid()) {
    TRACE_EVENT("ServiceWorker",
                "ServiceWorkerMainResourceLoader::StartResponse",
                perfetto::Flow::FromPointer(this), "result", "stream response");
    stream_waiter_ = std::make_unique<StreamWaiter>(
        this, std::move(body_as_stream->callback_receiver));
    CommitResponseBody(response_head_, std::move(body_as_stream->stream),
                       std::nullopt);
    // StreamWaiter will call CommitCompleted() when done.
    return;
  }

  // Handle a blob response body.
  if (response->blob) {
    CHECK(response->blob->blob.is_valid(), base::NotFatalUntil::M159);
    body_as_blob_.Bind(std::move(response->blob->blob));
    mojo::ScopedDataPipeConsumerHandle data_pipe;
    int error = blink::ServiceWorkerLoaderHelpers::ReadBlobResponseBody(
        &body_as_blob_, response->blob->size,
        base::BindOnce(&ServiceWorkerMainResourceLoader::OnBlobReadingComplete,
                       weak_factory_.GetWeakPtr()),
        &data_pipe);
    if (error != net::OK) {
      CommitCompleted(error, "Failed to read blob body");
      return;
    }
    TRACE_EVENT("ServiceWorker",
                "ServiceWorkerMainResourceLoader::StartResponse",
                perfetto::Flow::FromPointer(this), "result", "blob response");

    CommitResponseBody(response_head_, std::move(data_pipe), std::nullopt);
    // We continue in OnBlobReadingComplete().
    return;
  }

  TRACE_EVENT("ServiceWorker", "ServiceWorkerMainResourceLoader::StartResponse",
              perfetto::Flow::FromPointer(this), "result", "no body");

  CommitEmptyResponseAndComplete();
}

void ServiceWorkerMainResourceLoader::HandleRedirect(
    const net::RedirectInfo& redirect_info,
    const network::mojom::URLResponseHeadPtr& response_head) {
  response_head->encoded_data_length = 0;
  url_loader_client_->OnReceiveRedirect(redirect_info, response_head->Clone());
  // Our client is the navigation loader, which will start a new URLLoader for
  // the redirect rather than calling FollowRedirect(), so we're done here.
  TransitionToStatus(Status::kCompleted);
}

// URLLoader implementation----------------------------------------

void ServiceWorkerMainResourceLoader::FollowRedirect(
    network::HttpRequestHeadersUpdateParams headers_update_params,
    const std::optional<GURL>& new_url) {
  NOTIMPLEMENTED();
}

void ServiceWorkerMainResourceLoader::SetPriority(
    net::RequestPriority priority,
    int32_t intra_priority_value) {
  NOTIMPLEMENTED();
}

void ServiceWorkerMainResourceLoader::OnBlobReadingComplete(int net_error) {
  CommitCompleted(net_error, "Blob has been read.");
  body_as_blob_.reset();
}

void ServiceWorkerMainResourceLoader::SetCommitResponsibility(
    FetchResponseFrom fetch_response_from) {
  // Set the actual source type used in Static Routing API when
  // `race-network-and-fetch` or `race-network-and-cache` is used. Determine
  // this by checking the commit responsibility. If it's not the service worker,
  // the network has won. This check is conducted here since in the case of
  // `knetwork`, it does not call `DidDispatchFetchEvent`, where we set the
  // `actual_source_type` for the other sources, and the `response_head_` is
  // already passed on.
  if (response_head_ && response_head_->service_worker_router_info &&
      response_head_->service_worker_router_info->matched_source_type &&
      (*response_head_->service_worker_router_info->matched_source_type ==
           network::mojom::ServiceWorkerRouterSourceType::
               kRaceNetworkAndFetchEvent ||
       *response_head_->service_worker_router_info->matched_source_type ==
           network::mojom::ServiceWorkerRouterSourceType::
               kRaceNetworkAndCache) &&
      fetch_response_from == FetchResponseFrom::kWithoutServiceWorker) {
    response_head_->service_worker_router_info->actual_source_type =
        network::mojom::ServiceWorkerRouterSourceType::kNetwork;
  }
  ServiceWorkerResourceLoader::SetCommitResponsibility(fetch_response_from);
}

void ServiceWorkerMainResourceLoader::OnConnectionClosed() {
  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerMainResourceLoader::OnConnectionClosed",
              perfetto::Flow::FromPointer(this));
  connection_closed_ = true;
  CheckLifecycle();
}

// TODO(crbug.com/468821930): Clarify the deletion condition for SWAutoPreload
// cases and refactor this function.
bool ServiceWorkerMainResourceLoader::ShouldDelayDeletion() {
  // If `race-network-and-fetch-handler` is used, postpone the invalidation and
  // destruction until following conditions are satisfied:
  // 1) Fetch event is completed.
  // 2) The data pipe for the fetch handler is successfully consumed or aborted
  //    in `race_network_request_url_loader_client_`.
  if (dispatched_preload_type() == DispatchedPreloadType::kRaceNetworkRequest) {
    CHECK(race_network_request_url_loader_client_.has_value());
    if (!did_dispatch_event_) {
      return true;
    }
    if (!race_network_request_url_loader_client_
             ->clone_response_for_fetch_handler_completed_or_connection_closed()) {
      return true;
    }
  }
  return false;
}

void ServiceWorkerMainResourceLoader::Invalidate() {
  // Invalidate can only be called when we don't need to delay deletion.
  CHECK(!ShouldDelayDeletion());
  CHECK(receiver_.is_bound());

  // The fetch dispatcher or stream waiter may still be running. Don't let them
  // do callbacks back to this loader, since it is now done with the request.
  // TODO(falken): Try to move this to CommitCompleted(), since the same
  // justification applies there too.
  weak_factory_.InvalidateWeakPtrs();
  fetch_dispatcher_.reset();
  stream_waiter_.reset();
  receiver_.reset();

  // Respond to the request if it's not yet responded to.
  if (status_ != Status::kCompleted) {
    CommitCompleted(net::ERR_ABORTED, "Disconnected pipe before completed");
  }

  url_loader_client_.reset();
}

void ServiceWorkerMainResourceLoader::CheckLifecycle() {
  // We should not perform any invalidation or deletion while we need to delay
  // it. This happens when RaceNetworkRequest is active and we are still waiting
  // for the fetch event to dispatch or the data to finish cloning.
  if (ShouldDelayDeletion()) {
    return;
  }

  // 1. Handle Mojo connection closure.
  // If the Mojo connection to the client was closed (recorded in
  // connection_closed_), and we haven't invalidated the loader yet (receiver_
  // is still bound), perform the invalidation now.
  if (connection_closed_ && receiver_.is_bound()) {
    Invalidate();
  }

  // 2. Handle completed and detached loader for RaceNetworkRequest.
  // For RaceNetworkRequest, we actively invalidate the loader once it's
  // completed and detached, without waiting for the client to close the Mojo
  // pipe. This is because the fetch event might have finished after the
  // completion of the race network request, and we want to clean up
  // immediately.
  if (dispatched_preload_type() == DispatchedPreloadType::kRaceNetworkRequest &&
      is_detached_ && status_ == Status::kCompleted && receiver_.is_bound()) {
    Invalidate();
  }

  // 3. Perform self-deletion.
  // The loader can only be safely deleted when:
  // - It is detached from the request (is_detached_ is true), meaning the
  // browser
  //   no longer needs it.
  // - It has been invalidated (!receiver_.is_bound()), meaning the Mojo
  // connection
  //   is gone and internal resources are released.
  // - We don't need to delay deletion (checked at the beginning of this
  // function).
  if (is_detached_ && !receiver_.is_bound()) {
    // Delete `this` as it is no longer needed and all cleanup is done.
    delete this;
  }
}

network::mojom::ServiceWorkerStatus
ServiceWorkerMainResourceLoader::ConvertToServiceWorkerStatus(
    blink::EmbeddedWorkerStatus embedded_status,
    bool is_warming_up,
    bool is_warmed_up) {
  switch (embedded_status) {
    case blink::EmbeddedWorkerStatus::kRunning:
      return network::mojom::ServiceWorkerStatus::kRunning;
    case blink::EmbeddedWorkerStatus::kStarting:
      if (is_warming_up) {
        return network::mojom::ServiceWorkerStatus::kWarmingUp;
      } else if (is_warmed_up) {
        return network::mojom::ServiceWorkerStatus::kWarmedUp;
      } else {
        return network::mojom::ServiceWorkerStatus::kStarting;
      }
    case blink::EmbeddedWorkerStatus::kStopping:
      return network::mojom::ServiceWorkerStatus::kStopping;
    case blink::EmbeddedWorkerStatus::kStopped:
      return network::mojom::ServiceWorkerStatus::kStopped;
  }
}

std::string_view
ServiceWorkerMainResourceLoader::GetInitialServiceWorkerStatusString() {
  CHECK(initial_service_worker_status_);
  switch (*initial_service_worker_status_) {
    case network::mojom::ServiceWorkerStatus::kRunning:
      return "RUNNING";
    case network::mojom::ServiceWorkerStatus::kStarting:
      return "STARTING";
    case network::mojom::ServiceWorkerStatus::kStopping:
      return "STOPPING";
    case network::mojom::ServiceWorkerStatus::kStopped:
      return "STOPPED";
    case network::mojom::ServiceWorkerStatus::kWarmingUp:
      return "WARMING_UP";
    case network::mojom::ServiceWorkerStatus::kWarmedUp:
      return "WARMED_UP";
  }
}

std::string ServiceWorkerMainResourceLoader::GetFrameTreeNodeTypeString() {
  return frame_tree_node_type_;
}

void ServiceWorkerMainResourceLoader::RecordFindRegistrationTiming(
    bool is_fallback) {
  RecordFindRegistrationToCompletedTrace();
  RecordFindRegistrationToRequestStartTiming();
  if (is_fallback) {
    RecordFindRegistrationToFallbackNetworkTiming();
  } else {
    RecordFindRegistrationToCompletedTiming();
  }
}

void ServiceWorkerMainResourceLoader::
    RecordTimingMetricsForFetchHandlerHandledCase() {
  if (!IsEligibleForRecordingTimingMetrics()) {
    return;
  }
  CHECK(initial_service_worker_status_);
  RecordFindRegistrationTiming(/*is_fallback=*/false);
  RecordRequestStartToForwardServiceWorkerTiming();
  RecordForwardServiceWorkerToWorkerReadyTiming();
  RecordWorkerReadyToFetchHandlerStartTiming();
  RecordFetchHandlerStartToFetchHandlerEndTiming();
  RecordFetchHandlerEndToResponseReceivedTiming();
  RecordResponseReceivedToCompletedTiming();
  RecordRequestStartToCompletedTiming(
      response_head_->load_timing.request_start);
}

void ServiceWorkerMainResourceLoader::
    RecordTimingMetricsForNetworkFallbackCase() {
  if (!IsEligibleForRecordingTimingMetrics()) {
    return;
  }
  CHECK(initial_service_worker_status_);
  RecordFindRegistrationTiming(/*is_fallback=*/true);
  RecordRequestStartToForwardServiceWorkerTiming();
  RecordForwardServiceWorkerToWorkerReadyTiming();
  RecordWorkerReadyToFetchHandlerStartTiming();
  RecordFetchHandlerStartToFetchHandlerEndTiming();
  RecordStartToFallbackNetworkTiming();
  RecordFetchHandlerEndToFallbackNetworkTiming();
}

void ServiceWorkerMainResourceLoader::
    RecordTimingMetricsForRaceNetworkRequestCase() {
  CHECK(race_network_request_url_loader_client_, base::NotFatalUntil::M159);
  if (!IsEligibleForRecordingTimingMetrics()) {
    return;
  }
  CHECK(initial_service_worker_status_);
  RecordFindRegistrationTiming(/*is_fallback=*/false);
  RecordResponseReceivedToCompletedTiming();
  RecordRequestStartToCompletedTiming(
      race_network_request_url_loader_client_->GetLoadTimingInfo()
          .request_start);
}

bool ServiceWorkerMainResourceLoader::IsEligibleForRecordingTimingMetrics() {
  // We only record these metrics for top-level navigation.
  if (resource_request_.destination !=
      network::mojom::RequestDestination::kDocument) {
    return false;
  }

  // |fetch_event_timing_| is recorded in renderer so we can get reasonable
  // metrics only when TimeTicks are consistent across processes.
  if (!base::TimeTicks::IsHighResolution() ||
      !base::TimeTicks::IsConsistentAcrossProcesses()) {
    return false;
  }

  // Don't record metrics when DevTools is attached to reduce noise.
  if (devtools_attached_) {
    return false;
  }

  // Don't record metrics when DevTools specify force_update_on_page_load to
  // reduce noise.
  if (find_registration_start_time_.is_null()) {
    return false;
  }

  // When the synthetic response is used, do not record metrics since it neither
  // starts a service worker nor dispatches a fetch event.
  //
  // TODO(crbug.com/448235805): Revisit this to ensure if all metrics are really
  // not needed for the synthetic response.
  if (is_synthetic_response_used_) {
    return false;
  }

  if (!ShouldRecordServiceWorkerFetchStart()) {
    return false;
  }

  CHECK(!completion_time_.is_null(), base::NotFatalUntil::M159);

  return true;
}

void ServiceWorkerMainResourceLoader::RecordFindRegistrationToCompletedTrace() {
  TRACE_EVENT_BEGIN("ServiceWorker", kHistogramLoadTiming,
                    GetTracingTrack(this), find_registration_start_time_, "url",
                    resource_request_.url);
  TRACE_EVENT_END("ServiceWorker", GetTracingTrack(this), completion_time_);
}

void ServiceWorkerMainResourceLoader::
    RecordFindRegistrationToRequestStartTiming() {
  const base::TimeTicks request_start =
      response_head_->load_timing.request_start;
  TRACE_EVENT_BEGIN("ServiceWorker", "FindRegistrationToRequestStart",
                    GetTracingTrack(this), find_registration_start_time_, "url",
                    resource_request_.url);
  TRACE_EVENT_END("ServiceWorker", GetTracingTrack(this), request_start);

  base::UmaHistogramMediumTimes(
      base::StrCat({kHistogramLoadTiming, ".FindRegistrationToRequestStart"}),
      request_start - find_registration_start_time_);
  base::UmaHistogramMediumTimes(
      base::StrCat({kHistogramLoadTiming, ".FindRegistrationToRequestStart.",
                    GetInitialServiceWorkerStatusString()}),
      request_start - find_registration_start_time_);
  base::UmaHistogramEnumeration(
      "ServiceWorker.LoadTiming.MainFrame.MainResource."
      "InitialServiceWorkerStatus",
      *initial_service_worker_status_);
  base::UmaHistogramEnumeration(
      base::StrCat({"ServiceWorker.LoadTiming.MainFrame.MainResource."
                    "InitialServiceWorkerStatus.",
                    ComposeNavigationTypeString(resource_request_)}),
      *initial_service_worker_status_);
  base::UmaHistogramEnumeration(
      base::StrCat({"ServiceWorker.LoadTiming.MainFrame.MainResource."
                    "InitialServiceWorkerStatus.",
                    ComposeNavigationTypeString(resource_request_), ".",
                    GetFrameTreeNodeTypeString()}),
      *initial_service_worker_status_);
  base::UmaHistogramEnumeration(
      base::StrCat({"ServiceWorker.LoadTiming.MainFrame.MainResource."
                    "InitialServiceWorkerStatus.",
                    "AnyOriginNavigation.", GetFrameTreeNodeTypeString()}),
      *initial_service_worker_status_);
  base::UmaHistogramEnumeration(
      base::StrCat({"ServiceWorker.LoadTiming.MainFrame.MainResource."
                    "InitialServiceWorkerStatus.",
                    ComposeNavigationTypeString(resource_request_), ".",
                    GetFrameTreeNodeTypeString(),
                    is_browser_startup_completed_
                        ? ".BrowserStartupCompleted"
                        : ".BrowserStartupNotCompleted"}),
      *initial_service_worker_status_);
}

void ServiceWorkerMainResourceLoader::
    RecordRequestStartToForwardServiceWorkerTiming() {
  const net::LoadTimingInfo& load_timing = response_head_->load_timing;
  base::UmaHistogramTimes(
      base::StrCat({kHistogramLoadTiming, ".StartToForwardServiceWorker"}),
      load_timing.service_worker_start_time - load_timing.request_start);
  base::UmaHistogramTimes(
      base::StrCat({kHistogramLoadTiming, ".StartToForwardServiceWorker.",
                    GetInitialServiceWorkerStatusString()}),
      load_timing.service_worker_start_time - load_timing.request_start);
  TRACE_EVENT_BEGIN("ServiceWorker", "RequestStartToForwardServiceWorker",
                    GetTracingTrack(this), load_timing.request_start);
  TRACE_EVENT_END("ServiceWorker", GetTracingTrack(this),
                  load_timing.service_worker_start_time);
}

void ServiceWorkerMainResourceLoader::
    RecordForwardServiceWorkerToWorkerReadyTiming() {
  const net::LoadTimingInfo& load_timing = response_head_->load_timing;
  const std::string_view navigation_type_string =
      ComposeNavigationTypeString(resource_request_);
  const std::string_view is_browser_startup_completed_str =
      is_browser_startup_completed_ ? "BrowserStartupCompleted"
                                    : "BrowserStartupNotCompleted";
  base::TimeDelta time = load_timing.service_worker_ready_time -
                         load_timing.service_worker_start_time;
  base::UmaHistogramMediumTimes(
      base::StrCat(
          {kHistogramLoadTiming, ".ForwardServiceWorkerToWorkerReady2"}),
      time);
  base::UmaHistogramMediumTimes(
      base::StrCat({kHistogramLoadTiming,
                    ".ForwardServiceWorkerToWorkerReady2.",
                    GetInitialServiceWorkerStatusString()}),
      time);
  base::UmaHistogramMediumTimes(
      base::StrCat({kHistogramLoadTiming,
                    ".ForwardServiceWorkerToWorkerReady2.",
                    navigation_type_string}),
      time);
  base::UmaHistogramMediumTimes(
      base::StrCat(
          {kHistogramLoadTiming, ".ForwardServiceWorkerToWorkerReady2.",
           GetInitialServiceWorkerStatusString(), ".", navigation_type_string}),
      time);
  TRACE_EVENT_BEGIN(
      "ServiceWorker", nullptr, GetTracingTrack(this),
      load_timing.service_worker_start_time,
      [&](perfetto::EventContext& ctx) {
        ctx.event()->set_name(base::StrCat(
            {"ForwardServiceWorkerToWorkerReady.",
             GetInitialServiceWorkerStatusString(), ".", navigation_type_string,
             ".", is_browser_startup_completed_str}));
      },
      "initial_service_worker_status", GetInitialServiceWorkerStatusString());
  TRACE_EVENT_END("ServiceWorker", GetTracingTrack(this),
                  load_timing.service_worker_ready_time);
}

void ServiceWorkerMainResourceLoader::
    RecordWorkerReadyToFetchHandlerStartTiming() {
  CHECK(fetch_event_timing_, base::NotFatalUntil::M159);
  const net::LoadTimingInfo& load_timing = response_head_->load_timing;
  base::UmaHistogramTimes(
      base::StrCat({kHistogramLoadTiming, ".WorkerReadyToFetchHandlerStart"}),
      fetch_event_timing_->dispatch_event_time -
          load_timing.service_worker_ready_time);
  base::UmaHistogramTimes(
      base::StrCat({kHistogramLoadTiming, ".WorkerReadyToFetchHandlerStart.",
                    GetInitialServiceWorkerStatusString()}),
      fetch_event_timing_->dispatch_event_time -
          load_timing.service_worker_ready_time);
  TRACE_EVENT_BEGIN("ServiceWorker", "WorkerReadyToFetchHandlerStart",
                    GetTracingTrack(this),
                    load_timing.service_worker_ready_time);
  TRACE_EVENT_END("ServiceWorker", GetTracingTrack(this),
                  fetch_event_timing_->dispatch_event_time);
}

void ServiceWorkerMainResourceLoader::
    RecordFetchHandlerStartToFetchHandlerEndTiming() {
  CHECK(fetch_event_timing_, base::NotFatalUntil::M159);
  base::UmaHistogramTimes(base::StrCat({kHistogramLoadTiming,
                                        ".FetchHandlerStartToFetchHandlerEnd"}),
                          fetch_event_timing_->respond_with_settled_time -
                              fetch_event_timing_->dispatch_event_time);
  base::UmaHistogramTimes(base::StrCat({kHistogramLoadTiming,
                                        ".FetchHandlerStartToFetchHandlerEnd.",
                                        GetInitialServiceWorkerStatusString()}),
                          fetch_event_timing_->respond_with_settled_time -
                              fetch_event_timing_->dispatch_event_time);
  TRACE_EVENT_BEGIN("ServiceWorker", "FetchHandlerStartToFetchHandlerEnd",
                    GetTracingTrack(this),
                    fetch_event_timing_->dispatch_event_time);
  TRACE_EVENT_END("ServiceWorker", GetTracingTrack(this),
                  fetch_event_timing_->respond_with_settled_time);
}

void ServiceWorkerMainResourceLoader::
    RecordFetchHandlerEndToResponseReceivedTiming() {
  CHECK(fetch_event_timing_, base::NotFatalUntil::M159);
  const net::LoadTimingInfo& load_timing = response_head_->load_timing;
  base::UmaHistogramTimes(base::StrCat({kHistogramLoadTiming,
                                        ".FetchHandlerEndToResponseReceived"}),
                          load_timing.receive_headers_end -
                              fetch_event_timing_->respond_with_settled_time);
  base::UmaHistogramTimes(
      base::StrCat({kHistogramLoadTiming, ".FetchHandlerEndToResponseReceived.",
                    GetInitialServiceWorkerStatusString()}),
      load_timing.receive_headers_end -
          fetch_event_timing_->respond_with_settled_time);
  TRACE_EVENT_BEGIN("ServiceWorker", "FetchHandlerEndToResponseReceived",
                    GetTracingTrack(this),
                    fetch_event_timing_->respond_with_settled_time);
  TRACE_EVENT_END("ServiceWorker", GetTracingTrack(this),
                  load_timing.receive_headers_end);
}

void ServiceWorkerMainResourceLoader::
    RecordResponseReceivedToCompletedTiming() {
  const net::LoadTimingInfo& load_timing = response_head_->load_timing;
  base::UmaHistogramMediumTimes(
      base::StrCat({kHistogramLoadTiming, ".ResponseReceivedToCompleted2"}),
      completion_time_ - load_timing.receive_headers_end);
  base::UmaHistogramMediumTimes(
      base::StrCat({kHistogramLoadTiming, ".ResponseReceivedToCompleted2.",
                    GetInitialServiceWorkerStatusString()}),
      completion_time_ - load_timing.receive_headers_end);
  TRACE_EVENT_BEGIN(
      "ServiceWorker", "ResponseReceivedToCompleted", GetTracingTrack(this),
      load_timing.receive_headers_end, "fetch_response_source",
      blink::ServiceWorkerLoaderHelpers::FetchResponseSourceToSuffix(
          response_source_));
  TRACE_EVENT_END("ServiceWorker", GetTracingTrack(this), completion_time_);
  // Same as above, breakdown by response source.
  base::UmaHistogramMediumTimes(
      base::StrCat(
          {kHistogramLoadTiming, ".ResponseReceivedToCompleted2.",
           blink::ServiceWorkerLoaderHelpers::FetchResponseSourceToSuffix(
               response_source_)}),
      completion_time_ - load_timing.receive_headers_end);
  base::UmaHistogramMediumTimes(
      base::StrCat(
          {kHistogramLoadTiming, ".ResponseReceivedToCompleted2.",
           blink::ServiceWorkerLoaderHelpers::FetchResponseSourceToSuffix(
               response_source_),
           ".", GetInitialServiceWorkerStatusString()}),
      completion_time_ - load_timing.receive_headers_end);
}

void ServiceWorkerMainResourceLoader::
    RecordFindRegistrationToCompletedTiming() {
  base::UmaHistogramMediumTimes(
      base::StrCat({kHistogramLoadTiming, ".FindRegistrationToCompleted"}),
      completion_time_ - find_registration_start_time_);
  base::UmaHistogramMediumTimes(
      base::StrCat({kHistogramLoadTiming, ".FindRegistrationToCompleted.",
                    GetInitialServiceWorkerStatusString()}),
      completion_time_ - find_registration_start_time_);
}

void ServiceWorkerMainResourceLoader::RecordRequestStartToCompletedTiming(
    const base::TimeTicks& request_start) {
  base::UmaHistogramMediumTimes(
      base::StrCat({kHistogramLoadTiming, ".StartToCompleted"}),
      completion_time_ - request_start);
  base::UmaHistogramMediumTimes(
      base::StrCat({kHistogramLoadTiming, ".StartToCompleted.",
                    GetInitialServiceWorkerStatusString()}),
      completion_time_ - request_start);
}

void ServiceWorkerMainResourceLoader::
    RecordFindRegistrationToFallbackNetworkTiming() {
  base::UmaHistogramMediumTimes(
      base::StrCat(
          {kHistogramLoadTiming, ".FindRegistrationToFallbackNetwork"}),
      completion_time_ - find_registration_start_time_);
  base::UmaHistogramMediumTimes(
      base::StrCat({kHistogramLoadTiming, ".FindRegistrationToFallbackNetwork.",
                    GetInitialServiceWorkerStatusString()}),
      completion_time_ - find_registration_start_time_);
}

void ServiceWorkerMainResourceLoader::RecordStartToFallbackNetworkTiming() {
  const net::LoadTimingInfo& load_timing = response_head_->load_timing;
  base::UmaHistogramMediumTimes(
      base::StrCat({kHistogramLoadTiming, ".StartToFallbackNetwork"}),
      completion_time_ - load_timing.request_start);
  base::UmaHistogramMediumTimes(
      base::StrCat({kHistogramLoadTiming, ".StartToFallbackNetwork.",
                    GetInitialServiceWorkerStatusString()}),
      completion_time_ - load_timing.request_start);
}

void ServiceWorkerMainResourceLoader::
    RecordFetchHandlerEndToFallbackNetworkTiming() {
  CHECK(fetch_event_timing_, base::NotFatalUntil::M159);
  base::UmaHistogramTimes(
      base::StrCat({kHistogramLoadTiming, ".FetchHandlerEndToFallbackNetwork"}),
      completion_time_ - fetch_event_timing_->respond_with_settled_time);
  base::UmaHistogramTimes(
      base::StrCat({kHistogramLoadTiming, ".FetchHandlerEndToFallbackNetwork.",
                    GetInitialServiceWorkerStatusString()}),
      completion_time_ - fetch_event_timing_->respond_with_settled_time);
  TRACE_EVENT_BEGIN("ServiceWorker", "FetchHandlerEndToFallbackNetwork",
                    GetTracingTrack(this),
                    fetch_event_timing_->respond_with_settled_time);
  TRACE_EVENT_END("ServiceWorker", GetTracingTrack(this), completion_time_);
}

void ServiceWorkerMainResourceLoader::RecordFetchEventHandlerMetrics(
    ServiceWorkerFetchDispatcher::FetchEventResult fetch_result) {
  base::UmaHistogramEnumeration(
      "ServiceWorker.MainFrame.MainResource.FetchResult", fetch_result);

  // Time spent by fetch handlers per |fetch_result|.
  base::UmaHistogramTimes(
      base::StrCat({
          kHistogramLoadTiming,
          ".FetchHandlerStartToFetchHandlerEndByFetchResult",
          ServiceWorkerFetchDispatcher::FetchEventResultToSuffix(fetch_result),
      }),
      fetch_event_timing_->respond_with_settled_time -
          fetch_event_timing_->dispatch_event_time);
}

void ServiceWorkerMainResourceLoader::MaybeRecordFetchHandlerErrorUkm(
    const blink::mojom::ServiceWorkerFetchHandlerErrorsPtr& errors) {
  if (!errors ||
      (!errors->race_fetch_error_code.has_value() &&
       !errors->regular_fetch_error_code.has_value()) ||
      !service_worker_client_) {
    return;
  }

  FrameTreeNode* frame_tree_node = FrameTreeNode::GloballyFindByID(
      service_worker_client_->GetFrameTreeNodeId());
  if (!frame_tree_node) {
    return;
  }

  NavigationRequest* request = frame_tree_node->navigation_request();
  if (!request) {
    return;
  }

  ukm::SourceId source_id = request->GetNextPageUkmSourceId();
  if (source_id == ukm::kInvalidSourceId) {
    return;
  }

  auto initiator = ServiceWorkerFetchHandlerInitiatorType::kFetchHandler;
  if (dispatched_preload_type() == DispatchedPreloadType::kRaceNetworkRequest) {
    initiator =
        ServiceWorkerFetchHandlerInitiatorType::kRaceNetworkAndFetchHandler;
  }
  ukm::builders::ServiceWorker_MainResource_FetchHandlerError builder(
      source_id);
  builder.SetInitiatorType(static_cast<int64_t>(initiator));
  if (errors->race_fetch_error_code.has_value()) {
    builder.SetRaceFetchNetworkErrorCode(-*errors->race_fetch_error_code);
  }
  if (errors->regular_fetch_error_code.has_value()) {
    builder.SetRegularFetchNetworkErrorCode(-*errors->regular_fetch_error_code);
  }
  builder.Record(ukm::UkmRecorder::Get());
}

void ServiceWorkerMainResourceLoader::TransitionToStatus(Status new_status) {
#if DCHECK_IS_ON()
  switch (new_status) {
    case Status::kNotStarted:
      NOTREACHED();
    case Status::kStarted:
      CHECK_EQ(status_, Status::kNotStarted, base::NotFatalUntil::M159);
      break;
    case Status::kSentBody:
      CHECK_EQ(status_, Status::kStarted, base::NotFatalUntil::M159);
      break;
    case Status::kCompleted:
      DCHECK(
          // Network fallback before interception.
          status_ == Status::kNotStarted ||
          // Network fallback after interception.
          status_ == Status::kStarted ||
          // Success case or error while sending the response's body.
          status_ == Status::kSentBody)
          << static_cast<int>(status_);
      break;
  }
#endif  // DCHECK_IS_ON()

  status_ = new_status;
  if (new_status == Status::kCompleted)
    completion_time_ = base::TimeTicks::Now();
}

bool ServiceWorkerMainResourceLoader::IsMainResourceLoader() {
  return true;
}

bool ServiceWorkerMainResourceLoader::CanForwardCacheStorageSideDataWriter()
    const {
  // CSP-sandboxed workers are handled by the worker hosts once the policy
  // container is known, and navigations never receive the writer because
  // `URLResponseHead::Clone()` drops it. Here, only refuse to hand the writer
  // to a worker process that is not allowed to access the client's origin.
  if (!service_worker_client_) {
    return false;
  }
  if (!service_worker_client_->IsContainerForWorkerClient()) {
    return true;
  }
  return ChildProcessSecurityPolicyImpl::GetInstance()->CanAccessDataForOrigin(
      service_worker_client_->GetProcessId().GetUnsafeValue(),
      service_worker_client_->key().origin());
}

void ServiceWorkerMainResourceLoader::CreateAndRunCacheMatcher(
    const std::optional<std::string>& cache_name,
    scoped_refptr<ServiceWorkerVersion> active_worker) {
  cache_matcher_ = std::make_unique<ServiceWorkerCacheStorageMatcher>(
      cache_name, blink::mojom::FetchAPIRequest::From(resource_request_),
      active_worker,
      base::BindOnce(&ServiceWorkerMainResourceLoader::DidDispatchFetchEvent,
                     weak_factory_.GetWeakPtr()));
  cache_matcher_->Run();
  // If the kServiceWorkerStaticRouterStartServiceWorker feature is
  // enabled, it starts the ServiceWorker manually since we don't
  // instantiate ServiceWorkerFetchDispatcher, which involves the
  // ServiceWorker startup.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(
          [](scoped_refptr<ServiceWorkerVersion> active_worker) {
            if (active_worker->running_status() !=
                    blink::EmbeddedWorkerStatus::kRunning &&
                base::FeatureList::IsEnabled(
                    features::kServiceWorkerStaticRouterStartServiceWorker)) {
              active_worker->StartWorker(
                  ServiceWorkerMetrics::EventType::STATIC_ROUTER,
                  base::DoNothing());
            }
          },
          active_worker));
}

ServiceWorkerMainResourceLoaderWrapper::ServiceWorkerMainResourceLoaderWrapper(
    std::unique_ptr<ServiceWorkerMainResourceLoader> loader)
    : loader_(std::move(loader)) {}

ServiceWorkerMainResourceLoaderWrapper::
    ~ServiceWorkerMainResourceLoaderWrapper() {
  if (loader_)
    loader_.release()->DetachedFromRequest();
}

}  // namespace content
