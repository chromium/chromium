// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/net/network_impl.h"

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_map.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/threading/sequence_bound.h"
#include "base/timer/timer.h"
#include "build/branding_buildflags.h"
#include "components/update_client/net/network_chromium.h"
#include "components/update_client/net/resumable_file_writer.h"
#include "components/update_client/network.h"
#include "components/update_client/task_traits.h"
#include "net/base/is_potentially_trustworthy.h"
#include "net/base/load_flags.h"
#include "net/base/net_errors.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_byte_range.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "services/network/public/cpp/simple_url_loader_stream_consumer.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "services/network/public/mojom/url_loader_factory.mojom-forward.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "url/gurl.h"

#if BUILDFLAG(CHROME_FOR_TESTING)
#include "net/base/request_priority.h"
#endif

namespace update_client {

namespace {

const net::NetworkTrafficAnnotationTag traffic_annotation =
    net::DefineNetworkTrafficAnnotation("update_client", R"(
        semantics {
          sender: "Component Updater, Extension Updater, and Activity Reporter"
          description:
            "This network module is used by the component updater, extension "
            "updater, and activity reporter in Chrome. "
            "The component updater is responsible for updating code and data "
            "modules such as CrlSet, Origin Trials, etc. These modules "
            "are updated on cycles independent of the Chrome release tracks. "
            "It runs in the browser process and communicates with a set of "
            "servers using the Omaha protocol to find the latest versions of "
            "components, download them, and register them with the rest of "
            "Chrome. "
            "The extension updater works similarly, but it updates user "
            "extensions instead of Chrome components. "
            "The activity reporter uses this module to report active browser "
            "usage to the update server. "
          trigger: "Manual or automatic software updates."
          data:
            "Various OS and Chrome parameters such as version, bitness, "
            "release tracks, etc. The component and the extension ids are also "
            "present in both the request and the response from the servers. "
            "The URL that refers to a component CRX payload is obfuscated for "
            "most components."
          destination: GOOGLE_OWNED_SERVICE
          api_service_name: "update.googleapis.com"
        }
        policy {
          cookies_allowed: YES
          cookies_store: "user"
          setting: "This feature cannot be disabled."
          chrome_policy {
            ComponentUpdatesEnabled {
              policy_options {mode: MANDATORY}
              ComponentUpdatesEnabled: false
            }
          }
        })");

// Returns the string value of a header of the server response or an empty
// string if the header is not available. Only the first header is returned
// if multiple instances of the same header are present.
std::string GetStringHeader(const network::SimpleURLLoader* simple_url_loader,
                            const char* header_name) {
  CHECK(simple_url_loader);

  const auto* response_info = simple_url_loader->ResponseInfo();
  if (!response_info || !response_info->headers) {
    return {};
  }

  std::string header_value;
  return response_info->headers->EnumerateHeader(nullptr, header_name,
                                                 &header_value)
             ? header_value
             : std::string{};
}

// Returns the integral value of a header of the server response or -1 if
// if the header is not available or a conversion error has occurred.
int64_t GetInt64Header(const network::SimpleURLLoader* simple_url_loader,
                       const char* header_name) {
  CHECK(simple_url_loader);

  const auto* response_info = simple_url_loader->ResponseInfo();
  if (!response_info || !response_info->headers) {
    return -1;
  }

  return response_info->headers->GetInt64HeaderValue(header_name).value_or(-1);
}

// Returns an uncached GET request for `url` that sends cookies only if
// `cookie_predicate` allows it and `url` is potentially trustworthy.
std::unique_ptr<network::ResourceRequest> BuildDownloadResourceRequest(
    const GURL& url,
    const SendCookiesPredicate& cookie_predicate) {
  auto resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->url = url;
  resource_request->method = "GET";
#if BUILDFLAG(CHROME_FOR_TESTING)
  // Chrome for Testing disables component updates by default, but it can
  // optionally install required components prior to browser startup. In such
  // cases, we must bump the request priority to avoid a deadlock in
  // `ComponentUpdateService::EnsureRequiredComponentsReady()`.
  // If left at the default `net::IDLE` priority, download requests are not
  // serviced when Chrome creates a new user data directory from scratch (a
  // common scenario in test automation) and update progress gets stuck after
  // the first `OnEvent()` call with `ComponentState::kDownloading` state.
  resource_request->priority = net::LOW;
#endif
  resource_request->load_flags = net::LOAD_DISABLE_CACHE;
  if (!cookie_predicate.Run(url) || !net::IsUrlPotentiallyTrustworthy(url)) {
    resource_request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  } else {
    resource_request->site_for_cookies = net::SiteForCookies::FromUrl(url);
  }
  return resource_request;
}

// Returns the single `Content-Range` header value if present and unambiguous,
// or `std::nullopt` if missing or repeated/comma-separated.
std::optional<std::string_view> GetSingleContentRangeHeader(
    const net::HttpResponseHeaders& headers) {
  size_t iter = 0;
  std::optional<std::string_view> header =
      headers.EnumerateHeader(&iter, net::HttpResponseHeaders::kContentRange);
  if (!header ||
      headers.EnumerateHeader(&iter, net::HttpResponseHeaders::kContentRange)
          .has_value()) {
    return std::nullopt;
  }
  return header;
}

// Returns true if `headers` declares any non-identity `Content-Encoding`.
bool HasNonIdentityContentEncoding(const net::HttpResponseHeaders& headers) {
  size_t iter = 0;
  while (std::optional<std::string_view> encoding =
             headers.EnumerateHeader(&iter, "Content-Encoding")) {
    const std::string_view trimmed =
        base::TrimWhitespaceASCII(*encoding, base::TRIM_ALL);
    if (!trimmed.empty() &&
        !base::EqualsCaseInsensitiveASCII(trimmed, "identity")) {
      return true;
    }
  }
  return false;
}

// Parses `Content-Range: bytes */<length>` from a 416 response. Returns the
// non-negative complete representation length if present and valid.
std::optional<int64_t> ParseUnsatisfiedContentRangeLength(
    const net::HttpResponseHeaders& headers) {
  std::optional<std::string_view> header = GetSingleContentRangeHeader(headers);
  if (!header) {
    return std::nullopt;
  }
  const std::string_view value =
      base::TrimWhitespaceASCII(*header, base::TRIM_ALL);
  static constexpr std::string_view kPrefix = "bytes */";
  if (!base::StartsWith(value, kPrefix, base::CompareCase::INSENSITIVE_ASCII)) {
    return std::nullopt;
  }
  const std::string_view length_str = value.substr(kPrefix.size());
  if (length_str.empty()) {
    return std::nullopt;
  }
  for (char c : length_str) {
    if (!base::IsAsciiDigit(c)) {
      return std::nullopt;
    }
  }
  int64_t length = -1;
  if (!base::StringToInt64(length_str, &length)) {
    return std::nullopt;
  }
  return length;
}

}  // namespace

// Downloads one response for `DownloadToFileResumable()` and writes it to the
// file on a background sequence. Runs `complete_callback` once, after the file
// is closed, including after `Cancel()`, unless the fetcher is destroyed first.
class NetworkFetcherImpl::ResumableStreamDownloader
    : public network::SimpleURLLoaderStreamConsumer {
 public:
  ResumableStreamDownloader(
      std::unique_ptr<network::ResourceRequest> resource_request,
      const base::FilePath& file_path,
      int64_t initial_offset,
      ResponseStartedCallback response_started_callback,
      ProgressCallback progress_callback,
      DownloadToFileResumableCompleteCallback complete_callback);

  ResumableStreamDownloader(const ResumableStreamDownloader&) = delete;
  ResumableStreamDownloader& operator=(const ResumableStreamDownloader&) =
      delete;

  ~ResumableStreamDownloader() override;

  base::WeakPtr<ResumableStreamDownloader> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  void Start(network::mojom::URLLoaderFactory* url_loader_factory);
  void Cancel();

 private:
  void OnNoProgressTimeout();
  void OnResponseStarted(const GURL& final_url,
                         const network::mojom::URLResponseHead& response_head);
  void HandlePartialContentResponse(
      const network::mojom::URLResponseHead& response_head);
  void HandleRangeNotSatisfiableResponse(bool is_matching_416);
  void OnOpenDone(ResumableDownloadResult outcome);
  void OnVerify416LengthDone(ResumableDownloadResult outcome);
  void OnWriteChunkDone(base::OnceClosure resume,
                        ResumableDownloadResult outcome);
  void Finish(int net_error);
  void OnFlushAndCloseDone(ResumableDownloadResult file_outcome);

  // network::SimpleURLLoaderStreamConsumer:
  void OnDataReceived(std::string_view string_piece,
                      base::OnceClosure resume) override;
  void OnComplete(bool success) override;
  void OnRetry(base::OnceClosure start_retry) override;

  const int64_t initial_offset_;
  // Total and range lengths from a 206 `Content-Range`; checked while
  // streaming and on completion. Unset otherwise.
  std::optional<int64_t> expected_instance_length_;
  std::optional<int64_t> expected_range_length_;
  int64_t bytes_received_ = 0;
  ResponseStartedCallback response_started_callback_;
  ProgressCallback progress_callback_;
  DownloadToFileResumableCompleteCallback complete_callback_;
  base::SequenceBound<ResumableFileWriter> file_writer_;
  std::unique_ptr<network::SimpleURLLoader> simple_url_loader_;
  base::OneShotTimer no_progress_timer_;
  int64_t last_written_bytes_ = 0;
  // Set by `Finish()`; later loader and file events are ignored.
  bool finishing_ = false;
  bool invalidate_partial_file_ = false;
  // Net error passed to `Finish()`; `net::OK` means use the file outcome error.
  int pending_net_error_ = net::OK;
  base::WeakPtrFactory<ResumableStreamDownloader> weak_ptr_factory_{this};
};

NetworkFetcherImpl::ResumableStreamDownloader::ResumableStreamDownloader(
    std::unique_ptr<network::ResourceRequest> resource_request,
    const base::FilePath& file_path,
    int64_t initial_offset,
    ResponseStartedCallback response_started_callback,
    ProgressCallback progress_callback,
    DownloadToFileResumableCompleteCallback complete_callback)
    : initial_offset_(initial_offset),
      response_started_callback_(std::move(response_started_callback)),
      progress_callback_(std::move(progress_callback)),
      complete_callback_(std::move(complete_callback)),
      file_writer_(base::ThreadPool::CreateSequencedTaskRunner(kTaskTraits),
                   file_path),
      simple_url_loader_(
          network::SimpleURLLoader::Create(std::move(resource_request),
                                           traffic_annotation)) {}

NetworkFetcherImpl::ResumableStreamDownloader::~ResumableStreamDownloader() {
  if (!finishing_) {
    simple_url_loader_.reset();
    file_writer_
        .AsyncCall(base::IgnoreResult(&ResumableFileWriter::FlushAndClose))
        .WithArgs(ResumableFileWriter::CloseReason::kRequestFailed);
  }
}

void NetworkFetcherImpl::ResumableStreamDownloader::Start(
    network::mojom::URLLoaderFactory* url_loader_factory) {
  // Safe because `no_progress_timer_` is owned by `this`.
  no_progress_timer_.Start(
      FROM_HERE, NetworkFetcherImpl::kDownloadNoProgressTimeout,
      base::BindOnce(&ResumableStreamDownloader::OnNoProgressTimeout,
                     base::Unretained(this)));
  simple_url_loader_->SetOnResponseStartedCallback(
      base::BindOnce(&ResumableStreamDownloader::OnResponseStarted,
                     weak_ptr_factory_.GetWeakPtr()));
  simple_url_loader_->DownloadAsStream(url_loader_factory, this);
}

void NetworkFetcherImpl::ResumableStreamDownloader::Cancel() {
  Finish(net::ERR_ABORTED);
}

void NetworkFetcherImpl::ResumableStreamDownloader::OnNoProgressTimeout() {
  Finish(net::ERR_TIMED_OUT);
}

void NetworkFetcherImpl::ResumableStreamDownloader::OnResponseStarted(
    const GURL& /*final_url*/,
    const network::mojom::URLResponseHead& response_head) {
  if (no_progress_timer_.IsRunning()) {
    no_progress_timer_.Reset();
  }
  const int response_code =
      response_head.headers ? response_head.headers->response_code() : -1;
  const bool is_matching_416 =
      response_code == net::HTTP_REQUESTED_RANGE_NOT_SATISFIABLE &&
      initial_offset_ > 0 && response_head.headers &&
      ParseUnsatisfiedContentRangeLength(*response_head.headers) ==
          initial_offset_;
  base::WeakPtr<ResumableStreamDownloader> self =
      weak_ptr_factory_.GetWeakPtr();
  std::move(response_started_callback_)
      .Run(response_code, is_matching_416 ? 0 : response_head.content_length);
  // Running the callback may delete `this`.
  if (!self || finishing_) {
    return;
  }

  if (response_code == net::HTTP_PARTIAL_CONTENT) {
    HandlePartialContentResponse(response_head);
  } else if (response_code == net::HTTP_OK) {
    file_writer_.AsyncCall(&ResumableFileWriter::OpenForTruncate)
        .Then(base::BindOnce(&ResumableStreamDownloader::OnOpenDone,
                             weak_ptr_factory_.GetWeakPtr()));
  } else if (response_code == net::HTTP_REQUESTED_RANGE_NOT_SATISFIABLE) {
    HandleRangeNotSatisfiableResponse(is_matching_416);
  } else if (response_code / 100 == 2 || response_code == -1) {
    // Non-2xx status codes other than 416 are left for `SimpleURLLoader` to
    // fail with `ERR_HTTP_RESPONSE_CODE_FAILURE` while preserving the partial
    // file. Reject unexpected 2xx codes and headerless (-1) responses
    // explicitly because `SimpleURLLoader` treats them as 200 OK.
    Finish(net::ERR_HTTP_RESPONSE_CODE_FAILURE);
  }
}

void NetworkFetcherImpl::ResumableStreamDownloader::
    HandlePartialContentResponse(
        const network::mojom::URLResponseHead& response_head) {
  int64_t first_byte = -1;
  int64_t last_byte = -1;
  int64_t instance_length = -1;
  // `GetContentRangeFor206()` requires a numeric instance length and
  // rejects `bytes N-M/*`. Invalidating makes the caller restart from byte
  // 0, which is safe.
  if (initial_offset_ <= 0 || !response_head.headers ||
      !GetSingleContentRangeHeader(*response_head.headers).has_value() ||
      HasNonIdentityContentEncoding(*response_head.headers) ||
      !response_head.headers->GetContentRangeFor206(&first_byte, &last_byte,
                                                    &instance_length) ||
      first_byte != initial_offset_) {
    invalidate_partial_file_ = true;
    Finish(net::ERR_INVALID_RESPONSE);
    return;
  }
  const int64_t expected_range_length = last_byte - first_byte + 1;
  if (response_head.content_length >= 0 &&
      response_head.content_length != expected_range_length) {
    invalidate_partial_file_ = true;
    Finish(net::ERR_INVALID_RESPONSE);
    return;
  }
  expected_instance_length_ = instance_length;
  expected_range_length_ = expected_range_length;
  file_writer_.AsyncCall(&ResumableFileWriter::OpenForAppend)
      .WithArgs(initial_offset_)
      .Then(base::BindOnce(&ResumableStreamDownloader::OnOpenDone,
                           weak_ptr_factory_.GetWeakPtr()));
}

void NetworkFetcherImpl::ResumableStreamDownloader::
    HandleRangeNotSatisfiableResponse(bool is_matching_416) {
  if (is_matching_416) {
    no_progress_timer_.Stop();
    simple_url_loader_.reset();
    file_writer_.AsyncCall(&ResumableFileWriter::VerifyFileLength)
        .WithArgs(initial_offset_)
        .Then(base::BindOnce(&ResumableStreamDownloader::OnVerify416LengthDone,
                             weak_ptr_factory_.GetWeakPtr()));
  } else {
    invalidate_partial_file_ = true;
    Finish(net::ERR_HTTP_RESPONSE_CODE_FAILURE);
  }
}

void NetworkFetcherImpl::ResumableStreamDownloader::OnDataReceived(
    std::string_view string_piece,
    base::OnceClosure resume) {
  if (finishing_) {
    return;
  }
  if (expected_range_length_.has_value()) {
    if (uint64_t{string_piece.size()} >
        base::checked_cast<uint64_t>(*expected_range_length_ -
                                     bytes_received_)) {
      invalidate_partial_file_ = true;
      Finish(net::ERR_INVALID_RESPONSE);
      return;
    }
    bytes_received_ += base::checked_cast<int64_t>(string_piece.size());
  }
  if (!string_piece.empty() && no_progress_timer_.IsRunning()) {
    no_progress_timer_.Reset();
  }
  file_writer_.AsyncCall(&ResumableFileWriter::WriteChunk)
      .WithArgs(std::string(string_piece))
      .Then(base::BindOnce(&ResumableStreamDownloader::OnWriteChunkDone,
                           weak_ptr_factory_.GetWeakPtr(), std::move(resume)));
}

void NetworkFetcherImpl::ResumableStreamDownloader::OnComplete(
    bool /*success*/) {
  if (!finishing_) {
    Finish(simple_url_loader_->NetError());
  }
}

void NetworkFetcherImpl::ResumableStreamDownloader::OnRetry(
    base::OnceClosure /*start_retry*/) {
  // Retries are not enabled on `simple_url_loader_` for resumable streams.
  NOTREACHED();
}

void NetworkFetcherImpl::ResumableStreamDownloader::OnOpenDone(
    ResumableDownloadResult outcome) {
  if (finishing_ || outcome.net_error == net::OK) {
    return;
  }
  invalidate_partial_file_ |= outcome.invalidate_partial_file;
  Finish(outcome.net_error);
}

void NetworkFetcherImpl::ResumableStreamDownloader::OnVerify416LengthDone(
    ResumableDownloadResult outcome) {
  if (finishing_) {
    return;
  }
  invalidate_partial_file_ |= outcome.invalidate_partial_file;
  Finish(outcome.net_error);
}

void NetworkFetcherImpl::ResumableStreamDownloader::OnWriteChunkDone(
    base::OnceClosure resume,
    ResumableDownloadResult outcome) {
  if (finishing_) {
    return;
  }
  if (outcome.net_error != net::OK) {
    invalidate_partial_file_ |= outcome.invalidate_partial_file;
    Finish(outcome.net_error);
    return;
  }
  if (outcome.content_size > last_written_bytes_) {
    last_written_bytes_ = outcome.content_size;
    if (no_progress_timer_.IsRunning()) {
      no_progress_timer_.Reset();
    }
  }
  base::WeakPtr<ResumableStreamDownloader> self =
      weak_ptr_factory_.GetWeakPtr();
  ProgressCallback progress_callback = progress_callback_;
  progress_callback.Run(outcome.content_size);
  // Running the callback may delete `this`.
  if (!self || finishing_) {
    return;
  }
  std::move(resume).Run();
}

void NetworkFetcherImpl::ResumableStreamDownloader::Finish(int net_error) {
  if (finishing_) {
    return;
  }
  finishing_ = true;
  no_progress_timer_.Stop();
  pending_net_error_ = net_error;
  simple_url_loader_.reset();
  file_writer_.AsyncCall(&ResumableFileWriter::FlushAndClose)
      .WithArgs(pending_net_error_ != net::OK
                    ? ResumableFileWriter::CloseReason::kRequestFailed
                    : ResumableFileWriter::CloseReason::kSuccess)
      .Then(base::BindOnce(&ResumableStreamDownloader::OnFlushAndCloseDone,
                           weak_ptr_factory_.GetWeakPtr()));
}

void NetworkFetcherImpl::ResumableStreamDownloader::OnFlushAndCloseDone(
    ResumableDownloadResult file_outcome) {
  ResumableDownloadResult result = file_outcome;
  result.invalidate_partial_file =
      invalidate_partial_file_ || file_outcome.invalidate_partial_file;
  if (pending_net_error_ != net::OK) {
    result.net_error = pending_net_error_;
  }
  if (expected_instance_length_.has_value()) {
    const int64_t expected_remaining =
        *expected_instance_length_ - initial_offset_;
    if (result.content_size > expected_remaining) {
      result.invalidate_partial_file = true;
      if (result.net_error == net::OK) {
        result.net_error = net::ERR_INVALID_RESPONSE;
      }
    } else if (result.net_error == net::OK &&
               result.content_size < expected_remaining) {
      result.net_error = net::ERR_CONTENT_LENGTH_MISMATCH;
    }
  }
  std::move(complete_callback_).Run(result);
}

NetworkFetcherImpl::NetworkFetcherImpl(
    scoped_refptr<network::SharedURLLoaderFactory> shared_url_network_factory,
    SendCookiesPredicate cookie_predicate)
    : shared_url_network_factory_(shared_url_network_factory),
      cookie_predicate_(cookie_predicate) {}
NetworkFetcherImpl::~NetworkFetcherImpl() = default;

void NetworkFetcherImpl::PostRequest(
    const GURL& url,
    const std::string& post_data,
    const std::string& content_type,
    const base::flat_map<std::string, std::string>& post_additional_headers,
    ResponseStartedCallback response_started_callback,
    ProgressCallback progress_callback,
    PostRequestCompleteCallback post_request_complete_callback) {
  auto resource_request = std::make_unique<network::ResourceRequest>();
  resource_request->url = url;
  resource_request->method = "POST";
  resource_request->load_flags = net::LOAD_DISABLE_CACHE;
  resource_request->credentials_mode = network::mojom::CredentialsMode::kOmit;
  for (const auto& [name, value] : post_additional_headers) {
    resource_request->headers.SetHeader(name, value);
  }
  std::unique_ptr<network::SimpleURLLoader> simple_url_loader =
      network::SimpleURLLoader::Create(std::move(resource_request),
                                       traffic_annotation);
  simple_url_loader->SetRetryOptions(
      kMaxRetriesOnNetworkChange,
      network::SimpleURLLoader::RETRY_ON_NETWORK_CHANGE);
  // The `Content-Type` header set by |AttachStringForUpload| overwrites any
  // `Content-Type` header present in the |ResourceRequest| above.
  simple_url_loader->AttachStringForUpload(post_data, content_type);
  simple_url_loader->SetOnResponseStartedCallback(base::BindOnce(
      &NetworkFetcherImpl::OnResponseStartedCallback,
      weak_ptr_factory_.GetWeakPtr(), std::move(response_started_callback)));
  simple_url_loader->SetOnDownloadProgressCallback(base::BindRepeating(
      &NetworkFetcherImpl::OnProgressCallback, weak_ptr_factory_.GetWeakPtr(),
      std::move(progress_callback)));
  static constexpr size_t kMaxResponseSize = 1024 * 1024;
  simple_url_loader->DownloadToString(
      shared_url_network_factory_.get(),
      base::BindOnce(
          [](std::unique_ptr<network::SimpleURLLoader> simple_url_loader,
             PostRequestCompleteCallback post_request_complete_callback,
             std::optional<std::string> response_body) {
            std::move(post_request_complete_callback)
                .Run(std::move(response_body), simple_url_loader->NetError(),
                     GetStringHeader(simple_url_loader.get(), kHeaderEtag),
                     GetStringHeader(simple_url_loader.get(),
                                     kHeaderXCupServerProof),
                     /*header_set_cookie=*/"",
                     GetInt64Header(simple_url_loader.get(),
                                    kHeaderXRetryAfter));
          },
          std::move(simple_url_loader),
          std::move(post_request_complete_callback)),
      kMaxResponseSize);
}

base::OnceClosure NetworkFetcherImpl::DownloadToFile(
    const GURL& url,
    const base::FilePath& file_path,
    ResponseStartedCallback response_started_callback,
    ProgressCallback progress_callback,
    DownloadToFileCompleteCallback download_to_file_complete_callback) {
  // The loader is owned by this fetcher so the download can be cancelled by
  // destroying it. The completion callback is kept here so that it can be run
  // after a cancellation, since a destroyed loader never runs it.
  CHECK(!simple_url_loader_);
  CHECK(!resumable_downloader_);
  CHECK(!download_to_file_complete_callback_);
  last_download_progress_bytes_ = 0;
  download_to_file_complete_callback_ =
      std::move(download_to_file_complete_callback);
  simple_url_loader_ = network::SimpleURLLoader::Create(
      BuildDownloadResourceRequest(url, cookie_predicate_), traffic_annotation);
  simple_url_loader_->SetRetryOptions(
      kMaxRetriesOnNetworkChange,
      network::SimpleURLLoader::RetryMode::RETRY_ON_NETWORK_CHANGE);
  simple_url_loader_->SetAllowPartialResults(true);
  simple_url_loader_->SetOnResponseStartedCallback(base::BindOnce(
      &NetworkFetcherImpl::OnDownloadResponseStartedCallback,
      weak_ptr_factory_.GetWeakPtr(), std::move(response_started_callback)));
  simple_url_loader_->SetOnDownloadProgressCallback(base::BindRepeating(
      &NetworkFetcherImpl::OnDownloadProgressCallback,
      weak_ptr_factory_.GetWeakPtr(), std::move(progress_callback)));
  simple_url_loader_->DownloadToFile(
      shared_url_network_factory_.get(),
      base::BindOnce(&NetworkFetcherImpl::OnDownloadToFileComplete,
                     weak_ptr_factory_.GetWeakPtr()),
      file_path);
  // Safe because `download_no_progress_timer_` is owned by `this`.
  download_no_progress_timer_.Start(
      FROM_HERE, kDownloadNoProgressTimeout,
      base::BindOnce(&NetworkFetcherImpl::OnDownloadNoProgressTimeout,
                     base::Unretained(this)));
  return base::BindOnce(&NetworkFetcherImpl::CancelDownloadToFile,
                        weak_ptr_factory_.GetWeakPtr());
}

base::OnceClosure NetworkFetcherImpl::DownloadToFileResumable(
    const GURL& url,
    const base::FilePath& file_path,
    int64_t initial_offset,
    ResponseStartedCallback response_started_callback,
    ProgressCallback progress_callback,
    DownloadToFileResumableCompleteCallback complete_callback) {
  CHECK(!simple_url_loader_);
  CHECK(!resumable_downloader_);
  CHECK(!download_to_file_complete_callback_);
  CHECK_GE(initial_offset, 0);
  std::unique_ptr<network::ResourceRequest> resource_request =
      BuildDownloadResourceRequest(url, cookie_predicate_);
  if (initial_offset > 0) {
    resource_request->headers.SetHeader(
        net::HttpRequestHeaders::kRange,
        net::HttpByteRange::RightUnbounded(initial_offset).GetHeaderValue());
  }
  resumable_downloader_ = std::make_unique<ResumableStreamDownloader>(
      std::move(resource_request), file_path, initial_offset,
      std::move(response_started_callback), std::move(progress_callback),
      base::BindOnce(&NetworkFetcherImpl::OnResumableDownloadComplete,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(complete_callback)));
  resumable_downloader_->Start(shared_url_network_factory_.get());
  return base::BindOnce(&ResumableStreamDownloader::Cancel,
                        resumable_downloader_->GetWeakPtr());
}

void NetworkFetcherImpl::OnResumableDownloadComplete(
    DownloadToFileResumableCompleteCallback complete_callback,
    ResumableDownloadResult result) {
  // Keep `downloader` alive until after `complete_callback` returns (like
  // `OnDownloadToFileComplete()` does for the loader) and reset
  // `resumable_downloader_` first so the callback can start another download.
  std::unique_ptr<ResumableStreamDownloader> downloader =
      std::move(resumable_downloader_);
  std::move(complete_callback).Run(result);
}

void NetworkFetcherImpl::OnDownloadToFileComplete(base::FilePath file_path) {
  // The loader runs this callback itself, and cancelling or timing out destroys
  // the loader before it can, so the loader is always set here.
  CHECK(simple_url_loader_);
  download_no_progress_timer_.Stop();
  last_download_progress_bytes_ = 0;
  // Take the loader so it is destroyed after this method returns, once its
  // result has been read.
  std::unique_ptr<network::SimpleURLLoader> simple_url_loader =
      std::move(simple_url_loader_);
  std::move(download_to_file_complete_callback_)
      .Run(simple_url_loader->NetError(), simple_url_loader->GetContentSize());
}

void NetworkFetcherImpl::CancelDownloadToFile() {
  if (!simple_url_loader_) {
    // The download has already completed, timed out, or was already cancelled.
    return;
  }
  download_no_progress_timer_.Stop();
  last_download_progress_bytes_ = 0;
  // Destroying the loader stops the download. The loader then never runs the
  // completion callback, so it is run here, once, like any other completion.
  simple_url_loader_.reset();
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(download_to_file_complete_callback_),
                                net::ERR_ABORTED, /*content_size=*/0));
}

