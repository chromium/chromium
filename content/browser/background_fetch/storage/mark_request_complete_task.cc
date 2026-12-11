// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/background_fetch/storage/mark_request_complete_task.h"

#include "base/barrier_closure.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/memory/ref_counted_memory.h"
#include "base/observer_list.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "base/uuid.h"
#include "content/browser/background_fetch/background_fetch_cross_origin_filter.h"
#include "content/browser/background_fetch/background_fetch_data_manager.h"
#include "content/browser/background_fetch/storage/database_helpers.h"
#include "content/browser/background_fetch/storage/get_metadata_task.h"
#include "content/browser/blob_storage/chrome_blob_storage_context.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/common/background_fetch/background_fetch_types.h"
#include "content/common/fetch/fetch_api_request_proto.h"
#include "content/public/browser/blob_handle.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "services/network/public/cpp/header_util.h"
#include "storage/browser/blob/blob_data_builder.h"
#include "storage/browser/blob/blob_data_handle.h"
#include "storage/browser/blob/blob_impl.h"
#include "storage/browser/blob/blob_storage_context.h"
#include "third_party/blink/public/common/cache_storage/cache_storage_utils.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/mojom/blob/blob.mojom.h"
#include "third_party/blink/public/mojom/blob/serialized_blob.mojom.h"
#include "third_party/perfetto/include/perfetto/tracing/track_event_args.h"
#include "url/origin.h"

