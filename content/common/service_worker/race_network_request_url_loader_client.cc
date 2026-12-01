// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/common/service_worker/race_network_request_url_loader_client.h"

#include "base/check_op.h"
#include "base/debug/crash_logging.h"
#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/notimplemented.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/system/sys_info.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "content/common/features.h"
#include "content/common/service_worker/service_worker_resource_loader.h"
#include "content/public/common/content_features.h"
#include "mojo/public/c/system/data_pipe.h"
#include "mojo/public/cpp/system/handle_signals_state.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/header_util.h"
#include "services/network/public/cpp/record_ontransfersizeupdate_utils.h"
#include "third_party/blink/public/mojom/loader/resource_load_info.mojom-shared.h"
#include "third_party/perfetto/include/perfetto/tracing/track_event_args.h"

namespace content {

// (crbug.com/340949948): When enabled, deprecates TwoPhaseWrite in
// ServiceWorkerRaceNetworkRequestURLLoaderClient when the fetch handler
// responds first for Static Routing race requests.
BASE_FEATURE(kServiceWorkerRaceNetworkRequestDeprecateTwoPhaseWrite,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Kill switch for crbug.com/559592113.
BASE_FEATURE(kServiceWorkerAutoPreloadFixRedirectHang,
             base::FEATURE_ENABLED_BY_DEFAULT);

namespace {
const char kMainResourceHistogramLoadTiming[] =
    "ServiceWorker.LoadTiming.MainFrame.MainResource";
const char kSubresourceHistogramLoadTiming[] =
    "ServiceWorker.LoadTiming.Subresource";
const char kMainResourceHistogramForRaceNetworkFetchEvent[] =
    "ServiceWorker.FetchEvent.MainResource.RaceNetworkRequest";
const char kSubresourceHistogramForRaceNetworkFetchEvent[] =
    "ServiceWorker.FetchEvent.Subresource.RaceNetworkRequest";

// When this is enabled, it fixes the network socket stall bug when
// RaceNetworkRequest receives a redirect response.
//
// crbug.com/510900934 for more details.
BASE_FEATURE(kServiceWorkerStaticRouterRaceRedirectFix,
             base::FEATURE_ENABLED_BY_DEFAULT);

void RecordRaceNetworkRequestCloningResponseForFetchHandlerHistogram(
    bool is_main_resource,
    bool is_cloning_data_finished_before_response_complete) {
  base::UmaHistogramBoolean(
      base::StrCat({is_main_resource
                        ? kMainResourceHistogramForRaceNetworkFetchEvent
                        : kSubresourceHistogramForRaceNetworkFetchEvent,
                    ".IsCloningDataFinishedBeforeResponseComplete"}),
      is_cloning_data_finished_before_response_complete);
}

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
//
// LINT.IfChange(DataTransferCompletionResult)
enum class DataTransferCompletionResult {
  kBothCompleted,
  kNetworkCompletedFetchHandlerNotCompleted,
  kFetchHandlerCompletedNetworkNotCompleted,
  kBothNotCompleted,
  kMaxValue = kBothNotCompleted
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/service/enums.xml:RaceNetworkRequestDataTransferResult)

// Omit navigation-only and browser-only fields before forwarding the response
// head to the fetch handler. The fetch handler observes the response as a
// subresource fetch and does not require internal timing or SSL info, and
// `request_cookies` may contain `HttpOnly` cookies that must not be forwarded
// to an untrusted renderer.
void SanitizeResponseHeadForFetchHandler(
    network::mojom::URLResponseHeadPtr& head) {
  if (!head) {
    return;
  }
  head->load_timing_internal_info.reset();
  head->ssl_info.reset();
  head->request_cookies.clear();
}

}  // namespace

ServiceWorkerRaceNetworkRequestURLLoaderClient::
    ServiceWorkerRaceNetworkRequestURLLoaderClient(
        const GURL& resource_request_url,
        base::WeakPtr<ServiceWorkerResourceLoader> owner,
        mojo::PendingRemote<network::mojom::URLLoaderClient> forwarding_client,
        base::OnceCallback<void()> clone_completed_for_fetch_handler_callback)
    : resource_request_url_(resource_request_url),
      owner_(std::move(owner)),
      forwarding_client_(std::move(forwarding_client)),
      is_main_resource_(owner_->IsMainResourceLoader()),
      request_start_(base::TimeTicks::Now()),
      request_start_time_(base::Time::Now()),
      clone_completed_for_fetch_handler_callback_(
          std::move(clone_completed_for_fetch_handler_callback)) {
  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerRaceNetworkRequestURLLoaderClient::"
              "ServiceWorkerRaceNetworkRequestURLLoaderClient",
              perfetto::Flow::FromPointer(this));

  // Create two data pipes. One is for RaceNetworkRequest. The other is for the
  // corresponding request in the fetch handler.
  if (!write_buffer_manager_for_race_network_request_.is_data_pipe_created()) {
    TransitionState(State::kAborted);
    return;
  }
  if (!write_buffer_manager_for_fetch_handler_.is_data_pipe_created()) {
    TransitionState(State::kAborted);
    return;
  }
  forwarding_client_.set_disconnect_with_reason_handler(
      base::BindOnce(&ServiceWorkerRaceNetworkRequestURLLoaderClient::
                         OnConnectionToFetchHandlerClosed,
                     weak_factory_.GetWeakPtr()));
}

ServiceWorkerRaceNetworkRequestURLLoaderClient::
    ~ServiceWorkerRaceNetworkRequestURLLoaderClient() {
  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerRaceNetworkRequestURLLoaderClient::"
              "~ServiceWorkerRaceNetworkRequestURLLoaderClient",
              perfetto::TerminatingFlow::FromPointer(this));
  if (simple_buffer_manager_.has_value()) {
    RecordDataTransferCompletionResult();
  } else {
    base::UmaHistogramBoolean(
        base::StrCat({is_main_resource_
                          ? kMainResourceHistogramForRaceNetworkFetchEvent
                          : kSubresourceHistogramForRaceNetworkFetchEvent,
                      ".CloneResponseForFetchHandlerCancelled"}),
        clone_response_for_fetch_handler_cancelled_);
  }
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::OnUploadProgress(
    int64_t current_position,
    int64_t total_size,
    OnUploadProgressCallback ack_callback) {
  NOTREACHED();
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::OnTransferSizeUpdated(
    int32_t transfer_size_diff) {
  network::RecordOnTransferSizeUpdatedUMA(
      network::OnTransferSizeUpdatedFrom::kServiceWorkerRaceNetworkRequest);
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::OnReceiveEarlyHints(
    network::mojom::EarlyHintsPtr early_hints) {
  // Do nothing. Early Hints response will be handled by owner's
  // |url_loader_client_|.
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::OnReceiveResponse(
    network::mojom::URLResponseHeadPtr head,
    mojo::ScopedDataPipeConsumerHandle body,
    std::optional<mojo_base::BigBuffer> cached_metadata) {
  if (!owner_) {
    return;
  }
  TRACE_EVENT(
      "ServiceWorker",
      "ServiceWorkerRaceNetworkRequestURLLoaderClient::OnReceiveResponse",
      perfetto::Flow::FromPointer(this), "url", resource_request_url_, "state",
      state_);
  TransitionState(State::kResponseReceived);

  // Set the response received time, and record the time delta between the
  // response received time and the fetch handler end time if the fetch handler
  // is already completed.
  if (!response_received_time_) {
    response_received_time_ = base::TimeTicks::Now();
  }
  MaybeRecordResponseReceivedToFetchHandlerEndTiming();

  switch (data_consume_policy_) {
    case DataConsumePolicy::kTeeResponse:
      head_ = std::move(head);
      head_->load_timing.request_start = request_start_;
      head_->load_timing.request_start_time = request_start_time_;
      head_->load_timing.receive_headers_start = base::TimeTicks::Now();
      head_->load_timing.receive_headers_end =
          head_->load_timing.receive_headers_start;
      cached_metadata_ = std::move(cached_metadata);
      // TODO(crbug.com/408309960): Update to call `owner_`'s
      // DidDispatchFetchEvent() or StartResponse() to handle the response as if
      // it comes from the fetch event so that every information is propagated
      // correctly.
      //
      // For now, set was_fetched_via_service_worker true here to address
      // crbug.com/404577046. Since this field is normally set by
      // blink::ServiceWorkerLoaderHelpers::SaveResponseInfo(). But currently
      // this is called only when the response is returned from the fetch event.
      head_->was_fetched_via_service_worker = true;
      if (base::FeatureList::IsEnabled(
              kServiceWorkerRaceNetworkRequestDeprecateTwoPhaseWrite) &&
          owner_->dispatched_preload_type() ==
              ServiceWorkerResourceLoader::DispatchedPreloadType::
                  kRaceNetworkRequest) {
        simple_buffer_manager_.emplace(std::move(body));
        switch (owner_->commit_responsibility()) {
          case FetchResponseFrom::kNoResponseYet:
          case FetchResponseFrom::kWithoutServiceWorker:
          case FetchResponseFrom::kSubresourceLoaderIsHandlingRedirect:
            CloneResponse();
            break;
          case FetchResponseFrom::kServiceWorker:
            CloneResponseForFetchHandler();
            break;
          case FetchResponseFrom::kAutoPreloadHandlingFallback:
            NOTREACHED();
        }
      } else {
        if (owner_->commit_responsibility() ==
            FetchResponseFrom::kNoResponseYet) {
          simple_buffer_manager_.emplace(std::move(body));
          CloneResponse();
        } else {
          // TODO(crbug.com/523017337): Remove the else block and the related
          // code once we confirmed this is not needed anymore.
          read_buffer_manager_.emplace(std::move(body));
          WatchDataUpdate();
        }
      }
      break;
    case DataConsumePolicy::kForwardingOnly:
      ForwardResponseToClient(std::move(head), std::move(body),
                              std::move(cached_metadata));
      break;
    case DataConsumePolicy::kForwardToOwner:
      CHECK(!is_main_resource_);
      CHECK_EQ(owner_->commit_responsibility(),
               FetchResponseFrom::kWithoutServiceWorker);
      head_ = std::move(head);
      head_->load_timing.request_start = request_start_;
      TransitionState(State::kResponseCommitted);
      owner_->RecordFetchResponseFrom();
      owner_->CommitResponseBody(head_, std::move(body),
                                 std::move(cached_metadata));
      break;
  }
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::OnReceiveRedirect(
    const net::RedirectInfo& redirect_info,
    network::mojom::URLResponseHeadPtr head) {
  if (!owner_) {
    return;
  }
  TRACE_EVENT(
      "ServiceWorker",
      "ServiceWorkerRaceNetworkRequestURLLoaderClient::OnReceiveRedirect",
      perfetto::Flow::FromPointer(this), "url", resource_request_url_, "state",
      state_);
  TransitionState(State::kRedirect);
  // If redirect happened, we don't have to create another data pipe.
  data_consume_policy_ = DataConsumePolicy::kForwardingOnly;
  response_received_time_ = base::TimeTicks::Now();
  redirected_ = true;
  if (base::FeatureList::IsEnabled(kServiceWorkerAutoPreloadFixRedirectHang)) {
    redirect_info_ = redirect_info;
    head_ = head.Clone();
  }

  // TODO(crbug.com/40258805): Return a redirect response to |owner| as a
  // RaceNetworkRequest result without breaking the cache storage compatibility.
  // We need a mechanism to wait for the fetch handler completion.
  //
  // ServiceWorker allows its fetch handler to fetch and cache cross-origin
  // resources. Also ServiceWorker may handle the request which has a redirect
  // mode "manual". In those cases, cached responses may be `opaque filtered
  // responses` or `opaque-redirect filtered responses`. The fetch handler may
  // want to cache those responses.
  //
  // For now, if a redirect response is received, we don't back the response to
  // |owner| as a RaceNetworkResponse's response, we stop the race and back the
  // response to the fetch handler only instead, so that we guarantee the fetch
  // handler completion.
  // For robustness, ensure non-HTTP(S) redirect URLs are replaced with "data:,"
  // before forwarding to the client in the renderer process, matching the
  // behavior of manual redirects handled by CorsURLLoader. The original
  // redirect info is still passed to `owner_` in the kWithoutServiceWorker
  // case where the redirect is handled directly within the browser process.
  net::RedirectInfo forwarding_redirect_info = redirect_info;
  if (!redirect_info.new_url.SchemeIsHTTPOrHTTPS()) {
    forwarding_redirect_info.new_url = GURL("data:,");
  }

  switch (owner_->commit_responsibility()) {
    case FetchResponseFrom::kNoResponseYet:
    case FetchResponseFrom::kSubresourceLoaderIsHandlingRedirect:
      // This happens when the response is faster than the fetch handler.
      owner_->SetCommitResponsibility(FetchResponseFrom::kServiceWorker);
      SanitizeResponseHeadForFetchHandler(head);
      forwarding_client_->OnReceiveRedirect(forwarding_redirect_info,
                                            std::move(head));
      MaybeCompleteRedirectResponse(/*run_completion_callback=*/false);
      return;
    case FetchResponseFrom::kServiceWorker:
      // This happens when the fetch handler is faster, so basically
      // RaceNetworkRequest does not handle the response anymore. The fetch
      // handler is already executed but in rare case in-flight request may be
      // used. Let the fetch handler side client to handle the rest. The fetch
      // handler side close the connection if it's not needed anyway.
      SanitizeResponseHeadForFetchHandler(head);
      forwarding_client_->OnReceiveRedirect(forwarding_redirect_info,
                                            std::move(head));
      MaybeCompleteRedirectResponse(/*run_completion_callback=*/true);
      return;
    case FetchResponseFrom::kWithoutServiceWorker:
      // This happens when the fetch handler is faster and the result is
      // fallback. In this case in-flight RaceNetworkRequest will be used as a
      // fallback request.
      if (!is_main_resource_) {
        const bool can_forward_to_fetch_handler =
            forwarding_client_ && !connection_to_fetch_handler_closed_;
        if (owner_->PrepareSubresourceRedirectWithoutServiceWorker()) {
          data_consume_policy_ = DataConsumePolicy::kForwardToOwner;
          head_ = std::move(head);
          forwarding_client_.reset();
          write_buffer_manager_for_race_network_request_.Abort();
          write_buffer_manager_for_fetch_handler_.Abort();
          HandleRedirect(redirect_info, head_);
          return;
        }
        if (can_forward_to_fetch_handler) {
          SanitizeResponseHeadForFetchHandler(head);
          forwarding_client_->OnReceiveRedirect(forwarding_redirect_info,
                                                std::move(head));
        }
        return;
      }
      HandleRedirect(redirect_info, head);
      return;
    case FetchResponseFrom::kAutoPreloadHandlingFallback:
      NOTREACHED();
  }
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::OnComplete(
    const network::URLLoaderCompletionStatus& status) {
  if (!owner_) {
    return;
  }
  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerRaceNetworkRequestURLLoaderClient::OnComplete",
              perfetto::Flow::FromPointer(this), "url", resource_request_url_,
              "state", state_);
  base::UmaHistogramBoolean(
      base::StrCat({owner_->IsMainResourceLoader()
                        ? kMainResourceHistogramForRaceNetworkFetchEvent
                        : kSubresourceHistogramForRaceNetworkFetchEvent,
                    ".Redirect"}),
      redirected_);

  switch (data_consume_policy_) {
    case DataConsumePolicy::kTeeResponse:
      completion_status_ = status;
      MaybeCompleteResponse();
      break;
    case DataConsumePolicy::kForwardingOnly:
      forwarding_client_->OnComplete(status);
      if (!is_main_resource_) {
        MaybeRunCloneCompletedForFetchHandlerCallback();
      }
      break;
    case DataConsumePolicy::kForwardToOwner:
      CHECK(!is_main_resource_);
      CHECK_EQ(owner_->commit_responsibility(),
               FetchResponseFrom::kWithoutServiceWorker);
      TransitionState(State::kCompleted);
      owner_->CommitCompleted(status.error_code,
                              "RaceNetworkRequest has completed.");
      break;
  }
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::
    OnConnectionToFetchHandlerClosed(uint32_t custom_reason,
                                     const std::string& description) {
  connection_to_fetch_handler_closed_ = true;
  MaybeRunCloneCompletedForFetchHandlerCallback();
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::
    MaybeRunCloneCompletedForFetchHandlerCallback() {
  if (clone_completed_for_fetch_handler_callback_) {
    std::move(clone_completed_for_fetch_handler_callback_).Run();
  }
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::Bind(
    mojo::PendingRemote<network::mojom::URLLoaderClient>* remote) {
  receiver_.Bind(remote->InitWithNewPipeAndPassReceiver());
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::
    MaybeCompleteRedirectResponse(bool run_completion_callback) {
  if (!base::FeatureList::IsEnabled(
          kServiceWorkerStaticRouterRaceRedirectFix)) {
    return;
  }
  if (!is_main_resource_) {
    return;
  }
  // For main resource requests, there is no response body to transfer upon a
  // redirect. We can immediately consider the data transfer for the fetch
  // handler completed so that we don't delay the loader's destruction.
  //
  // If `run_completion_callback` is true, it notifies the owner (loader) to
  // trigger its self-destruction check immediately.
  clone_response_for_fetch_handler_completed_ = true;
  if (run_completion_callback) {
    MaybeRunCloneCompletedForFetchHandlerCallback();
  }
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::HandleRedirect(
    const net::RedirectInfo& redirect_info,
    const network::mojom::URLResponseHeadPtr& head) {
  if (!owner_) {
    return;
  }
  owner_->HandleRedirect(redirect_info, head);
  MaybeCompleteRedirectResponse(/*run_completion_callback=*/true);
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::CommitResponse() {
  if (!owner_) {
    return;
  }
  TransitionState(State::kResponseCommitted);
  owner_->RecordFetchResponseFrom();
  owner_->CommitResponseBody(
      head_,
      write_buffer_manager_for_race_network_request_.ReleaseConsumerHandle(),
      std::move(cached_metadata_));
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::MaybeCommitResponse() {
  if (!owner_) {
    return;
  }

  if (state_ == State::kResponseReceived) {
    TransitionState(State::kDataTransferStarted);
    if (!simple_buffer_manager_.has_value()) {
      ForwardResponseToClient(
          head_->Clone(),
          write_buffer_manager_for_fetch_handler_.ReleaseConsumerHandle(),
          std::nullopt);
    }
  }

  if (state_ != State::kDataTransferStarted) {
    return;
  }

  switch (owner_->commit_responsibility()) {
    case FetchResponseFrom::kNoResponseYet:
    case FetchResponseFrom::kSubresourceLoaderIsHandlingRedirect:
      // If the fetch handler result is a fallback, commit the
      // RaceNetworkRequest response. If the result is not a fallback and the
      // response is not ok status, use the other response from the fetch
      // handler instead because it may have a response from the cache.
      // TODO(crbug.com/40258805): More comprehensive error handling may be
      // needed, especially the case when HTTP cache hit or redirect happened.
      //
      // When the AutoPreload is enabled, RaceNetworkRequest works just for the
      // dedupe purpose. The fetch handler should always commit the response.
      if (!network::IsSuccessfulStatus(head_->headers->response_code())) {
        owner_->SetCommitResponsibility(FetchResponseFrom::kServiceWorker);
      } else {
        owner_->SetCommitResponsibility(
            FetchResponseFrom::kWithoutServiceWorker);
        CommitResponse();
      }
      break;
    case FetchResponseFrom::kServiceWorker:
      // If commit responsibility is FetchResponseFrom::kServiceWorker, that
      // means the response was already received from the fetch handler, or the
      // AutoPreload is enabled. The response from RaceNetworkRequest is
      // consumed only for the dedupe purpose.
      break;
    case FetchResponseFrom::kWithoutServiceWorker:
      // kWithoutServiceWorker is set When the fetch handler response comes
      // first and the result is a fallback. Commit the RaceNetworkRequest
      // response.
      CommitResponse();
      break;
    case FetchResponseFrom::kAutoPreloadHandlingFallback:
      NOTREACHED();
  }
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::MaybeCompleteResponse() {
  if (!completion_status_) {
    return;
  }

  // If the data transfer finished, or a network error happened, complete the
  // commit.
  if (state_ == State::kDataTransferFinished ||
      completion_status_->error_code != net::OK) {
    CompleteResponse();
    return;
  }
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::CompleteResponse() {
  if (!owner_) {
    return;
  }
  TRACE_EVENT(
      "ServiceWorker",
      "ServiceWorkerRaceNetworkRequestURLLoaderClient::CompleteResponse",
      perfetto::Flow::FromPointer(this), "url", resource_request_url_, "state",
      state_);
  bool is_aborted = false;
  switch (state_) {
    case State::kAborted:
      is_aborted = true;
      break;
    default:
      break;
  }
  switch (owner_->commit_responsibility()) {
    case FetchResponseFrom::kNoResponseYet:
    case FetchResponseFrom::kSubresourceLoaderIsHandlingRedirect:
      // If a network error happens, there is a case that OnComplete can be
      // directly called, in that case |owner_->commit_responsibility()| is not
      // set yet. Ask the fetch handler side to handle response.
      owner_->SetCommitResponsibility(FetchResponseFrom::kServiceWorker);
      break;
    case FetchResponseFrom::kServiceWorker:
      // If the fetch handler wins or there is a network error in
      // RaceNetworkRequest, do nothing. Defer the handling to the owner.
      break;
    case FetchResponseFrom::kWithoutServiceWorker:
      if (is_aborted) {
        owner_->CommitCompleted(completion_status_->error_code,
                                "RaceNetworkRequest has aborted.");
        return;
      }
      TransitionState(State::kCompleted);
      owner_->CommitCompleted(completion_status_->error_code,
                              "RaceNetworkRequest has completed.");
      break;
    case FetchResponseFrom::kAutoPreloadHandlingFallback:
      NOTREACHED();
  }
  if (!simple_buffer_manager_.has_value()) {
    write_buffer_manager_for_race_network_request_.ResetProducer();
    forwarding_client_->OnComplete(completion_status_.value());
    write_buffer_manager_for_fetch_handler_.ResetProducer();
    // Cancel watching data pipes here not to call watcher callbacks after
    // complete the response.
    write_buffer_manager_for_race_network_request_.CancelWatching();
    write_buffer_manager_for_fetch_handler_.CancelWatching();
    if (read_buffer_manager_.has_value() &&
        read_buffer_manager_->IsWatching()) {
      read_buffer_manager_->CancelWatching();
    }
  } else if (clone_response_for_fetch_handler_completed_) {
    // In some scenario, there is a case that data clonings for both network and
    // fetch handler were finished, but still waiting for `OnComplete()` from
    // the original resource loading. We need to call `OnComplete()` to complete
    // the fetch handler if it's not called yet. crbug.com/384414080 for more
    // contexts.
    //
    // Note: This is needed only in the race network request mode.
    forwarding_client_->OnComplete(completion_status_.value());
    RecordRaceNetworkRequestCloningResponseForFetchHandlerHistogram(
        is_main_resource_,
        /*is_cloning_data_finished_before_response_complete=*/true);
  }
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::
    CommitAndCompleteResponseIfDataTransferFinished() {
  // When AutoPreload is active, a 302 redirect from the network request may
  // arrive while the fetch handler is still running. In that case, the redirect
  // is forwarded to the fetch handler without committing to `owner_` in case
  // the fetch handler responds. If the fetch handler subsequently falls back,
  // this method is called to commit the response. For redirects, there is no
  // body to transfer, so forward the buffered redirect to `owner_` immediately.
  if (base::FeatureList::IsEnabled(kServiceWorkerAutoPreloadFixRedirectHang) &&
      state_ == State::kRedirect) {
    CHECK(redirect_info_.has_value());
    CHECK(head_);
    HandleRedirect(*redirect_info_, head_);
    return;
  }
  if (state_ == State::kDataTransferFinished) {
    CommitResponse();
    // Step back to State::kDataTransferFinished since MaybeCompleteResponse()
    // completes the response only when kDataTransferFinished is set.
    TransitionState(State::kDataTransferFinished);
    // When handling the fallback, the network request may return the initial
    // response, but may not be completed yet. Commit is done only when the
    // request is completed.
    MaybeCompleteResponse();
  }
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::OnDataTransferComplete() {
  TRACE_EVENT(
      "ServiceWorker",
      "ServiceWorkerRaceNetworkRequestURLLoaderClient::OnDataTransferComplete",
      perfetto::Flow::FromPointer(this), "url", resource_request_url_, "state",
      state_);
  MaybeCommitResponse();
  TransitionState(State::kDataTransferFinished);
  MaybeCompleteResponse();
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::WatchDataUpdate() {
  auto write_callback =
      &ServiceWorkerRaceNetworkRequestURLLoaderClient::TwoPhaseWrite;
  CHECK(read_buffer_manager_.has_value());
  read_buffer_manager_->Watch(
      base::BindRepeating(&ServiceWorkerRaceNetworkRequestURLLoaderClient::Read,
                          weak_factory_.GetWeakPtr()));
  read_buffer_manager_->ArmOrNotify();
  write_buffer_manager_for_race_network_request_.Watch(
      base::BindRepeating(write_callback, weak_factory_.GetWeakPtr()));
  write_buffer_manager_for_fetch_handler_.Watch(
      base::BindRepeating(write_callback, weak_factory_.GetWeakPtr()));
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::Read(
    MojoResult result,
    const mojo::HandleSignalsState& state) {
  if (!IsReadyToHandleReadWrite(result)) {
    return;
  }

  CHECK(read_buffer_manager_.has_value());
  if (!write_buffer_manager_for_race_network_request_.IsWatching() &&
      !write_buffer_manager_for_fetch_handler_.IsWatching()) {
    TransitionState(State::kAborted);
    Abort();
    return;
  }
  if (read_buffer_manager_->BytesRemaining() > 0) {
    write_buffer_manager_for_race_network_request_.ArmOrNotify();
    write_buffer_manager_for_fetch_handler_.ArmOrNotify();
    return;
  }

  auto [read_result, read_buffer] = read_buffer_manager_->ReadData();
  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerRaceNetworkRequestURLLoaderClient::Read",
              perfetto::Flow::FromPointer(this), "url", resource_request_url_,
              "read_data_result", read_result);
  switch (read_result) {
    case MOJO_RESULT_OK:
      write_buffer_manager_for_race_network_request_.ArmOrNotify();
      write_buffer_manager_for_fetch_handler_.ArmOrNotify();
      return;
    case MOJO_RESULT_FAILED_PRECONDITION:
      OnDataTransferComplete();
      return;
    case MOJO_RESULT_BUSY:
    case MOJO_RESULT_SHOULD_WAIT:
      return;
    default:
      NOTREACHED() << "ReadData result:" << read_result;
  }
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::TwoPhaseWrite(
    MojoResult result,
    const mojo::HandleSignalsState& state) {
  if (!IsReadyToHandleReadWrite(result)) {
    return;
  }

  CHECK(read_buffer_manager_.has_value());
  if (read_buffer_manager_->BytesRemaining() == 0) {
    read_buffer_manager_->ArmOrNotify();
    return;
  }
  base::span<const char> read_buffer = read_buffer_manager_->RemainingBuffer();

  uint32_t num_bytes_to_consume = 0;
  if (write_buffer_manager_for_race_network_request_.IsWatching() &&
      write_buffer_manager_for_fetch_handler_.IsWatching()) {
    // If both data pipes are watched, write data to both pipes. Cancel writing
    // process if one of them is failed.
    result = write_buffer_manager_for_race_network_request_.BeginWriteData();
    switch (result) {
      case MOJO_RESULT_OK:
        break;
      case MOJO_RESULT_FAILED_PRECONDITION:
        // The data pipe consumer is aborted.
        TransitionState(State::kAborted);
        Abort();
        return;
      case MOJO_RESULT_SHOULD_WAIT:
        // The data pipe is not writable yet. We don't consume data from |body_|
        // and write any data in this case. And retry it later.
        write_buffer_manager_for_race_network_request_.EndWriteData(0);
        write_buffer_manager_for_race_network_request_.ArmOrNotify();
        return;
    }
    result = write_buffer_manager_for_fetch_handler_.BeginWriteData();
    switch (result) {
      case MOJO_RESULT_OK:
        break;
      case MOJO_RESULT_FAILED_PRECONDITION:
        // The fetch-handler consumer pipe is closed (for example, the fetch
        // handler finished without calling `fetch(event.request)`). End the
        // active write on the navigation pipe, stop writing to the
        // fetch-handler pipe, and continue transferring data to navigation.
        write_buffer_manager_for_race_network_request_.EndWriteData(0);
        write_buffer_manager_for_fetch_handler_.CancelWatching();
        write_buffer_manager_for_fetch_handler_.ResetProducer();
        clone_response_for_fetch_handler_cancelled_ = true;
        write_buffer_manager_for_race_network_request_.ArmOrNotify();
        return;
      case MOJO_RESULT_SHOULD_WAIT:
        // When the data pipe returns MOJO_RESULT_SHOULD_WAIT, the data pipe is
        // not consumed yet but the buffer is full. Stop processing the data
        // pipe for the fetch handler side, not to make the data transfer
        // process for the race network request side being stuck.
        write_buffer_manager_for_race_network_request_.EndWriteData(0);
        write_buffer_manager_for_fetch_handler_.EndWriteData(0);
        write_buffer_manager_for_fetch_handler_.CancelWatching();
        clone_response_for_fetch_handler_cancelled_ = true;
        write_buffer_manager_for_race_network_request_.ArmOrNotify();
        return;
    }
    // The maximum byte size to consume data. Use the smallest number from
    // 1) write size for the RaceNetworkRequest or 2) write size for the fetch
    // handler. This cap is needed because read/write operations are processed
    // sequentially, we should write the same size of data even if the available
    // buffer sizes in 1) and 2) are different per buffer.
    uint32_t max_num_bytes_to_consume =
        std::min(write_buffer_manager_for_race_network_request_.buffer_size(),
                 write_buffer_manager_for_fetch_handler_.buffer_size());
    // Copy data and call EndWriteData.
    uint32_t bytes_for_race_network_request =
        write_buffer_manager_for_race_network_request_
            .CopyAndCompleteWriteDataWithSize(read_buffer,
                                              max_num_bytes_to_consume);
    uint32_t bytes_for_fetch_handler =
        write_buffer_manager_for_fetch_handler_
            .CopyAndCompleteWriteDataWithSize(read_buffer,
                                              max_num_bytes_to_consume);
    CHECK_EQ(bytes_for_race_network_request, bytes_for_fetch_handler);
    num_bytes_to_consume = bytes_for_race_network_request;
  } else if (write_buffer_manager_for_race_network_request_.IsWatching()) {
    // If the data pipe for RaceNetworkRequest is the only watcher, don't write
    // data to the data pipe for the fetch handler.
    result = write_buffer_manager_for_race_network_request_.BeginWriteData();
    switch (result) {
      case MOJO_RESULT_OK:
        break;
      case MOJO_RESULT_FAILED_PRECONDITION:
        TransitionState(State::kAborted);
        Abort();
        return;
      case MOJO_RESULT_SHOULD_WAIT:
        write_buffer_manager_for_race_network_request_.EndWriteData(0);
        write_buffer_manager_for_race_network_request_.ArmOrNotify();
        return;
    }
    num_bytes_to_consume =
        write_buffer_manager_for_race_network_request_.CopyAndCompleteWriteData(
            read_buffer);
  } else if (write_buffer_manager_for_fetch_handler_.IsWatching()) {
    // If the data pipe for the fetch handler is the only watcher, don't write
    // data to the data pipe for RaceNetworkRequest.
    result = write_buffer_manager_for_fetch_handler_.BeginWriteData();
    switch (result) {
      case MOJO_RESULT_OK:
        break;
      case MOJO_RESULT_FAILED_PRECONDITION:
        TransitionState(State::kAborted);
        Abort();
        return;
      case MOJO_RESULT_SHOULD_WAIT:
        write_buffer_manager_for_fetch_handler_.EndWriteData(0);
        write_buffer_manager_for_fetch_handler_.ArmOrNotify();
        return;
    }
    num_bytes_to_consume =
        write_buffer_manager_for_fetch_handler_.CopyAndCompleteWriteData(
            read_buffer);
  } else {
    TransitionState(State::kAborted);
    Abort();
    return;
  }
  CompleteReadData(num_bytes_to_consume);
}

bool ServiceWorkerRaceNetworkRequestURLLoaderClient::IsReadyToHandleReadWrite(
    MojoResult result) {
  if (!owner_) {
    return false;
  }
  if (state_ == State::kDataTransferFinished) {
    return false;
  }

  if (result != MOJO_RESULT_OK) {
    return false;
  }

  return true;
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::CompleteReadData(
    uint32_t num_bytes_to_consume) {
  CHECK(read_buffer_manager_.has_value());
  read_buffer_manager_->ConsumeData(num_bytes_to_consume);
  // Once data is written to the data pipe, start the commit process.
  MaybeCommitResponse();
  read_buffer_manager_->ArmOrNotify();
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::Abort() {
  write_buffer_manager_for_race_network_request_.Abort();
  write_buffer_manager_for_fetch_handler_.Abort();
  if (read_buffer_manager_.has_value()) {
    read_buffer_manager_->CancelWatching();
  }
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::SetFetchHandlerEndTiming(
    base::TimeTicks fetch_handler_end_time,
    bool is_fallback) {
  fetch_handler_end_time_ = fetch_handler_end_time;
  is_fetch_handler_fallback_ = is_fallback;
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::
    MaybeRecordResponseReceivedToFetchHandlerEndTiming() {
  if (response_received_time_ && fetch_handler_end_time_ &&
      is_fetch_handler_fallback_.has_value()) {
    RecordResponseReceivedToFetchHandlerEndTiming();
  }
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::
    MaybeRecordResponseReceivedToFetchHandlerEndTiming(
        base::TimeTicks fetch_handler_end_time,
        bool is_fallback) {
  SetFetchHandlerEndTiming(fetch_handler_end_time, is_fallback);
  MaybeRecordResponseReceivedToFetchHandlerEndTiming();
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::
    RecordResponseReceivedToFetchHandlerEndTiming() {
  if (!owner_) {
    return;
  }

  base::UmaHistogramTimes(
      base::StrCat({owner_->IsMainResourceLoader()
                        ? kMainResourceHistogramLoadTiming
                        : kSubresourceHistogramLoadTiming,
                    ".AutoPreloadResponseReceivedToFetchHandlerEnd.",
                    is_fetch_handler_fallback_ ? "WithoutServiceWorker"
                                               : "ServiceWorker"}),
      fetch_handler_end_time_.value() - response_received_time_.value());
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::ForwardResponseToClient(
    network::mojom::URLResponseHeadPtr head,
    mojo::ScopedDataPipeConsumerHandle body,
    std::optional<mojo_base::BigBuffer> cached_metadata) {
  // OnReceiveResponse() can be called at most once. This check is added to
  // debug crbug.com/463388771.
  CHECK(!has_forwarded_response_);
  has_forwarded_response_ = true;
  SanitizeResponseHeadForFetchHandler(head);
  forwarding_client_->OnReceiveResponse(std::move(head), std::move(body),
                                        std::move(cached_metadata));
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::CloneResponse() {
  simple_buffer_manager_->Clone(
      write_buffer_manager_for_race_network_request_.ReleaseProducerHandle(),
      base::BindOnce(
          &ServiceWorkerRaceNetworkRequestURLLoaderClient::OnCloneCompleted,
          weak_factory_.GetWeakPtr()));
  MaybeCommitResponse();
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::
    CloneResponseForFetchHandler() {
  simple_buffer_manager_->Clone(
      write_buffer_manager_for_fetch_handler_.ReleaseProducerHandle(),
      base::BindOnce(&ServiceWorkerRaceNetworkRequestURLLoaderClient::
                         OnCloneCompletedForFetchHandler,
                     weak_factory_.GetWeakPtr()));
  ForwardResponseToClient(
      head_->Clone(),
      write_buffer_manager_for_fetch_handler_.ReleaseConsumerHandle(),
      std::nullopt);
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::OnCloneCompleted() {
  clone_response_for_network_completed_ = true;
  if (state_ == State::kCompleted) {
    //  `kCompleted` indicates the network request and data processing to
    //  `owner_` are finished. `state_` might reach `kCompleted` before clone
    //  completion in case of network errors. This prevents
    //  `OnDataTransferComplete()` propagation since `owner_->OnComplete()`
    //  would have already been called.
    //
    // TODO(crbug.com/374606637): We need to re-design the state transition for
    // this scenario.
    CHECK(completion_status_.has_value());
    CHECK_NE(completion_status_->error_code, net::OK);
  } else {
    OnDataTransferComplete();
  }

  // Do clone data again to fulfil the `fetch()` in the fetch-event.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&ServiceWorkerRaceNetworkRequestURLLoaderClient::
                         CloneResponseForFetchHandler,
                     weak_factory_.GetWeakPtr()));
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::
    OnCloneCompletedForFetchHandler() {
  clone_response_for_fetch_handler_completed_ = true;
  if (completion_status_.has_value()) {
    // If `completion_status_` already exists, which means the resource load was
    // already completed. Then the resource load for fetch handler should be
    // completed as well.
    forwarding_client_->OnComplete(completion_status_.value());
    write_buffer_manager_for_fetch_handler_.ResetProducer();
    RecordRaceNetworkRequestCloningResponseForFetchHandlerHistogram(
        is_main_resource_,
        /*is_cloning_data_finished_before_response_complete=*/false);
    MaybeRunCloneCompletedForFetchHandlerCallback();
  }
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::TransitionState(
    State new_state) {
  SCOPED_CRASH_KEY_NUMBER("SWRace", "current_state", static_cast<int>(state_));
  switch (new_state) {
    case State::kWaitForBody:
      NOTREACHED();
    case State::kRedirect:
      CHECK(state_ == State::kWaitForBody || state_ == State::kRedirect)
          << "state_:" << static_cast<int>(state_);
      break;
    case State::kResponseReceived:
      CHECK(state_ == State::kWaitForBody || state_ == State::kRedirect)
          << "state_:" << static_cast<int>(state_);
      break;
    case State::kDataTransferStarted:
      CHECK_EQ(state_, State::kResponseReceived);
      break;
    case State::kResponseCommitted:
      CHECK(state_ == State::kDataTransferStarted ||
            state_ == State::kDataTransferFinished ||
            (data_consume_policy_ == DataConsumePolicy::kForwardToOwner &&
             state_ == State::kResponseReceived))
          << "state_:" << static_cast<int>(state_);
      break;
    case State::kDataTransferFinished:
      CHECK(state_ == State::kDataTransferStarted ||
            state_ == State::kResponseCommitted)
          << "state_:" << static_cast<int>(state_);
      break;
    case State::kCompleted:
      CHECK(state_ == State::kWaitForBody || state_ == State::kRedirect ||
            state_ == State::kResponseReceived ||
            state_ == State::kDataTransferStarted ||
            state_ == State::kResponseCommitted ||
            state_ == State::kDataTransferFinished)
          << "state_:" << static_cast<int>(state_);
      break;
    case State::kAborted:
      // Reset the URLLoaderClient receiver on transition into the aborted state
      // to prevent delivery of in-flight mojo messages that may otherwise
      // attempt invalid state transitions.
      receiver_.reset();
      break;
  }
  state_ = new_state;
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::DrainData(
    mojo::ScopedDataPipeConsumerHandle source) {
  data_drainer_ =
      std::make_unique<mojo::DataPipeDrainer>(this, std::move(source));
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::CancelWriteData(
    FetchResponseFrom commit_responsibility) {
  switch (commit_responsibility) {
    case FetchResponseFrom::kServiceWorker:
      write_buffer_manager_for_race_network_request_.CancelWatching();
      write_buffer_manager_for_race_network_request_.ResetProducer();
      break;
    case FetchResponseFrom::kWithoutServiceWorker:
      NOTIMPLEMENTED();
      break;
    default:
      break;
  }
  // Calls body_consumer_watcher_.ArmOrNotify() to start the data transfer
  // again as we create two data pipes and propergate data from the consumer
  // handle |body_|. Even though one data pipe is canceled, the data transfer
  // process to the other data pipe has to be continued.
  if (read_buffer_manager_.has_value() && read_buffer_manager_->IsWatching()) {
    if (!write_buffer_manager_for_race_network_request_.IsWatching() &&
        !write_buffer_manager_for_fetch_handler_.IsWatching()) {
      TransitionState(State::kAborted);
      Abort();
      return;
    }
    read_buffer_manager_->ArmOrNotify();
  }
}

ServiceWorkerRaceNetworkRequestURLLoaderClient::MojoResultForUMA
ServiceWorkerRaceNetworkRequestURLLoaderClient::ConvertMojoResultForUMA(
    MojoResult mojo_result) {
  switch (mojo_result) {
    case MOJO_RESULT_OK:
      return MojoResultForUMA::MOJO_RESULT_OK;
    case MOJO_RESULT_CANCELLED:
      return MojoResultForUMA::MOJO_RESULT_CANCELLED;
    case MOJO_RESULT_UNKNOWN:
      return MojoResultForUMA::MOJO_RESULT_UNKNOWN;
    case MOJO_RESULT_INVALID_ARGUMENT:
      return MojoResultForUMA::MOJO_RESULT_INVALID_ARGUMENT;
    case MOJO_RESULT_DEADLINE_EXCEEDED:
      return MojoResultForUMA::MOJO_RESULT_DEADLINE_EXCEEDED;
    case MOJO_RESULT_NOT_FOUND:
      return MojoResultForUMA::MOJO_RESULT_NOT_FOUND;
    case MOJO_RESULT_ALREADY_EXISTS:
      return MojoResultForUMA::MOJO_RESULT_ALREADY_EXISTS;
    case MOJO_RESULT_PERMISSION_DENIED:
      return MojoResultForUMA::MOJO_RESULT_PERMISSION_DENIED;
    case MOJO_RESULT_RESOURCE_EXHAUSTED:
      return MojoResultForUMA::MOJO_RESULT_RESOURCE_EXHAUSTED;
    case MOJO_RESULT_FAILED_PRECONDITION:
      return MojoResultForUMA::MOJO_RESULT_FAILED_PRECONDITION;
    case MOJO_RESULT_ABORTED:
      return MojoResultForUMA::MOJO_RESULT_ABORTED;
    case MOJO_RESULT_OUT_OF_RANGE:
      return MojoResultForUMA::MOJO_RESULT_OUT_OF_RANGE;
    case MOJO_RESULT_UNIMPLEMENTED:
      return MojoResultForUMA::MOJO_RESULT_UNIMPLEMENTED;
    case MOJO_RESULT_INTERNAL:
      return MojoResultForUMA::MOJO_RESULT_INTERNAL;
    case MOJO_RESULT_UNAVAILABLE:
      return MojoResultForUMA::MOJO_RESULT_UNAVAILABLE;
    case MOJO_RESULT_DATA_LOSS:
      return MojoResultForUMA::MOJO_RESULT_DATA_LOSS;
    case MOJO_RESULT_BUSY:
      return MojoResultForUMA::MOJO_RESULT_BUSY;
    case MOJO_RESULT_SHOULD_WAIT:
      return MojoResultForUMA::MOJO_RESULT_SHOULD_WAIT;
    default:
      NOTREACHED();
  }
}

void ServiceWorkerRaceNetworkRequestURLLoaderClient::
    RecordDataTransferCompletionResult() {
  CHECK(simple_buffer_manager_.has_value());
  base::UmaHistogramEnumeration(
      base::StrCat({is_main_resource_
                        ? kMainResourceHistogramForRaceNetworkFetchEvent
                        : kSubresourceHistogramForRaceNetworkFetchEvent,
                    ".DataTransferResult"}),
      clone_response_for_network_completed_ &&
              clone_response_for_fetch_handler_completed_
          ? DataTransferCompletionResult::kBothCompleted
      : clone_response_for_network_completed_
          ? DataTransferCompletionResult::
                kNetworkCompletedFetchHandlerNotCompleted
      : clone_response_for_fetch_handler_completed_
          ? DataTransferCompletionResult::
                kFetchHandlerCompletedNetworkNotCompleted
          : DataTransferCompletionResult::kBothNotCompleted);
}

net::NetworkTrafficAnnotationTag
ServiceWorkerRaceNetworkRequestURLLoaderClient::NetworkTrafficAnnotationTag() {
  return net::DefineNetworkTrafficAnnotation(
      "service_worker_race_network_request",
      R"(
    semantics {
      sender: "ServiceWorkerRaceNetworkRequest"
      description:
        "This request is issued by a navigation to fetch the content of the "
        "page that is being navigated to, or by a renderer to fetch "
        "subresources in the case where a service worker has been registered "
        "for the page and the ServiceWorkerAutoPreload feature is enabled, or "
        "`race-network-and-fetch-handler` source in the Service Worker Static "
        "Routing API is specified."
      trigger:
        "Navigating Chrome (by clicking on a link, bookmark, history item, "
        "using session restore, etc) and subsequent resource loading."
      data:
        "Arbitrary site-controlled data can be included in the URL, HTTP "
        "headers, and request body. Requests may include cookies and "
        "site-specific credentials."
      destination: WEBSITE
      internal {
        contacts {
          email: "chrome-worker@google.com"
        }
      }
      user_data {
        type: ARBITRARY_DATA
      }
      last_reviewed: "2023-03-22"
    }
    policy {
      cookies_allowed: YES
      cookies_store: "user"
      setting:
        "This request can be prevented by disabling service workers, which can "
        "be done by disabling cookie and site data under Settings, Content "
        "Settings, Cookies."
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
    comments:
      "Chrome would be unable to use service workers if this feature were "
      "disabled, which could result in a degraded experience for websites that "
      "register a service worker. Using either URLBlocklist or URLAllowlist "
      "policies (or a combination of both) limits the scope of these requests."
)");
}

}  // namespace content
