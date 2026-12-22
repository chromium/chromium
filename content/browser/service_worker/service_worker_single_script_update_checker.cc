// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/service_worker/service_worker_single_script_update_checker.h"

#include <optional>
#include <string_view>
#include <utility>

#include "base/byte_size.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/trace_event/trace_event.h"
#include "content/browser/connection_allowlist_utils.h"
#include "content/browser/devtools/devtools_session.h"
#include "content/browser/loader/browser_initiated_resource_request.h"
#include "content/browser/service_worker/service_worker_cache_writer.h"
#include "content/browser/service_worker/service_worker_consts.h"
#include "content/browser/service_worker/service_worker_loader_helpers.h"
#include "content/browser/service_worker/service_worker_update_checker.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/global_request_id.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/url_loader_throttles.h"
#include "content/public/common/content_client.h"
#include "content/public/common/referrer.h"
#include "mojo/public/cpp/system/simple_watcher.h"
#include "net/base/ip_endpoint.h"
#include "net/base/isolation_info.h"
#include "net/base/load_flags.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_response_info.h"
#include "services/network/public/cpp/features.h"
#include "services/network/public/cpp/net_adapters.h"
#include "services/network/public/cpp/record_ontransfersizeupdate_utils.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/mojom/early_hints.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/blink/public/common/loader/throttling_url_loader.h"
#include "third_party/blink/public/common/loader/url_loader_throttle.h"
#include "third_party/blink/public/mojom/fetch/fetch_api_request.mojom.h"
#include "third_party/blink/public/mojom/loader/resource_load_info.mojom-shared.h"
#include "third_party/perfetto/include/perfetto/tracing/track_event_args.h"

namespace content {

namespace {

constexpr net::NetworkTrafficAnnotationTag kUpdateCheckTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("service_worker_update_checker",
                                        R"(
    semantics {
      sender: "ServiceWorker System"
      description:
        "This request is issued by an update check to fetch the content of "
        "the new scripts."
      trigger:
        "ServiceWorker's update logic, which is triggered by a navigation to a "
        "site controlled by a service worker."
      data:
        "No body. 'Service-Worker: script' header is attached when it's the "
        "main worker script. Requests may include cookies and credentials."
      destination: WEBSITE
    }
    policy {
      cookies_allowed: YES
      cookies_store: "user"
      setting:
        "Users can control this feature via the 'Cookies' setting under "
        "'Privacy, Content settings'. If cookies are disabled for a single "
        "site, serviceworkers are disabled for the site only. If they are "
        "totally disabled, all serviceworker requests will be stopped."
      chrome_policy {
        CookiesBlockedForUrls {
          CookiesBlockedForUrls: { entries: '*' }
        }
      }
      chrome_policy {
        CookiesAllowedForUrls {
          CookiesAllowedForUrls { }
        }
      }
      chrome_policy {
        DefaultCookiesSetting {
          DefaultCookiesSetting: 2
        }
      }
    }
    comments:
      "Chrome would be unable to update service workers without this type of "
      "request. Using either CookiesBlockedForUrls or CookiesAllowedForUrls "
      "policies (or a combination of both) limits the scope of these requests."
    )");

}  // namespace

// This is for debugging https://crbug.com/959627.
// The purpose is to see where the IOBuffer comes from by checking |__vfptr|.
class ServiceWorkerSingleScriptUpdateChecker::WrappedIOBuffer
    : public net::WrappedIOBuffer {
 public:
  explicit WrappedIOBuffer(base::span<const char> data)
      : net::WrappedIOBuffer(data) {}

 private:
  ~WrappedIOBuffer() override = default;

  // This is to make sure that the vtable is not merged with other classes.
  virtual void dummy() { NOTREACHED(); }
};

ServiceWorkerSingleScriptUpdateChecker::ServiceWorkerSingleScriptUpdateChecker(
    const GURL& script_url,
    bool is_main_script,
    const GURL& main_script_url,
    const GURL& scope,
    bool force_bypass_cache,
    blink::mojom::ScriptType worker_script_type,
    blink::mojom::ServiceWorkerUpdateViaCache update_via_cache,
    const blink::mojom::FetchClientSettingsObjectPtr&
        fetch_client_settings_object,
    base::TimeDelta time_since_last_check,
    BrowserContext* browser_context,
    scoped_refptr<network::SharedURLLoaderFactory> loader_factory,
    mojo::Remote<storage::mojom::ServiceWorkerResourceReader> compare_reader,
    mojo::Remote<storage::mojom::ServiceWorkerResourceReader> copy_reader,
    mojo::Remote<storage::mojom::ServiceWorkerResourceWriter> writer,
    int64_t writer_resource_id,
    ScriptChecksumUpdateOption script_checksum_update_option,
    const blink::StorageKey& storage_key,
    ResultCallback callback)
    : script_url_(script_url),
      is_main_script_(is_main_script),
      scope_(scope),
      force_bypass_cache_(force_bypass_cache),
      update_via_cache_(update_via_cache),
      time_since_last_check_(time_since_last_check),
      script_checksum_update_option_(script_checksum_update_option),
      network_watcher_(FROM_HERE,
                       mojo::SimpleWatcher::ArmingPolicy::MANUAL,
                       base::SequencedTaskRunner::GetCurrentDefault()),
      callback_(std::move(callback)) {
  CHECK(browser_context, base::NotFatalUntil::M159);

  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerSingleScriptUpdateChecker::"
              "ServiceWorkerSingleScriptUpdateChecker",
              perfetto::Flow::FromPointer(this), "script_url",
              script_url.spec(), "main_script_url", main_script_url.spec());

