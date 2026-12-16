// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/services/resource_broker/proxy_url_loader_factory.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/containers/fixed_flat_set.h"
#include "base/functional/bind.h"
#include "base/hash/hash.h"
#include "base/memory/raw_ref.h"
#include "base/strings/string_util.h"
#include "base/unguessable_token.h"
#include "content/services/resource_broker/body_pump.h"
#include "content/services/resource_broker/eligibility_evaluator.h"
#include "content/services/resource_broker/observation_record.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "net/base/net_errors.h"
#include "net/http/http_request_headers.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/loading_params.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/early_hints.mojom.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/url_loader.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "third_party/blink/public/common/mime_util/mime_util.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace content {

namespace {

MimeFamily ClassifyMimeFamily(network::mojom::RequestDestination destination,
                              std::string_view mime_type) {
  static constexpr auto kLegacyFontMimeTypes =
      base::MakeFixedFlatSet<std::string_view>({
          "application/font-sfnt",
          "application/font-woff",
          "application/font-woff2",
          "application/vnd.ms-fontobject",
          "application/x-font-opentype",
          "application/x-font-truetype",
          "application/x-font-ttf",
          "application/x-font-woff",
      });

  const std::string lower = base::ToLowerASCII(mime_type);
  if (lower.starts_with("image/")) {
    return MimeFamily::kImage;
  }
  if (lower.starts_with("font/") || kLegacyFontMimeTypes.contains(lower)) {
    return MimeFamily::kFont;
  }
  if (lower == "text/css") {
    return MimeFamily::kCss;
  }
  if (blink::IsSupportedJavascriptMimeType(lower)) {
    return MimeFamily::kScript;
  }
  // Only fall back to `destination` when the MIME type is missing or generic so
  // explicit non-matching types (for example `text/html` error pages returned
  // for a script or image) stay `kOther`.
  if (!lower.empty() && lower != "application/octet-stream" &&
      lower != "text/plain") {
    return MimeFamily::kOther;
  }
  switch (destination) {
    case network::mojom::RequestDestination::kImage:
      return MimeFamily::kImage;
    case network::mojom::RequestDestination::kFont:
      return MimeFamily::kFont;
    case network::mojom::RequestDestination::kStyle:
      return MimeFamily::kCss;
    case network::mojom::RequestDestination::kScript:
    case network::mojom::RequestDestination::kWorker:
    case network::mojom::RequestDestination::kSharedWorker:
    case network::mojom::RequestDestination::kServiceWorker:
    case network::mojom::RequestDestination::kAudioWorklet:
    case network::mojom::RequestDestination::kPaintWorklet:
      return MimeFamily::kScript;
    default:
      return MimeFamily::kOther;
  }
}

uint64_t HashUrlWithoutFragment(const GURL& url) {
  if (!url.is_valid()) {
    return 0;
  }
  return url.has_ref() ? base::FastHash(url.GetWithoutRef().spec())
                       : base::FastHash(url.spec());
}

}  // namespace