void NetworkFetcherImpl::OnDownloadNoProgressTimeout() {
  if (!simple_url_loader_) {
    return;
  }
  last_download_progress_bytes_ = 0;
  simple_url_loader_.reset();
  DownloadToFileCompleteCallback callback =
      std::move(download_to_file_complete_callback_);
  std::move(callback).Run(net::ERR_TIMED_OUT, /*content_size=*/0);
}

void NetworkFetcherImpl::OnResponseStartedCallback(
    ResponseStartedCallback response_started_callback,
    const GURL& final_url,
    const network::mojom::URLResponseHead& response_head) {
  std::move(response_started_callback)
      .Run(response_head.headers ? response_head.headers->response_code() : -1,
           response_head.content_length);
}

void NetworkFetcherImpl::OnProgressCallback(ProgressCallback progress_callback,
                                            uint64_t current) {
  progress_callback.Run(base::saturated_cast<int64_t>(current));
}

void NetworkFetcherImpl::OnDownloadResponseStartedCallback(
    ResponseStartedCallback response_started_callback,
    const GURL& final_url,
    const network::mojom::URLResponseHead& response_head) {
  if (download_no_progress_timer_.IsRunning()) {
    download_no_progress_timer_.Reset();
  }
  OnResponseStartedCallback(std::move(response_started_callback), final_url,
                            response_head);
}

