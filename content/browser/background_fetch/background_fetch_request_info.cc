// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/background_fetch/background_fetch_request_info.h"

#include <utility>

#include "base/memory/ref_counted_memory.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/uuid.h"
#include "components/download/public/common/download_item.h"
#include "components/download/public/common/download_utils.h"
#include "content/public/browser/background_fetch_response.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/service_worker_context.h"
#include "net/http/http_response_headers.h"

namespace content {

BackgroundFetchRequestInfo::BackgroundFetchRequestInfo(
    int request_index,
    blink::mojom::FetchAPIRequestPtr fetch_request,
    uint64_t request_body_size)
    : RefCountedDeleteOnSequence<BackgroundFetchRequestInfo>(
          base::SequencedTaskRunner::GetCurrentDefault()),
      request_index_(request_index),
      fetch_request_(std::move(fetch_request)),
      request_body_size_(request_body_size) {}

BackgroundFetchRequestInfo::~BackgroundFetchRequestInfo() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

void BackgroundFetchRequestInfo::InitializeDownloadGuid() {
  CHECK(download_guid_.empty(), base::NotFatalUntil::M158);

  download_guid_ = base::Uuid::GenerateRandomV4().AsLowercaseString();
}

void BackgroundFetchRequestInfo::SetDownloadGuid(
    const std::string& download_guid) {
  CHECK(!download_guid.empty(), base::NotFatalUntil::M158);
  CHECK(download_guid_.empty(), base::NotFatalUntil::M158);

  download_guid_ = download_guid;
}

void BackgroundFetchRequestInfo::SetResult(
    std::unique_ptr<BackgroundFetchResult> result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(result, base::NotFatalUntil::M158);

  result_ = std::move(result);
  // The BackgroundFetchResponse was extracted when the download started.
  // This is sent over again when the download was complete in case the
  // browser was restarted, or if the download was retried/restarted with a
  // new response (anything other than a compatible same-URL 206 continuation
  // of an initial 2xx response).
  if (result_->response) {
    const bool same_url_chain = !result_->response->url_chain.empty() &&
                                result_->response->url_chain == url_chain_;
    const bool url_chain_changed = !result_->response->url_chain.empty() &&
                                   result_->response->url_chain != url_chain_;
    if (result_->response->headers) {
      if (!raw_response_headers_ || !same_url_chain ||
          !download::IsCompatiblePartialResumeContinuation(
              *raw_response_headers_, *result_->response->headers)) {
        PopulateWithResponse(std::move(result_->response));
      } else {
        result_->response.reset();
      }
    } else if (url_chain_changed) {
      url_chain_ = result_->response->url_chain;
      response_code_ = 0;
      response_text_.clear();
      response_headers_.clear();
      raw_response_headers_.reset();
      result_->response.reset();
    } else {
      result_->response.reset();
    }
  }

  // Get the response size.
  if (result_->in_memory_data) {
    response_size_ = result_->in_memory_data->size();
  } else {
    response_size_ = result_->file_size;
  }
}

void BackgroundFetchRequestInfo::SetEmptyResultWithFailureReason(
    BackgroundFetchResult::FailureReason failure_reason) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M158);

  result_ = std::make_unique<BackgroundFetchResult>(
      /* response= */ nullptr, base::Time::Now(), failure_reason);
}

void BackgroundFetchRequestInfo::PopulateWithResponse(
    std::unique_ptr<BackgroundFetchResponse> response) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M158);
  CHECK(response, base::NotFatalUntil::M158);

  if (!response->url_chain.empty()) {
    url_chain_ = response->url_chain;
  }

  // |headers| can be null when the request fails.
  if (!response->headers)
    return;

  raw_response_headers_ = response->headers;

  // The response code, text and headers all are stored in the
  // net::HttpResponseHeaders object, shared by the |download_item|.
  response_code_ = response->headers->response_code();
  response_text_ = response->headers->GetStatusText();

  response_headers_.clear();
  size_t iter = 0;
  std::string name, value;
  while (response->headers->EnumerateHeaderLines(&iter, &name, &value))
    response_headers_[base::ToLowerASCII(name)] = value;
}

int BackgroundFetchRequestInfo::GetResponseCode() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return response_code_;
}

const std::string& BackgroundFetchRequestInfo::GetResponseText() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return response_text_;
}

const std::map<std::string, std::string>&
BackgroundFetchRequestInfo::GetResponseHeaders() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return response_headers_;
}

const std::vector<GURL>& BackgroundFetchRequestInfo::GetURLChain() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return url_chain_;
}

const base::FilePath& BackgroundFetchRequestInfo::GetFilePath() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(result_, base::NotFatalUntil::M158);
  return result_->file_path;
}

scoped_refptr<base::RefCountedMemory>
BackgroundFetchRequestInfo::TakeInMemoryData() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(result_, base::NotFatalUntil::M158);
  return std::move(result_->in_memory_data);
}

uint64_t BackgroundFetchRequestInfo::GetResponseSize() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(result_, base::NotFatalUntil::M158);
  return response_size_;
}

const base::Time& BackgroundFetchRequestInfo::GetResponseTime() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(result_, base::NotFatalUntil::M158);
  return result_->response_time;
}

bool BackgroundFetchRequestInfo::IsResultSuccess() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(result_, base::NotFatalUntil::M158);
  return result_->failure_reason == BackgroundFetchResult::FailureReason::NONE;
}

}  // namespace content