// Relays one load's `URLLoaderClient` messages from the network service to the
// renderer, streaming GET bodies through a `BodyPump` when the response passes
// head eligibility. Owned by `factory_`, which deletes it via `OnLoadDone()`
// when the load completes or either side disconnects.
class ProxyURLLoaderFactory::LoadInstance
    : public network::mojom::URLLoaderClient {
 public:
  // `factory` must be non-null and outlive `this`.
  LoadInstance(ProxyURLLoaderFactory* factory,
               mojo::PendingRemote<network::mojom::URLLoaderClient> client,
               const network::ResourceRequest& request)
      : factory_(CHECK_DEREF(factory)),
        client_(std::move(client)),
        destination_(request.destination),
        is_get_method_(request.method == net::HttpRequestHeaders::kGetMethod),
        has_authorization_header_(
            request.headers.HasHeader(
                net::HttpRequestHeaders::kAuthorization) ||
            request.cors_exempt_headers.HasHeader(
                net::HttpRequestHeaders::kAuthorization)),
        current_url_(request.url) {
    CHECK(client_.is_bound());
    client_.set_disconnect_handler(
        base::BindOnce(&LoadInstance::Done, base::Unretained(this)));
  }

  LoadInstance(const LoadInstance&) = delete;
  LoadInstance& operator=(const LoadInstance&) = delete;

  ~LoadInstance() override { ResetPump(); }

  mojo::PendingRemote<network::mojom::URLLoaderClient>
  BindNewPipeAndPassRemote() {
    mojo::PendingRemote<network::mojom::URLLoaderClient> remote =
        receiver_.BindNewPipeAndPassRemote();
    receiver_.set_disconnect_handler(
        base::BindOnce(&LoadInstance::Done, base::Unretained(this)));
    return remote;
  }

  // network::mojom::URLLoaderClient:
  void OnReceiveEarlyHints(network::mojom::EarlyHintsPtr early_hints) override {
    client_->OnReceiveEarlyHints(std::move(early_hints));
  }

  void OnReceiveResponse(
      network::mojom::URLResponseHeadPtr head,
      mojo::ScopedDataPipeConsumerHandle body,
      std::optional<mojo_base::BigBuffer> cached_metadata) override {
    if (received_response_) {
      receiver_.ReportBadMessage("Duplicate OnReceiveResponse");
      Done();
      return;
    }
    received_response_ = true;

    // Only pump GET responses that pass head eligibility, are already
    // content-decoded, and fit within the per-factory active-pump budget. When
    // `kRendererSideContentDecoding` leaves compressed bytes on the pipe
    // (`client_side_content_decoding_types` is non-empty), skip pumping so
    // compressed wire sizes are not mixed with decoded sizes. Responses below
    // `kMinEligibleBodySize` are still pumped because `Content-Length` is
    // optional and reflects wire size rather than decoded size, and
    // `ObservationTable` records `kBelowMinSize` observations.
    if (!is_get_method_ || !body.is_valid() ||
        factory_->active_pumps_ >= kMaxActivePumps ||
        !head->client_side_content_decoding_types.empty() ||
        EvaluateHeadEligibility(*head, has_authorization_header_) !=
            kEligible) {
      client_->OnReceiveResponse(std::move(head), std::move(body),
                                 std::move(cached_metadata));
      return;
    }

    // `kDefaultSizeOnly` (512 KiB) matches `BodyPump::kMaxBytesPerTurn` while
    // avoiding 2 MiB allocations per in-flight load across renderers.
    const uint32_t pipe_capacity = network::GetDataPipeDefaultAllocationSize(
        network::DataPipeAllocationSize::kDefaultSizeOnly);
    mojo::ScopedDataPipeProducerHandle producer;
    mojo::ScopedDataPipeConsumerHandle consumer;
    if (mojo::CreateDataPipe(pipe_capacity, producer, consumer) !=
        MOJO_RESULT_OK) {
      client_->OnReceiveResponse(std::move(head), std::move(body),
                                 std::move(cached_metadata));
      return;
    }

    mime_family_ = ClassifyMimeFamily(destination_, head->mime_type);
    was_fetched_via_cache_ = head->was_fetched_via_cache;
    client_->OnReceiveResponse(std::move(head), std::move(consumer),
                               std::move(cached_metadata));

    body_pump_ = std::make_unique<resource_broker::BodyPump>(
        std::move(body), std::move(producer),
        base::BindOnce(&LoadInstance::OnPumpComplete, base::Unretained(this)));
    ++factory_->active_pumps_;
    // May synchronously invoke `OnPumpComplete()` and delete `this`. Do not
    // access members after this call.
    body_pump_->Start();
  }

  void OnReceiveRedirect(const net::RedirectInfo& redirect_info,
                         network::mojom::URLResponseHeadPtr head) override {
    if (received_response_) {
      receiver_.ReportBadMessage("OnReceiveRedirect after OnReceiveResponse");
      Done();
      return;
    }
    // Mirrors Blink's `ResourceLoader::WillFollowRedirect()`, which strips
    // `Authorization` via `removed_headers` on cross-origin redirects. Because
    // `FollowRedirect()` goes straight to `upstream_`, throttle header edits or
    // URL rewrites are not visible here. Phase 1 must not rely on this inferred
    // state for security decisions.
    if (!url::IsSameOriginWith(current_url_, redirect_info.new_url)) {
      has_authorization_header_ = false;
    }
    if (!redirect_info.new_method.empty()) {
      is_get_method_ =
          redirect_info.new_method == net::HttpRequestHeaders::kGetMethod;
    }
    current_url_ = redirect_info.new_url;
    client_->OnReceiveRedirect(redirect_info, std::move(head));
  }

  void OnUploadProgress(int64_t current_position,
                        int64_t total_size,
                        OnUploadProgressCallback ack_callback) override {
    client_->OnUploadProgress(
        current_position, total_size,
        mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(ack_callback)));
  }

  void OnTransferSizeUpdated(int32_t transfer_size_diff) override {
    client_->OnTransferSizeUpdated(transfer_size_diff);
  }

  void OnComplete(const network::URLLoaderCompletionStatus& status) override {
    // `OnComplete()` is the final upstream message. Unbind `receiver_` now so
    // upstream closing its remote while `body_pump_` drains does not abort the
    // load, and no duplicate messages can arrive.
    receiver_.reset();
    if (status.error_code != net::OK) {
      // Relay upstream errors immediately without waiting for `body_pump_` to
      // drain, matching direct loads when the renderer is not reading the body.
      // Any upstream bytes not yet copied into the downstream pipe are dropped,
      // matching `ResourceLoader::HandleError()` aborting the body pipe.
      ResetPump();
      client_->OnComplete(status);
      Done();
      return;
    }
    completion_status_ = status;
    MaybeComplete();
  }

 private:
  void ResetPump() {
    if (body_pump_) {
      body_pump_.reset();
      CHECK_GT(factory_->active_pumps_, 0u);
      --factory_->active_pumps_;
    }
  }

  void OnPumpComplete(const resource_broker::BodyPump::Result& result) {
    // Copy `result` before `ResetPump()` destroys `body_pump_`.
    pump_result_ = result;
    ResetPump();

    if (pump_result_->net_error != net::OK &&
        pump_result_->net_error != net::ERR_ABORTED) {
      // `ERR_ABORTED` means the renderer closed its consumer pipe, which
      // `BodyPump` propagates upstream by closing its consumer handle. Any
      // other pump error means the body could not be delivered: fail the
      // client immediately if upstream has not completed yet, or overwrite
      // `error_code` on the buffered status while preserving its byte-count
      // fields.
      if (!completion_status_) {
        client_->OnComplete(
            network::URLLoaderCompletionStatus(pump_result_->net_error));
        Done();
        return;
      }
      CHECK_EQ(completion_status_->error_code, net::OK);
      completion_status_->error_code = pump_result_->net_error;
    }
    MaybeComplete();
  }

  // Holds successful `OnComplete()` messages until the pump finishes draining,
  // and only records an observation when both the pump and the upstream loader
  // succeeded.
  void MaybeComplete() {
    if (!completion_status_ || body_pump_) {
      return;
    }
    if (pump_result_ && pump_result_->net_error == net::OK &&
        completion_status_->error_code == net::OK) {
      RecordObservation(*pump_result_);
    }
    client_->OnComplete(*completion_status_);
    Done();
  }

  void RecordObservation(const resource_broker::BodyPump::Result& result) {
    ObservationRecord record;
    record.body_hash = result.body_hash;
    record.body_size = result.body_size;
    record.destination = destination_;
    record.mime_family = mime_family_;
    record.partition_key = factory_->partition_key_;
    record.url_hash = HashUrlWithoutFragment(current_url_);
    record.ineligibility_reasons = EvaluateBodyEligibility(result.body_size);
    record.renderer_process_id = factory_->renderer_process_id_;
    record.pump_duration = result.duration;
    record.pump_cpu_time = result.pump_cpu_time;
    record.response_source = was_fetched_via_cache_ ? ResponseSource::kCache
                                                    : ResponseSource::kNetwork;
    factory_->observation_callback_.Run(std::move(record));
  }

  // Deletes `this`. Do not access members after this call.
  void Done() { factory_->OnLoadDone(this); }

  const raw_ref<ProxyURLLoaderFactory> factory_;
  mojo::Remote<network::mojom::URLLoaderClient> client_;
  mojo::Receiver<network::mojom::URLLoaderClient> receiver_{this};

  const network::mojom::RequestDestination destination_;
  bool is_get_method_;
  bool has_authorization_header_;
  GURL current_url_;

  bool received_response_ = false;
  MimeFamily mime_family_ = MimeFamily::kOther;
  bool was_fetched_via_cache_ = false;
  std::unique_ptr<resource_broker::BodyPump> body_pump_;
  std::optional<resource_broker::BodyPump::Result> pump_result_;
  std::optional<network::URLLoaderCompletionStatus> completion_status_;
};