void NetworkFetcherImpl::OnDownloadProgressCallback(
    ProgressCallback progress_callback,
    uint64_t current) {
  // `SimpleURLLoader` may restart progress from 0 on `RETRY_ON_NETWORK_CHANGE`
  // without re-invoking `OnResponseStartedCallback`. Reset the timer whenever
  // byte progress changes to a non-zero count so retries continue making
  // progress while repeated 0 or stagnant counts still time out.
  if (current > 0 && current != last_download_progress_bytes_) {
    last_download_progress_bytes_ = current;
    if (download_no_progress_timer_.IsRunning()) {
      download_no_progress_timer_.Reset();
    }
  }
  OnProgressCallback(std::move(progress_callback), current);
}

NetworkFetcherChromiumFactory::NetworkFetcherChromiumFactory(
    scoped_refptr<network::SharedURLLoaderFactory> shared_url_network_factory,
    SendCookiesPredicate cookie_predicate)
    : shared_url_network_factory_(shared_url_network_factory),
      cookie_predicate_(cookie_predicate) {}

NetworkFetcherChromiumFactory::~NetworkFetcherChromiumFactory() = default;

std::unique_ptr<NetworkFetcher> NetworkFetcherChromiumFactory::Create() const {
  return std::make_unique<NetworkFetcherImpl>(shared_url_network_factory_,
                                              cookie_predicate_);
}

}  // namespace update_client