  network::ResourceRequest resource_request =
      service_worker_loader_helpers::CreateRequestForServiceWorkerScript(
          script_url, storage_key, is_main_script_, worker_script_type,
          *fetch_client_settings_object, *browser_context);

  uint32_t options = network::mojom::kURLLoadOptionNone;
  if (is_main_script_) {
    // Request SSLInfo. It will be persisted in service worker storage and
    // may be used by ServiceWorkerMainResourceLoader for navigations handled
    // by this service worker.
    options |= network::mojom::kURLLoadOptionSendSSLInfoWithResponse;
  }
  if (base::FeatureList::IsEnabled(
          network::features::kDevToolsNetworkEventsInBrowser) &&
      DevToolsSession::GetRootSessionCount() > 0) {
    // Request SSLInfo and load_timing so the browser-side response store
    // (NetworkHandler::RecordResponseHead()) can report security and
    // connection metadata for updated service worker main and imported
    // scripts.
    options |= network::mojom::kURLLoadOptionSendSSLInfoWithResponse;
    resource_request.enable_load_timing = true;
  }

  // Upgrade the request to an a priori authenticated URL, if appropriate.
  // https://w3c.github.io/webappsec-upgrade-insecure-requests/#upgrade-request
  // TODO(crbug.com/40637521): Set |ResourceRequest::upgrade_if_insecure_|
  // appropriately.

  if (service_worker_loader_helpers::ShouldValidateBrowserCacheForScript(
          is_main_script_, force_bypass_cache_, update_via_cache_,
          time_since_last_check_)) {
    resource_request.load_flags |= net::LOAD_VALIDATE_CACHE;
  }

  ServiceWorkerCacheWriter::ChecksumUpdateTiming checksum_update_timing;
  switch (script_checksum_update_option_) {
    case ScriptChecksumUpdateOption::kForceUpdate:
      checksum_update_timing =
          ServiceWorkerCacheWriter::ChecksumUpdateTiming::kAlways;
      break;
    case ScriptChecksumUpdateOption::kDefault:
      checksum_update_timing =
          ServiceWorkerCacheWriter::ChecksumUpdateTiming::kCacheMismatch;
      break;
  }

  cache_writer_ = ServiceWorkerCacheWriter::CreateForComparison(
      std::move(compare_reader), std::move(copy_reader), std::move(writer),
      writer_resource_id, /*pause_when_not_identical=*/true,
      checksum_update_timing);

  // Service worker update checking doesn't have a relevant frame and tab, so
  // that `web_contents_getter` returns nullptr and the frame id is set to
  // an invalid FrameTreeNodeId.
  base::RepeatingCallback<WebContents*()> web_contents_getter =
      base::BindRepeating([]() -> WebContents* { return nullptr; });
  std::vector<std::unique_ptr<blink::URLLoaderThrottle>> throttles =
      CreateContentBrowserURLLoaderThrottles(
          resource_request, browser_context, std::move(web_contents_getter),
          /*navigation_ui_data=*/nullptr, FrameTreeNodeId(),
          /*navigation_id=*/std::nullopt);