ProxyURLLoaderFactory::ProxyURLLoaderFactory(
    mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver,
    mojo::PendingRemote<network::mojom::URLLoaderFactory> upstream,
    const base::UnguessableToken& partition_key,
    int32_t renderer_process_id,
    ObservationCallback observation_callback,
    DisconnectCallback disconnect_callback)
    : upstream_(std::move(upstream)),
      partition_key_(partition_key),
      renderer_process_id_(renderer_process_id),
      observation_callback_(std::move(observation_callback)),
      disconnect_callback_(std::move(disconnect_callback)) {
  CHECK(receiver.is_valid());
  CHECK(upstream_.is_bound());
  CHECK(!partition_key_.is_empty());
  CHECK(observation_callback_);
  CHECK(disconnect_callback_);
  receivers_.Add(this, std::move(receiver));
  receivers_.set_disconnect_handler(base::BindRepeating(
      &ProxyURLLoaderFactory::OnReceiverDisconnected, base::Unretained(this)));
  upstream_.set_disconnect_handler(base::BindOnce(
      &ProxyURLLoaderFactory::OnUpstreamDisconnected, base::Unretained(this)));
}

ProxyURLLoaderFactory::~ProxyURLLoaderFactory() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  loads_.clear();
  CHECK_EQ(active_pumps_, 0u);
}

