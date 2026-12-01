// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "storage/browser/blob/blob_url_loader.h"

#include <stddef.h>

#include <limits>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/format_macros.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/time/time.h"
#include "net/http/http_byte_range.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"
#include "net/http/http_util.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "storage/browser/blob/features.h"
#include "third_party/blink/public/common/blob/blob_utils.h"

namespace storage {

namespace {

scoped_refptr<net::HttpResponseHeaders> GenerateHeaders(
    net::HttpStatusCode status_code,
    const std::string& content_type,
    const std::optional<net::HttpByteRange>& byte_range,
    uint64_t total_size,
    uint64_t content_size) {
  std::string status("HTTP/1.1 ");
  status.append(base::NumberToString(status_code));
  status.append(" ");
  status.append(net::GetHttpReasonPhrase(status_code));
  status.append("\0\0", 2);
  scoped_refptr<net::HttpResponseHeaders> headers =
      base::MakeRefCounted<net::HttpResponseHeaders>(status);

  if (status_code == net::HTTP_OK || status_code == net::HTTP_PARTIAL_CONTENT) {
    headers->SetHeader(net::HttpRequestHeaders::kContentLength,
                       base::NumberToString(content_size));
    if (status_code == net::HTTP_PARTIAL_CONTENT) {
      DCHECK(byte_range->IsValid());
      std::string content_range_header;
      content_range_header.append("bytes ");
      content_range_header.append(base::StringPrintf(
          "%" PRId64 "-%" PRId64, byte_range->first_byte_position(),
          byte_range->last_byte_position()));
      content_range_header.append("/");
      content_range_header.append(base::StringPrintf("%" PRId64, total_size));
      headers->SetHeader(net::HttpResponseHeaders::kContentRange,
                         content_range_header);
    }
    headers->SetHeader(net::HttpRequestHeaders::kContentType, content_type);
  }

  return headers;
}

}  // namespace

// static
void BlobURLLoader::CreateAndStart(
    mojo::PendingReceiver<network::mojom::URLLoader> url_loader_receiver,
    const network::ResourceRequest& request,
    mojo::PendingRemote<network::mojom::URLLoaderClient> client,
    mojo::PendingRemote<blink::mojom::Blob> blob) {
  std::unique_ptr<BlobURLLoader> loader =
      base::WrapUnique(new BlobURLLoader(std::move(client), std::move(blob)));
  BlobURLLoader* loader_ptr = loader.get();
  loader_ptr->receiver_ = mojo::MakeSelfOwnedReceiver(
      std::move(loader), std::move(url_loader_receiver));
  loader_ptr->client_.set_disconnect_handler(base::BindOnce(
      &mojo::internal::SelfOwnedReceiver<network::mojom::URLLoader>::Close,
      loader_ptr->receiver_));
  loader_ptr->Start(request.method, request.headers);
}

BlobURLLoader::~BlobURLLoader() = default;

BlobURLLoader::BlobURLLoader(
    mojo::PendingRemote<network::mojom::URLLoaderClient> client,
    mojo::PendingRemote<blink::mojom::Blob> blob)
    : client_(std::move(client)), blob_(std::move(blob)) {
  blob_.set_disconnect_handler(base::BindOnce(
      &BlobURLLoader::OnBlobDisconnected, base::Unretained(this)));
}

void BlobURLLoader::Start(const std::string& method,
                          const net::HttpRequestHeaders& headers) {
  // We only support GET request per the spec.
  if (method != "GET") {
    Complete(net::ERR_METHOD_NOT_SUPPORTED, 0);
    return;
  }

  if (std::optional<std::string> range_header =
          headers.GetHeader(net::HttpRequestHeaders::kRange);
      range_header) {
    if (base::FeatureList::IsEnabled(
            features::kBlobURLFetchRangeHeaderValidation)) {
      // Blob URL fetch follows the Fetch Standard's single-range parser.
      // Invalid or unsupported Range values must fail the request.
      std::optional<net::HttpByteRange> range =
          net::HttpUtil::ParseFetchSingleRange(range_header.value(),
                                               /*allow_whitespace=*/true);
      if (!range || !range->IsValid()) {
        // Range header is invalid or malformed. Fail the request.
        // Reuses the multi-range error code; surfaces to Fetch as a TypeError.
        Complete(net::ERR_REQUEST_RANGE_NOT_SATISFIABLE, 0);
        return;
      }
      byte_range_ = *range;
    } else {
      // Legacy behavior (kill switch off): lenient RFC 7233 parsing that
      // silently serves the full blob when the Range header fails to parse.
      // We only care about "Range" header here.
      std::vector<net::HttpByteRange> ranges;
      if (net::HttpUtil::ParseRangeHeader(range_header.value(), &ranges)) {
        if (ranges.size() == 1) {
          byte_range_ = ranges[0];
        } else {
          // We don't support multiple range requests in one single URL request,
          // because we need to do multipart encoding here.
          // TODO(jianli): Support multipart byte range requests.
          Complete(net::ERR_REQUEST_RANGE_NOT_SATISFIABLE, 0);
          return;
        }
      }
    }
  }
  blob_->GetMetadata(base::BindOnce(&BlobURLLoader::OnGotMetadata,
                                    weak_factory_.GetWeakPtr()));
}

void BlobURLLoader::OnBlobDisconnected() {
  if (!blob_reader_client_receiver_.is_bound()) {
    Complete(net::ERR_FILE_NOT_FOUND, 0);
  }
}

void BlobURLLoader::OnGotMetadata(blink::mojom::BlobMetadataPtr metadata) {
  if (!metadata) {
    Complete(net::ERR_FILE_NOT_FOUND, 0);
    return;
  }
  const uint64_t total_size = metadata->length;
  if (total_size > static_cast<uint64_t>(std::numeric_limits<int64_t>::max()) ||
      !net::HttpUtil::IsValidHeaderValue(metadata->content_type)) {
    Complete(net::ERR_FAILED, 0);
    return;
  }
  content_type_ = std::move(metadata->content_type);
  uint64_t read_size = total_size;
  if (byte_range_) {
    if (!byte_range_->ComputeBounds(total_size)) {
      Complete(net::ERR_REQUEST_RANGE_NOT_SATISFIABLE, 0);
      return;
    }
    range_total_size_ = total_size;
    read_size = byte_range_->last_byte_position() -
                byte_range_->first_byte_position() + 1;
  }
  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  MojoCreateDataPipeOptions options;
  options.struct_size = sizeof(MojoCreateDataPipeOptions);
  options.flags = MOJO_CREATE_DATA_PIPE_FLAG_NONE;
  options.element_num_bytes = 1;
  options.capacity_num_bytes = blink::BlobUtils::GetDataPipeCapacity(read_size);
  if (mojo::CreateDataPipe(&options, producer_handle, consumer_handle) !=
      MOJO_RESULT_OK) {
    Complete(net::ERR_INSUFFICIENT_RESOURCES, 0);
    return;
  }
  response_body_consumer_handle_ = std::move(consumer_handle);

  mojo::PendingRemote<blink::mojom::BlobReaderClient> client =
      blob_reader_client_receiver_.BindNewPipeAndPassRemote();
  blob_reader_client_receiver_.set_disconnect_handler(base::BindOnce(
      &BlobURLLoader::Complete, base::Unretained(this), net::ERR_FAILED, 0));
  if (byte_range_ && read_size != 0) {
    blob_->ReadRange(byte_range_->first_byte_position(), read_size,
                     std::move(producer_handle), std::move(client));
  } else {
    blob_->ReadAll(std::move(producer_handle), std::move(client));
  }
}

void BlobURLLoader::FollowRedirect(
    network::HttpRequestHeadersUpdateParams headers_update_params,
    const std::optional<GURL>& new_url) {
  NOTREACHED();
}

void BlobURLLoader::OnCalculatedSize(uint64_t total_size,
                                     uint64_t content_size) {
  if (content_size_ ||
      total_size > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
    Complete(net::ERR_FAILED, 0);
    return;
  }

  net::HttpStatusCode status_code = net::HTTP_OK;
  uint64_t expected_size = total_size;
  if (byte_range_) {
    if (total_size != range_total_size_) {
      Complete(net::ERR_FAILED, 0);
      return;
    }
    expected_size = byte_range_->last_byte_position() -
                    byte_range_->first_byte_position() + 1;
    status_code = net::HTTP_PARTIAL_CONTENT;
  }
  if (content_size != expected_size) {
    Complete(net::ERR_FAILED, 0);
    return;
  }
  content_size_ = content_size;

  auto response = network::mojom::URLResponseHead::New();
  response->content_length = 0;
  if (status_code == net::HTTP_OK || status_code == net::HTTP_PARTIAL_CONTENT) {
    response->content_length = content_size;
  }
  response->headers = GenerateHeaders(status_code, content_type_, byte_range_,
                                      total_size, content_size);

  std::string mime_type;
  response->headers->GetMimeType(&mime_type);
  if (mime_type.empty()) {
    mime_type = "text/plain";
  }
  response->mime_type = mime_type;
  response->headers->GetCharset(&response->charset);

  // TODO(jam): some of this code can be shared with
  // services/network/url_loader.h

  client_->OnReceiveResponse(std::move(response),
                             std::move(response_body_consumer_handle_),
                             std::nullopt);
}

void BlobURLLoader::OnComplete(int32_t error_code,
                               uint64_t total_written_bytes) {
  if (!net::IsOkOrDefinedError(error_code) ||
      error_code == net::ERR_IO_PENDING ||
      (error_code == net::OK &&
       (!content_size_ || total_written_bytes != *content_size_)) ||
      total_written_bytes > content_size_.value_or(0)) {
    Complete(net::ERR_FAILED, 0);
    return;
  }
  Complete(static_cast<net::Error>(error_code), total_written_bytes);
}

void BlobURLLoader::Complete(net::Error error_code,
                             uint64_t total_written_bytes) {
  network::URLLoaderCompletionStatus status(error_code);
  status.encoded_body_length = base::ByteSize(total_written_bytes);
  status.decoded_body_length = base::ByteSize(total_written_bytes);
  client_->OnComplete(status);
  receiver_->Close();
}

}  // namespace storage