  network_client_remote_.Bind(
      network_client_receiver_.BindNewPipeAndPassRemote());
  network_loader_ = blink::ThrottlingURLLoader::CreateLoaderAndStart(
      network::SharedURLLoaderFactory::Create(loader_factory->Clone()),
      std::move(throttles), GlobalRequestID::MakeBrowserInitiated().request_id,
      options, &resource_request, network_client_remote_.get(),
      kUpdateCheckTrafficAnnotation,
      base::SingleThreadTaskRunner::GetCurrentDefault());
  CHECK_EQ(network_loader_state_,
           ServiceWorkerUpdatedScriptLoader::LoaderState::kNotStarted,
           base::NotFatalUntil::M159);
  network_loader_state_ =
      ServiceWorkerUpdatedScriptLoader::LoaderState::kLoadingHeader;
}

ServiceWorkerSingleScriptUpdateChecker::
    ~ServiceWorkerSingleScriptUpdateChecker() = default;

// URLLoaderClient override ----------------------------------------------------

void ServiceWorkerSingleScriptUpdateChecker::OnReceiveEarlyHints(
    network::mojom::EarlyHintsPtr early_hints) {}

void ServiceWorkerSingleScriptUpdateChecker::OnReceiveResponse(
    network::mojom::URLResponseHeadPtr response_head,
    mojo::ScopedDataPipeConsumerHandle consumer,
    std::optional<mojo_base::BigBuffer> cached_metadata) {
  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerSingleScriptUpdateChecker::OnReceiveResponse",
              perfetto::Flow::FromPointer(this));
  CHECK_EQ(network_loader_state_,
           ServiceWorkerUpdatedScriptLoader::LoaderState::kLoadingHeader,
           base::NotFatalUntil::M159);

  blink::ServiceWorkerStatusCode service_worker_status;
  network::URLLoaderCompletionStatus completion_status;
  std::string error_message;
  if (!service_worker_loader_helpers::CheckResponseHead(
          *response_head, &service_worker_status, &completion_status,
          &error_message)) {
    CHECK_NE(net::OK, completion_status.error_code, base::NotFatalUntil::M159);
    Fail(service_worker_status, error_message, completion_status);
    return;
  }

  // Check the path restriction defined in the spec:
  // https://w3c.github.io/ServiceWorker/#service-worker-script-response
  // Only main script needs the following check.
  if (is_main_script_) {
    std::optional<std::string_view> service_worker_allowed =
        response_head->headers->EnumerateHeader(
            nullptr, ServiceWorkerConsts::kServiceWorkerAllowed);
    if (!service_worker_loader_helpers::IsPathRestrictionSatisfied(
            scope_, script_url_, service_worker_allowed, &error_message)) {
      Fail(blink::ServiceWorkerStatusCode::kErrorSecurity, error_message,
           network::URLLoaderCompletionStatus(net::ERR_INSECURE_RESPONSE));
      return;
    }

    if (!GetContentClient()
             ->browser()
             ->ShouldServiceWorkerInheritPolicyContainerFromCreator(
                 script_url_)) {
      if (base::FeatureList::IsEnabled(
              kServiceWorkerUpdateCheckClientSecurityState)) {
        PolicyContainerPolicies policies =
            // TODO(crbug.com/40867256): Ensure parsed headers are
            // available
            response_head->parsed_headers
                // This does not parse the referrer policy, which will be
                // updated in ServiceWorkerGlobalScope::Initialize
                ? PolicyContainerPolicies(script_url_, response_head.get(),
                                          GetContentClient()->browser())
                : PolicyContainerPolicies();
        policies.connection_allowlists = GetConnectionAllowlistsForWorker(
            script_url_, response_head.get(), /*creator_policies=*/nullptr,
            /*inherit_from_creator=*/false);
        policy_container_host_ =
            base::MakeRefCounted<PolicyContainerHost>(std::move(policies));
      } else {
        policy_container_host_ = base::MakeRefCounted<PolicyContainerHost>(
            // TODO(crbug.com/40867256): Ensure parsed headers are
            // available
            response_head->parsed_headers
                // This does not parse the referrer policy, which will be
                // updated in ServiceWorkerGlobalScope::Initialize
                ? PolicyContainerPolicies(script_url_, response_head.get(),
                                          nullptr)
                : PolicyContainerPolicies());
      }
    }
  }

  network_accessed_ = response_head->network_accessed;

  // WriteHeaders() may complete synchronously and run the result callback,
  // which is allowed to destroy |this|.
  base::WeakPtr<ServiceWorkerSingleScriptUpdateChecker> weak_this =
      weak_factory_.GetWeakPtr();
  WriteHeaders(std::move(response_head));
  if (!weak_this) {
    return;
  }

  if (!consumer)
    return;

  network_consumer_ = std::move(consumer);
  network_loader_state_ =
      ServiceWorkerUpdatedScriptLoader::LoaderState::kLoadingBody;
  MaybeStartNetworkConsumerHandleWatcher();
}