void ProxyURLLoaderFactory::CreateLoaderAndStart(
    mojo::PendingReceiver<network::mojom::URLLoader> loader,
    int32_t request_id,
    uint32_t options,
    const network::ResourceRequest& request,
    mojo::PendingRemote<network::mojom::URLLoaderClient> client,
    const net::MutableNetworkTrafficAnnotationTag& traffic_annotation) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(upstream_.is_bound());
  auto load = std::make_unique<LoadInstance>(this, std::move(client), request);
  mojo::PendingRemote<network::mojom::URLLoaderClient> proxy_client =
      load->BindNewPipeAndPassRemote();
  loads_.insert(std::move(load));
  upstream_->CreateLoaderAndStart(std::move(loader), request_id, options,
                                  request, std::move(proxy_client),
                                  traffic_annotation);
}

void ProxyURLLoaderFactory::Clone(
    mojo::PendingReceiver<network::mojom::URLLoaderFactory> receiver) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(upstream_.is_bound());
  receivers_.Add(this, std::move(receiver));
}

void ProxyURLLoaderFactory::OnLoadDone(LoadInstance* load) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  auto it = loads_.find(load);
  CHECK(it != loads_.end());
  loads_.erase(it);
  MaybeNotifyDisconnected();
}

void ProxyURLLoaderFactory::OnReceiverDisconnected() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!receivers_.empty()) {
    return;
  }
  // Once the last factory receiver closes, no new loads can start. Existing
  // loads keep their own pipes and finish independently.
  upstream_.reset();
  MaybeNotifyDisconnected();
}

void ProxyURLLoaderFactory::OnUpstreamDisconnected() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  // Closing all renderer receivers propagates the upstream disconnect to every
  // clone. Existing loads finish or fail on their own pipes.
  receivers_.Clear();
  upstream_.reset();
  MaybeNotifyDisconnected();
}

void ProxyURLLoaderFactory::MaybeNotifyDisconnected() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!receivers_.empty() || !loads_.empty() || !disconnect_callback_) {
    return;
  }
  // Deletes `this`. Do not access members after this call.
  std::move(disconnect_callback_).Run(this);
}

}  // namespace content