namespace content {
namespace background_fetch {

namespace {

blink::mojom::SerializedBlobPtr MakeFileBlob(
    scoped_refptr<ChromeBlobStorageContext> blob_storage_context,
    const base::FilePath& file_path,
    uint64_t expected_response_size) {
  CHECK_CURRENTLY_ON(BrowserThread::IO);
  CHECK(!file_path.empty());

  auto blob_builder = std::make_unique<storage::BlobDataBuilder>(
      base::Uuid::GenerateRandomV4().AsLowercaseString());
  blob_builder->AppendFile(file_path, /* offset= */ 0, expected_response_size,
                           /* expected_modification_time= */ base::Time());

  std::unique_ptr<storage::BlobDataHandle> response_blob_handle =
      GetBlobStorageContext(blob_storage_context.get())
          ->AddFinishedBlob(std::move(blob_builder));
  CHECK(response_blob_handle);
  CHECK(!response_blob_handle->IsBroken());
  CHECK_EQ(expected_response_size, response_blob_handle->size().value());

  auto blob = blink::mojom::SerializedBlob::New();
  blob->uuid = response_blob_handle->uuid();
  blob->size = response_blob_handle->size().value();

  storage::BlobImpl::Create(std::move(response_blob_handle),
                            blob->blob.InitWithNewPipeAndPassReceiver());
  return blob;
}

// Returns whether the response contained in the Background Fetch |request| is
// considered OK. See https://fetch.spec.whatwg.org/#ok-status aka a successful
// 2xx status per https://tools.ietf.org/html/rfc7231#section-6.3.
bool IsOK(const BackgroundFetchRequestInfo& request) {
  int status = request.GetResponseCode();
  return network::IsSuccessfulStatus(status);
}

}  // namespace

MarkRequestCompleteTask::MarkRequestCompleteTask(
    DatabaseTaskHost* host,
    const BackgroundFetchRegistrationId& registration_id,
    scoped_refptr<BackgroundFetchRequestInfo> request_info,
    MarkRequestCompleteCallback callback)
    : DatabaseTask(host),
      registration_id_(registration_id),
      request_info_(std::move(request_info)),
      callback_(std::move(callback)) {}

MarkRequestCompleteTask::~MarkRequestCompleteTask() = default;

void MarkRequestCompleteTask::Start() {
  CHECK(blob_storage_context());
  CHECK(browser_context());

  base::RepeatingClosure barrier_closure = base::BarrierClosure(
      2u, base::BindOnce(&MarkRequestCompleteTask::FinishWithError,
                         weak_factory_.GetWeakPtr(),
                         blink::mojom::BackgroundFetchError::NONE));

  StoreResponse(barrier_closure);
  UpdateMetadata(barrier_closure);
}

void MarkRequestCompleteTask::StoreResponse(base::OnceClosure done_closure) {
  if (request_info_->GetURLChain().empty() ||
      (!request_info_->IsResultSuccess() &&
       (IsOK(*request_info_) || request_info_->GetResponseCode() <= 0))) {
    // The URL chain was not provided or the download failed without a non-2xx
    // HTTP error response, so this is a failed response. Leave `response_`
    // null so live observers reject responseReady consistently with cache
    // reads and never receive a kCors error response.
    CHECK(!request_info_->IsResultSuccess());
    failure_reason_ = proto::BackgroundFetchRegistration::FETCH_ERROR;
    CreateAndStoreCompletedRequest(std::move(done_closure));
    return;
  }

  // TODO(crbug.com/40593934): Move cross origin checks to when the response
  // headers are available.
  BackgroundFetchCrossOriginFilter filter(
      registration_id_.storage_key().origin(), *request_info_);
  if (!filter.CanPopulateBody()) {
    failure_reason_ = proto::BackgroundFetchRegistration::FETCH_ERROR;
    // Leave `response_` null and skip writing to the cache since it won't be
    // exposed.
    CreateAndStoreCompletedRequest(std::move(done_closure));
    return;
  }

  response_ = blink::mojom::FetchAPIResponse::New();
  response_->url_list = request_info_->GetURLChain();
  if (!url::Origin::Create(request_info_->GetURLChain().back())
           .IsSameOriginWith(registration_id_.storage_key().origin())) {
    response_->response_type = network::mojom::FetchResponseType::kCors;
  } else {
    response_->response_type = network::mojom::FetchResponseType::kDefault;
  }
  response_->response_time = request_info_->GetResponseTime();

  // Include the status code, status text and the response's body as a blob
  // when this is allowed by the CORS protocol.
  response_->status_code = request_info_->GetResponseCode();
  response_->status_text = request_info_->GetResponseText();
  response_->headers.insert(request_info_->GetResponseHeaders().begin(),
                            request_info_->GetResponseHeaders().end());

  scoped_refptr<base::RefCountedMemory> in_memory_data =
      request_info_->TakeInMemoryData();
  if (in_memory_data) {
    browser_context()->CreateMemoryBackedBlob(
        std::move(in_memory_data), /*content_type=*/"",
        base::BindOnce([](std::unique_ptr<BlobHandle> blob_handle) {
          return blob_handle->Serialize();
        })
            .Then(base::BindOnce(&MarkRequestCompleteTask::DidMakeBlob,
                                 weak_factory_.GetWeakPtr(),
                                 std::move(done_closure))));
    return;
  }

  const base::FilePath& file_path = request_info_->GetFilePath();
  if (file_path.empty()) {
    StoreResponseInCache(std::move(done_closure));
    return;
  }

  // TODO(crbug.com/576312223): Add a utility to BrowserContext for this so this
  // code doesn't need to manually access the IO thread.
  GetIOThreadTaskRunner({})->PostTaskAndReplyWithResult(
      FROM_HERE,
      base::BindOnce(&MakeFileBlob,
                     base::WrapRefCounted(blob_storage_context()), file_path,
                     request_info_->GetResponseSize()),
      base::BindOnce(&MarkRequestCompleteTask::DidMakeBlob,
                     weak_factory_.GetWeakPtr(), std::move(done_closure)));
}

void MarkRequestCompleteTask::DidMakeBlob(
    base::OnceClosure done_closure,
    blink::mojom::SerializedBlobPtr blob) {
  CHECK(blob);
  response_->blob = std::move(blob);
  StoreResponseInCache(std::move(done_closure));
}

void MarkRequestCompleteTask::StoreResponseInCache(
    base::OnceClosure done_closure) {
  if (!IsOK(*request_info_))
    failure_reason_ = proto::BackgroundFetchRegistration::BAD_STATUS;

  // We need to check if there is enough quota before writing the response to
  // the cache.
  if (request_info_->GetResponseSize()) {
    IsQuotaAvailable(
        registration_id_.storage_key(), request_info_->GetResponseSize(),
        base::BindOnce(&MarkRequestCompleteTask::DidGetIsQuotaAvailable,
                       weak_factory_.GetWeakPtr(), std::move(done_closure)));
  } else {
    // Assume there is enough quota.
    DidGetIsQuotaAvailable(std::move(done_closure), /* is_available= */ true);
  }
}

void MarkRequestCompleteTask::DidGetIsQuotaAvailable(
    base::OnceClosure done_closure,
    bool is_available) {
  int64_t trace_id = blink::cache_storage::CreateTraceId();
  TRACE_EVENT("CacheStorage", "MarkRequestCompleteTask::DidGetIsQuotaAvailable",
              perfetto::Flow::Global(trace_id));

  if (!is_available) {
    FinishWithError(blink::mojom::BackgroundFetchError::QUOTA_EXCEEDED);
    return;
  }

  OpenCache(registration_id_, trace_id,
            base::BindOnce(&MarkRequestCompleteTask::DidOpenCache,
                           weak_factory_.GetWeakPtr(), std::move(done_closure),
                           trace_id));
}

void MarkRequestCompleteTask::DidOpenCache(
    base::OnceClosure done_closure,
    int64_t trace_id,
    blink::mojom::CacheStorageError error) {
  TRACE_EVENT("CacheStorage", "MarkRequestCompleteTask::DidOpenCache",
              perfetto::Flow::Global(trace_id));
  if (error != blink::mojom::CacheStorageError::kSuccess) {
    SetStorageError(BackgroundFetchStorageError::kCacheStorageError);
    CreateAndStoreCompletedRequest(std::move(done_closure));
    return;
  }

  blink::mojom::FetchAPIRequestPtr request =
      BackgroundFetchSettledFetch::CloneRequest(
          request_info_->fetch_request_ptr());

  request->url = MakeCacheUrlUnique(request->url, registration_id_.unique_id(),
                                    request_info_->request_index());

  auto put = blink::mojom::BatchOperation::New();
  put->operation_type = blink::mojom::OperationType::kPut;
  put->request = std::move(request);
  put->response = BackgroundFetchSettledFetch::CloneResponse(response_);

  std::vector<blink::mojom::BatchOperationPtr> operations;
  operations.emplace_back(std::move(put));

  // TODO(crbug.com/40544433): The request blob stored in the cache is being
  // overwritten here, it should be written back.
  cache_storage_cache_remote()->Batch(
      std::move(operations), trace_id,
      base::BindOnce(&MarkRequestCompleteTask::DidWriteToCache,
                     weak_factory_.GetWeakPtr(), std::move(done_closure)));
}

void MarkRequestCompleteTask::DidWriteToCache(
    base::OnceClosure done_closure,
    blink::mojom::CacheStorageVerboseErrorPtr result) {
  if (result->value != blink::mojom::CacheStorageError::kSuccess)
    SetStorageError(BackgroundFetchStorageError::kCacheStorageError);
  CreateAndStoreCompletedRequest(std::move(done_closure));
}

void MarkRequestCompleteTask::CreateAndStoreCompletedRequest(
    base::OnceClosure done_closure) {
  completed_request_.set_unique_id(registration_id_.unique_id());
  completed_request_.set_request_index(request_info_->request_index());
  completed_request_.set_serialized_request(
      SerializeFetchRequestToString(*(request_info_->fetch_request())));
  completed_request_.set_download_guid(request_info_->download_guid());
  completed_request_.set_failure_reason(failure_reason_);

  service_worker_context()->StoreRegistrationUserData(
      registration_id_.service_worker_registration_id(),
      registration_id_.storage_key(),
      {{CompletedRequestKey(completed_request_.unique_id(),
                            completed_request_.request_index()),
        completed_request_.SerializeAsString()}},
      base::BindOnce(&MarkRequestCompleteTask::DidStoreCompletedRequest,
                     weak_factory_.GetWeakPtr(), std::move(done_closure)));
}

void MarkRequestCompleteTask::DidStoreCompletedRequest(
    base::OnceClosure done_closure,
    blink::ServiceWorkerStatusCode status) {
  switch (ToDatabaseStatus(status)) {
    case DatabaseStatus::kOk:
      break;
    case DatabaseStatus::kFailed:
    case DatabaseStatus::kNotFound:
      SetStorageError(BackgroundFetchStorageError::kServiceWorkerStorageError);
      std::move(done_closure).Run();
      return;
  }

  // Notify observers that the request is complete.
  for (auto& observer : data_manager()->observers()) {
    observer.OnRequestCompleted(
        registration_id_.unique_id(),
        BackgroundFetchSettledFetch::CloneRequest(
            request_info_->fetch_request_ptr()),
        BackgroundFetchSettledFetch::CloneResponse(response_));
  }

  // Delete the active request.
  service_worker_context()->ClearRegistrationUserData(
      registration_id_.service_worker_registration_id(),
      {ActiveRequestKey(completed_request_.unique_id(),
                        completed_request_.request_index())},
      base::BindOnce(&MarkRequestCompleteTask::DidDeleteActiveRequest,
                     weak_factory_.GetWeakPtr(), std::move(done_closure)));
}

void MarkRequestCompleteTask::DidDeleteActiveRequest(
    base::OnceClosure done_closure,
    blink::ServiceWorkerStatusCode status) {
  if (ToDatabaseStatus(status) != DatabaseStatus::kOk)
    SetStorageError(BackgroundFetchStorageError::kServiceWorkerStorageError);
  std::move(done_closure).Run();
}

void MarkRequestCompleteTask::UpdateMetadata(base::OnceClosure done_closure) {
  if (!request_info_->IsResultSuccess() || !request_info_->GetResponseSize()) {
    std::move(done_closure).Run();
    return;
  }

  AddSubTask(std::make_unique<GetMetadataTask>(
      this, registration_id_.service_worker_registration_id(),
      registration_id_.storage_key(), registration_id_.developer_id(),
      base::BindOnce(&MarkRequestCompleteTask::DidGetMetadata,
                     weak_factory_.GetWeakPtr(), std::move(done_closure))));
}

void MarkRequestCompleteTask::DidGetMetadata(
    base::OnceClosure done_closure,
    blink::mojom::BackgroundFetchError error,
    std::unique_ptr<proto::BackgroundFetchMetadata> metadata) {
  if (!metadata || error != blink::mojom::BackgroundFetchError::NONE) {
    SetStorageError(BackgroundFetchStorageError::kServiceWorkerStorageError);
    std::move(done_closure).Run();
    return;
  }

  metadata->mutable_registration()->set_downloaded(
      metadata->registration().downloaded() + request_info_->GetResponseSize());
  metadata->mutable_registration()->set_uploaded(
      metadata->registration().uploaded() + request_info_->request_body_size());

  service_worker_context()->StoreRegistrationUserData(
      registration_id_.service_worker_registration_id(),
      registration_id_.storage_key(),
      {{RegistrationKey(registration_id_.unique_id()),
        metadata->SerializeAsString()}},
      base::BindOnce(&MarkRequestCompleteTask::DidStoreMetadata,
                     weak_factory_.GetWeakPtr(), std::move(done_closure)));
}

void MarkRequestCompleteTask::DidStoreMetadata(
    base::OnceClosure done_closure,
    blink::ServiceWorkerStatusCode status) {
  if (ToDatabaseStatus(status) != DatabaseStatus::kOk)
    SetStorageError(BackgroundFetchStorageError::kServiceWorkerStorageError);
  std::move(done_closure).Run();
}

void MarkRequestCompleteTask::FinishWithError(
    blink::mojom::BackgroundFetchError error) {
  if (HasStorageError())
    error = blink::mojom::BackgroundFetchError::STORAGE_ERROR;

  std::move(callback_).Run(error);
  Finished();
}

}  // namespace background_fetch
}  // namespace content