void ServiceWorkerSingleScriptUpdateChecker::OnReceiveRedirect(
    const net::RedirectInfo& redirect_info,
    network::mojom::URLResponseHeadPtr response_head) {
  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerSingleScriptUpdateChecker::OnReceiveRedirect",
              perfetto::Flow::FromPointer(this));

  // Resource requests for the main service worker script should not follow
  // redirects.
  // Step 9.5: "Set request's redirect mode to "error"."
  // https://w3c.github.io/ServiceWorker/#update-algorithm
  //
  // TODO(crbug.com/40595655): Follow redirects for imported scripts.
  Fail(blink::ServiceWorkerStatusCode::kErrorNetwork,
       ServiceWorkerConsts::kServiceWorkerRedirectError,
       network::URLLoaderCompletionStatus(net::ERR_INVALID_REDIRECT));
}

void ServiceWorkerSingleScriptUpdateChecker::OnUploadProgress(
    int64_t current_position,
    int64_t total_size,
    OnUploadProgressCallback ack_callback) {
  // The network request for update checking shouldn't have upload data.
  NOTREACHED();
}

void ServiceWorkerSingleScriptUpdateChecker::OnTransferSizeUpdated(
    int32_t transfer_size_diff) {
  network::RecordOnTransferSizeUpdatedUMA(
      network::OnTransferSizeUpdatedFrom::
          kServiceWorkerSingleScriptUpdateChecker);
}

void ServiceWorkerSingleScriptUpdateChecker::OnComplete(
    const network::URLLoaderCompletionStatus& status) {
  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerSingleScriptUpdateChecker::OnComplete",
              perfetto::Flow::FromPointer(this), "status",
              net::ErrorToString(status.error_code));

  ServiceWorkerUpdatedScriptLoader::LoaderState previous_loader_state =
      network_loader_state_;
  network_loader_state_ =
      ServiceWorkerUpdatedScriptLoader::LoaderState::kCompleted;
  if (status.error_code != net::OK) {
    Fail(blink::ServiceWorkerStatusCode::kErrorNetwork,
         ServiceWorkerConsts::kServiceWorkerFetchScriptError, status);
    return;
  }

  CHECK(previous_loader_state ==
                ServiceWorkerUpdatedScriptLoader::LoaderState::kLoadingHeader ||
            previous_loader_state ==
                ServiceWorkerUpdatedScriptLoader::LoaderState::kLoadingBody,
        base::NotFatalUntil::M159);

  // Response body is empty.
  if (previous_loader_state ==
      ServiceWorkerUpdatedScriptLoader::LoaderState::kLoadingHeader) {
    CHECK_EQ(body_writer_state_,
             ServiceWorkerUpdatedScriptLoader::WriterState::kNotStarted,
             base::NotFatalUntil::M159);
    body_writer_state_ =
        ServiceWorkerUpdatedScriptLoader::WriterState::kCompleted;
    switch (header_writer_state_) {
      case ServiceWorkerUpdatedScriptLoader::WriterState::kNotStarted:
        NOTREACHED()
            << "Response header should be received before OnComplete()";
      case ServiceWorkerUpdatedScriptLoader::WriterState::kWriting:
        // Wait until it's written. OnWriteHeadersComplete() will call
        // Finish().
        return;
      case ServiceWorkerUpdatedScriptLoader::WriterState::kCompleted:
        CHECK(!network_consumer_.is_valid(), base::NotFatalUntil::M159);
        // Compare the cached data with an empty data to notify |cache_writer_|
        // of the end of the comparison.
        CompareData(/*pending_buffer=*/nullptr,
                    /*bytes_available=*/base::ByteSize(0));
        break;
    }
  }

  // Response body exists.
  if (previous_loader_state ==
      ServiceWorkerUpdatedScriptLoader::LoaderState::kLoadingBody) {
    switch (body_writer_state_) {
      case ServiceWorkerUpdatedScriptLoader::WriterState::kNotStarted:
        CHECK_EQ(header_writer_state_,
                 ServiceWorkerUpdatedScriptLoader::WriterState::kWriting,
                 base::NotFatalUntil::M159);
        return;
      case ServiceWorkerUpdatedScriptLoader::WriterState::kWriting:
        CHECK_EQ(header_writer_state_,
                 ServiceWorkerUpdatedScriptLoader::WriterState::kCompleted,
                 base::NotFatalUntil::M159);
        // Still reading the body from the network. Update checking will
        // complete when all the body is read or any difference is found.
        return;
      case ServiceWorkerUpdatedScriptLoader::WriterState::kCompleted:
        CHECK_EQ(header_writer_state_,
                 ServiceWorkerUpdatedScriptLoader::WriterState::kCompleted,
                 base::NotFatalUntil::M159);
        // Pass empty data to notify |cache_writer_| that comparison is
        // finished.
        CompareData(/*pending_buffer=*/nullptr,
                    /*bytes_available=*/base::ByteSize(0));
        return;
    }
  }
}

// static
const char* ServiceWorkerSingleScriptUpdateChecker::ResultToString(
    Result result) {
  switch (result) {
    case Result::kNotCompared:
      return "Not compared";
    case Result::kFailed:
      return "Failed";
    case Result::kIdentical:
      return "Identical";
    case Result::kDifferent:
      return "Different";
  }
}

network::mojom::URLResponseHeadPtr
ServiceWorkerSingleScriptUpdateChecker::TakeResponseHead() {
  return cache_writer_ ? cache_writer_->TakeResponseHeadToWrite() : nullptr;
}

void ServiceWorkerSingleScriptUpdateChecker::FlushRemotesForTesting() {
  if (cache_writer_) {
    cache_writer_->FlushRemotesForTesting();  // IN-TEST
  }
}

//------------------------------------------------------------------------------

void ServiceWorkerSingleScriptUpdateChecker::WriteHeaders(
    network::mojom::URLResponseHeadPtr response_head) {
  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerSingleScriptUpdateChecker::WriteHeaders",
              perfetto::Flow::FromPointer(this));

  CHECK_EQ(header_writer_state_,
           ServiceWorkerUpdatedScriptLoader::WriterState::kNotStarted,
           base::NotFatalUntil::M159);
  header_writer_state_ =
      ServiceWorkerUpdatedScriptLoader::WriterState::kWriting;

  // Pass the header to the cache_writer_. This is written to the storage when
  // the body had changes.
  cache_writer_->MaybeWriteHeaders(
      std::move(response_head),
      base::BindOnce(
          &ServiceWorkerSingleScriptUpdateChecker::OnWriteHeadersComplete,
          weak_factory_.GetWeakPtr()));
}

void ServiceWorkerSingleScriptUpdateChecker::OnWriteHeadersComplete(
    net::Error error) {
  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerSingleScriptUpdateChecker::OnWriteHeadersComplete",
              perfetto::Flow::FromPointer(this), "error", error);

  CHECK_EQ(header_writer_state_,
           ServiceWorkerUpdatedScriptLoader::WriterState::kWriting,
           base::NotFatalUntil::M159);
  CHECK_NE(error, net::ERR_IO_PENDING, base::NotFatalUntil::M159);
  header_writer_state_ =
      ServiceWorkerUpdatedScriptLoader::WriterState::kCompleted;
  if (error != net::OK) {
    // This error means the cache writer failed to read script header from
    // storage.
    Fail(blink::ServiceWorkerStatusCode::kErrorDiskCache,
         ServiceWorkerConsts::kDatabaseErrorMessage,
         network::URLLoaderCompletionStatus(error));
    return;
  }

  MaybeStartNetworkConsumerHandleWatcher();
}

void ServiceWorkerSingleScriptUpdateChecker::
    MaybeStartNetworkConsumerHandleWatcher() {
  if (network_loader_state_ ==
      ServiceWorkerUpdatedScriptLoader::LoaderState::kLoadingHeader) {
    TRACE_EVENT("ServiceWorker",
                "ServiceWorkerSingleScriptUpdateChecker::"
                "MaybeStartNetworkConsumerHandleWatcher",
                perfetto::Flow::FromPointer(this), "state",
                "wait for the body");

    // OnReceiveResponse() or OnComplete() will continue the sequence.
    return;
  }
  if (header_writer_state_ !=
      ServiceWorkerUpdatedScriptLoader::WriterState::kCompleted) {
    TRACE_EVENT("ServiceWorker",
                "ServiceWorkerSingleScriptUpdateChecker::"
                "MaybeStartNetworkConsumerHandleWatcher",
                perfetto::Flow::FromPointer(this), "state",
                "wait for writing header");

    CHECK_EQ(header_writer_state_,
             ServiceWorkerUpdatedScriptLoader::WriterState::kWriting,
             base::NotFatalUntil::M159);
    // OnWriteHeadersComplete() will continue the sequence.
    return;
  }

  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerSingleScriptUpdateChecker::"
              "MaybeStartNetworkConsumerHandleWatcher",
              perfetto::Flow::FromPointer(this), "state", "start loading body");

  CHECK_EQ(body_writer_state_,
           ServiceWorkerUpdatedScriptLoader::WriterState::kNotStarted,
           base::NotFatalUntil::M159);
  body_writer_state_ = ServiceWorkerUpdatedScriptLoader::WriterState::kWriting;

  network_watcher_.Watch(
      network_consumer_.get(),
      MOJO_HANDLE_SIGNAL_READABLE | MOJO_HANDLE_SIGNAL_PEER_CLOSED,
      MOJO_TRIGGER_CONDITION_SIGNALS_SATISFIED,
      base::BindRepeating(
          &ServiceWorkerSingleScriptUpdateChecker::OnNetworkDataAvailable,
          weak_factory_.GetWeakPtr()));
  network_watcher_.ArmOrNotify();
}

void ServiceWorkerSingleScriptUpdateChecker::OnNetworkDataAvailable(
    MojoResult,
    const mojo::HandleSignalsState& state) {
  CHECK_EQ(header_writer_state_,
           ServiceWorkerUpdatedScriptLoader::WriterState::kCompleted,
           base::NotFatalUntil::M159);
  CHECK(network_consumer_.is_valid(), base::NotFatalUntil::M159);
  scoped_refptr<network::MojoToNetPendingBuffer> pending_buffer;
  MojoResult result = network::MojoToNetPendingBuffer::BeginRead(
      &network_consumer_, &pending_buffer);

  const base::ByteSize bytes_available(pending_buffer ? pending_buffer->size()
                                                      : 0);
  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerSingleScriptUpdateChecker::OnNetworkDataAvailable",
              perfetto::Flow::FromPointer(this), "result", result,
              "bytes_available", bytes_available.InBytes());

  switch (result) {
    case MOJO_RESULT_OK:
      CompareData(std::move(pending_buffer), bytes_available);
      return;
    case MOJO_RESULT_FAILED_PRECONDITION:
      body_writer_state_ =
          ServiceWorkerUpdatedScriptLoader::WriterState::kCompleted;
      // Closed by peer. This indicates all the data from the network service
      // are read or there is an error. In the error case, the reason is
      // notified via OnComplete().
      if (network_loader_state_ ==
          ServiceWorkerUpdatedScriptLoader::LoaderState::kCompleted) {
        // Compare the cached data with an empty data to notify |cache_writer_|
        // the end of the comparison.
        CompareData(/*pending_buffer=*/nullptr,
                    /*bytes_available=*/base::ByteSize(0));
      }
      return;
    case MOJO_RESULT_SHOULD_WAIT:
      network_watcher_.ArmOrNotify();
      return;
  }
  NOTREACHED() << static_cast<int>(result);
}

// |pending_buffer| is a buffer keeping a Mojo data pipe which is going to be
// read by a cache writer. It should be kept alive until the read is done. It's
// nullptr when there is no data to be read, and that means the body from the
// network reaches the end. In that case, |bytes_to_compare| is zero.
void ServiceWorkerSingleScriptUpdateChecker::CompareData(
    scoped_refptr<network::MojoToNetPendingBuffer> pending_buffer,
    base::ByteSize bytes_to_compare) {
  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerSingleScriptUpdateChecker::CompareData",
              perfetto::Flow::FromPointer(this));

  CHECK(pending_buffer || bytes_to_compare.is_zero(),
        base::NotFatalUntil::M159);
  auto buffer = base::MakeRefCounted<WrappedIOBuffer>(UNSAFE_BUFFERS(
      base::span(pending_buffer ? pending_buffer->buffer() : nullptr,
                 pending_buffer ? pending_buffer->size() : 0)));

  // Compare the network data and the stored data.
  cache_writer_->MaybeWriteData(
      buffer.get(), bytes_to_compare.InBytes(),
      base::BindOnce(
          &ServiceWorkerSingleScriptUpdateChecker::OnCompareDataComplete,
          weak_factory_.GetWeakPtr(), pending_buffer, bytes_to_compare));
}

// |pending_buffer| is a buffer passed from CompareData(). Please refer to the
// comment on CompareData(). |error| is the result of the comparison done by the
// cache writer (which is actually reading and not yet writing to the cache,
// since it's in the comparison phase). It's net::OK when the body from the
// network and from the disk cache are the same, net::ERR_IO_PENDING if it
// detects a change in the script, or other error code if something went wrong
// reading from the disk cache.
void ServiceWorkerSingleScriptUpdateChecker::OnCompareDataComplete(
    scoped_refptr<network::MojoToNetPendingBuffer> pending_buffer,
    base::ByteSize bytes_written,
    net::Error error) {
  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerSingleScriptUpdateChecker::OnCompareDataComplete",
              perfetto::Flow::FromPointer(this), "error", error,
              "bytes_written", bytes_written.InBytes());

  CHECK(pending_buffer || bytes_written.is_zero(), base::NotFatalUntil::M159);

  if (cache_writer_->is_pausing()) {
    // |cache_writer_| can be pausing only when it finds difference between
    // stored body and network body.
    CHECK_EQ(error, net::ERR_IO_PENDING, base::NotFatalUntil::M159);
    auto paused_state = std::make_unique<PausedState>(
        std::move(cache_writer_), std::move(network_loader_),
        std::move(network_client_remote_), network_client_receiver_.Unbind(),
        std::move(pending_buffer), bytes_written, network_loader_state_,
        body_writer_state_);
    Succeed(Result::kDifferent, std::move(paused_state));
    return;
  }

  if (pending_buffer) {
    // We consumed |bytes_written| bytes of data from the network so call
    // CompleteRead(), regardless of what |error| is.
    pending_buffer->CompleteRead(bytes_written.InBytes());
    network_consumer_ = pending_buffer->ReleaseHandle();
  }

  if (error != net::OK) {
    // Something went wrong reading from the disk cache.
    Fail(blink::ServiceWorkerStatusCode::kErrorDiskCache,
         ServiceWorkerConsts::kDatabaseErrorMessage,
         network::URLLoaderCompletionStatus(error));
    return;
  }

  if (bytes_written.is_zero()) {
    // All data has been read. If we reach here without any error, the script
    // from the network was identical to the one in the disk cache.
    Succeed(Result::kIdentical, /*paused_state=*/nullptr);
    return;
  }

  network_watcher_.ArmOrNotify();
}

void ServiceWorkerSingleScriptUpdateChecker::Fail(
    blink::ServiceWorkerStatusCode status,
    const std::string& error_message,
    network::URLLoaderCompletionStatus network_status) {
  TRACE_EVENT("ServiceWorker", "ServiceWorkerSingleScriptUpdateChecker::Fail",
              perfetto::TerminatingFlow::FromPointer(this), "status",
              blink::ServiceWorkerStatusToString(status), "error_message",
              error_message);

  Finish(Result::kFailed,
         /*paused_state=*/nullptr,
         std::make_unique<FailureInfo>(status, error_message,
                                       std::move(network_status)),
         /*sha256_checksum=*/std::nullopt);
}

void ServiceWorkerSingleScriptUpdateChecker::Succeed(
    Result result,
    std::unique_ptr<PausedState> paused_state) {
  TRACE_EVENT("ServiceWorker",
              "ServiceWorkerSingleScriptUpdateChecker::Succeed",
              perfetto::TerminatingFlow::FromPointer(this), "result",
              ResultToString(result));
  CHECK_NE(result, Result::kFailed, base::NotFatalUntil::M159);

  // Get calculated sha256 checksum when below conditions are both satisfied:
  // 1: |script_checksum_update_option_| is kForceUpdate.
  // 2: |result| is kIdentical.
  //
  // When the result is kDifferent, |cache_writer_| doesn't scan all the data
  // and it can be pausing. In this case, the finalized checksum is still not
  // available here, and that will be handled in
  // ServiceWorkerUpdatedScriptLoader.
  std::optional<std::string> sha256_checksum;
  if (script_checksum_update_option_ ==
          ScriptChecksumUpdateOption::kForceUpdate &&
      result == Result::kIdentical) {
    CHECK(cache_writer_, base::NotFatalUntil::M159);
    CHECK_EQ(cache_writer_->checksum_update_timing(),
             ServiceWorkerCacheWriter::ChecksumUpdateTiming::kAlways,
             base::NotFatalUntil::M159);
    sha256_checksum = cache_writer_->GetSha256Checksum();
  }

  Finish(result, std::move(paused_state), /*failure_info=*/nullptr,
         sha256_checksum);
}

void ServiceWorkerSingleScriptUpdateChecker::Finish(
    Result result,
    std::unique_ptr<PausedState> paused_state,
    std::unique_ptr<FailureInfo> failure_info,
    const std::optional<std::string>& sha256_checksum) {
  network_watcher_.Cancel();
  if (Result::kDifferent == result) {
    CHECK(paused_state, base::NotFatalUntil::M159);
    // When the result if kDifferent, the checksum will be handled by
    // ServiceWorkerUpdatedScriptLoader.
    std::move(callback_).Run(script_url_, result, nullptr,
                             std::move(paused_state),
                             /*sha256_checksum=*/std::nullopt);
    return;
  }

  network_loader_.reset();
  network_client_receiver_.reset();
  network_consumer_.reset();
  std::move(callback_).Run(script_url_, result, std::move(failure_info),
                           nullptr, sha256_checksum);
}

ServiceWorkerSingleScriptUpdateChecker::PausedState::PausedState(
    std::unique_ptr<ServiceWorkerCacheWriter> cache_writer,
    std::unique_ptr<blink::ThrottlingURLLoader> network_loader,
    mojo::Remote<network::mojom::URLLoaderClient> network_client_remote,
    mojo::PendingReceiver<network::mojom::URLLoaderClient>
        network_client_receiver,
    scoped_refptr<network::MojoToNetPendingBuffer> pending_network_buffer,
    base::ByteSize consumed_bytes,
    ServiceWorkerUpdatedScriptLoader::LoaderState network_loader_state,
    ServiceWorkerUpdatedScriptLoader::WriterState body_writer_state)
    : cache_writer(std::move(cache_writer)),
      network_loader(std::move(network_loader)),
      network_client_remote(std::move(network_client_remote)),
      network_client_receiver(std::move(network_client_receiver)),
      pending_network_buffer(std::move(pending_network_buffer)),
      consumed_bytes(consumed_bytes),
      network_loader_state(network_loader_state),
      body_writer_state(body_writer_state) {}

ServiceWorkerSingleScriptUpdateChecker::PausedState::~PausedState() = default;

ServiceWorkerSingleScriptUpdateChecker::FailureInfo::FailureInfo(
    blink::ServiceWorkerStatusCode status,
    const std::string& error_message,
    network::URLLoaderCompletionStatus network_status)
    : status(status),
      error_message(error_message),
      network_status(network_status) {}

ServiceWorkerSingleScriptUpdateChecker::FailureInfo::~FailureInfo() = default;

}  // namespace content
