// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/web_test/browser/web_test_background_fetch_delegate.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "components/download/content/factory/download_service_factory_helper.h"
#include "components/download/public/background_service/background_download_service.h"
#include "components/download/public/background_service/clients.h"
#include "components/download/public/background_service/download_metadata.h"
#include "components/download/public/background_service/download_params.h"
#include "components/download/public/background_service/features.h"
#include "components/download/public/background_service/url_loader_factory_getter.h"
#include "components/keyed_service/core/simple_factory_key.h"
#include "components/keyed_service/core/simple_key_map.h"
#include "content/public/browser/background_fetch_description.h"
#include "content/public/browser/background_fetch_response.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/storage_partition.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request_body.h"
#include "services/network/public/mojom/fetch_api.mojom-shared.h"
#include "ui/gfx/geometry/size.h"

namespace content {

// Provides URLLoaderFactory from a BrowserContext.
class TestURLLoaderFactoryGetter : public download::URLLoaderFactoryGetter {
 public:
  TestURLLoaderFactoryGetter(content::BrowserContext* browser_context)
      : browser_context_(browser_context) {}

  TestURLLoaderFactoryGetter(const TestURLLoaderFactoryGetter&) = delete;
  TestURLLoaderFactoryGetter& operator=(const TestURLLoaderFactoryGetter&) =
      delete;

  ~TestURLLoaderFactoryGetter() override = default;

 private:
  // download::URLLoaderFactoryGetter implementation.
  void RetrieveURLLoaderFactory(
      download::URLLoaderFactoryGetterCallback callback) override {
    auto url_loader_factory = browser_context_->GetDefaultStoragePartition()
                                  ->GetURLLoaderFactoryForBrowserProcess();
    std::move(callback).Run(url_loader_factory);
  }

  raw_ptr<content::BrowserContext> browser_context_;
};

// Implementation of a Download Service client that will be servicing
// Background Fetch requests when running web tests.
class WebTestBackgroundFetchDelegate::WebTestBackgroundFetchDownloadClient
    : public download::Client {
 public:
  explicit WebTestBackgroundFetchDownloadClient(
      base::WeakPtr<content::BackgroundFetchDelegate::Client> client)
      : client_(std::move(client)) {}

  WebTestBackgroundFetchDownloadClient(
      const WebTestBackgroundFetchDownloadClient&) = delete;
  WebTestBackgroundFetchDownloadClient& operator=(
      const WebTestBackgroundFetchDownloadClient&) = delete;

  ~WebTestBackgroundFetchDownloadClient() override = default;

  // Registers the |guid| as belonging to a Background Fetch job identified by
  // |job_unique_id|. Downloads may only be registered once.
  void RegisterDownload(const std::string& guid,
                        const std::string& job_unique_id,
                        bool has_request_body) {
    DCHECK(!guid_to_unique_job_id_mapping_.count(guid));
    guid_to_unique_job_id_mapping_[guid] = job_unique_id;
    guid_to_request_body_mapping_[guid] = has_request_body;
  }

  // Forget the whole job before cancelling any downloads. CancelDownload()
  // can trigger callbacks, and a download cancelled during startup may never
  // get a completion callback.
  std::vector<std::string> TakeDownloadsForJob(
      const std::string& job_unique_id) {
    std::vector<std::string> guids;
    for (const auto& [guid, job_id] : guid_to_unique_job_id_mapping_) {
      if (job_id == job_unique_id) {
        guids.push_back(guid);
      }
    }
    for (const auto& guid : guids) {
      RemoveDownloadState(guid);
    }
    return guids;
  }

  // download::Client implementation:
  void OnServiceInitialized(
      bool state_lost,
      const std::vector<download::DownloadMetaData>& downloads) override {}

  void OnServiceUnavailable() override {}

  void OnDownloadStarted(
      const std::string& guid,
      const std::vector<GURL>& url_chain,
      const scoped_refptr<const net::HttpResponseHeaders>& headers) override {
    if (!IsDownloadActive(guid)) {
      return;
    }

    guid_to_response_[guid] =
        std::make_unique<content::BackgroundFetchResponse>(url_chain,
                                                           std::move(headers));

    client_->OnDownloadStarted(
        guid_to_unique_job_id_mapping_.at(guid), guid,
        std::make_unique<content::BackgroundFetchResponse>(
            guid_to_response_[guid]->url_chain,
            guid_to_response_[guid]->headers));
  }

  void OnDownloadUpdated(const std::string& guid,
                         uint64_t bytes_uploaded,
                         uint64_t bytes_downloaded) override {
    if (!IsDownloadActive(guid)) {
      return;
    }

    client_->OnDownloadUpdated(guid_to_unique_job_id_mapping_.at(guid), guid,
                               bytes_uploaded, bytes_downloaded);
  }

  void OnDownloadFailed(const std::string& guid,
                        const download::CompletionInfo& info,
                        download::Client::FailureReason reason) override {
    if (!IsDownloadActive(guid)) {
      return;
    }

    content::BackgroundFetchResult::FailureReason failure_reason;
    switch (reason) {
      case download::Client::FailureReason::NETWORK:
        failure_reason = content::BackgroundFetchResult::FailureReason::NETWORK;
        break;
      case download::Client::FailureReason::TIMEDOUT:
        failure_reason =
            content::BackgroundFetchResult::FailureReason::TIMEDOUT;
        break;
      case download::Client::FailureReason::UNKNOWN:
        failure_reason =
            content::BackgroundFetchResult::FailureReason::FETCH_ERROR;
        break;
      case download::Client::FailureReason::ABORTED:
      case download::Client::FailureReason::CANCELLED:
        // The client cancelled or aborted it so no need to notify it.
        RemoveDownloadState(guid);
        return;
      default:
        NOTREACHED();
    }

    std::unique_ptr<BackgroundFetchResult> result =
        std::make_unique<BackgroundFetchResult>(
            std::move(guid_to_response_[guid]), base::Time::Now(),
            failure_reason);

    CompleteDownload(guid, std::move(result));
  }

  void OnDownloadSucceeded(const std::string& guid,
                           const download::CompletionInfo& info) override {
    if (!IsDownloadActive(guid)) {
      return;
    }

    std::unique_ptr<BackgroundFetchResult> result;
    if (info.in_memory_data) {
      result = std::make_unique<BackgroundFetchResult>(
          std::move(guid_to_response_[guid]), base::Time::Now(),
          info.in_memory_data);
    } else {
      result = std::make_unique<BackgroundFetchResult>(
          std::move(guid_to_response_[guid]), base::Time::Now(), info.path,
          info.bytes_downloaded);
    }

    CompleteDownload(guid, std::move(result));
  }

  bool CanServiceRemoveDownloadedFile(const std::string& guid,
                                      bool force_delete) override {
    return true;
  }

  void GetUploadData(const std::string& guid,
                     download::GetUploadDataCallback callback) override {
    if (!IsDownloadActive(guid) || !guid_to_request_body_mapping_.at(guid)) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(std::move(callback),
                                    download::DownloadRequestParameters()));
      return;
    }

    client_->GetUploadData(
        guid_to_unique_job_id_mapping_.at(guid), guid,
        base::BindOnce(&WebTestBackgroundFetchDownloadClient::DidGetUploadData,
                       weak_ptr_factory_.GetWeakPtr(), std::move(callback)));
  }

  void DidGetUploadData(
      download::GetUploadDataCallback callback,
      content::BackgroundFetchDelegate::Client::GetUploadDataResponse
          response) {
    download::DownloadRequestParameters params;
    params.url_loader_factory = std::move(response.url_loader_factory);

    if (response.data_pipe_getter) {
      params.post_body = base::MakeRefCounted<network::ResourceRequestBody>();
      params.post_body->AppendDataPipe(std::move(response.data_pipe_getter));
    }
    std::move(callback).Run(std::move(params));
  }

  const base::WeakPtr<content::BackgroundFetchDelegate::Client>& client()
      const {
    return client_;
  }

 private:
  // The download service can still deliver callbacks after cancellation.
  bool IsDownloadActive(const std::string& guid) const {
    return client_ && guid_to_unique_job_id_mapping_.contains(guid);
  }

  void RemoveDownloadState(const std::string& guid) {
    guid_to_unique_job_id_mapping_.erase(guid);
    guid_to_request_body_mapping_.erase(guid);
    guid_to_response_.erase(guid);
  }

  void CompleteDownload(const std::string& guid,
                        std::unique_ptr<BackgroundFetchResult> result) {
    std::string job_id = std::move(guid_to_unique_job_id_mapping_.at(guid));
    RemoveDownloadState(guid);
    client_->OnDownloadComplete(job_id, guid, std::move(result));
  }

  base::WeakPtr<content::BackgroundFetchDelegate::Client> client_;
  base::flat_map<std::string, std::string> guid_to_unique_job_id_mapping_;
  base::flat_map<std::string, bool> guid_to_request_body_mapping_;
  base::flat_map<std::string, std::unique_ptr<content::BackgroundFetchResponse>>
      guid_to_response_;

  base::WeakPtrFactory<WebTestBackgroundFetchDownloadClient> weak_ptr_factory_{
      this};
};

WebTestBackgroundFetchDelegate::WebTestBackgroundFetchDelegate(
    BrowserContext* browser_context)
    : browser_context_(browser_context) {}

WebTestBackgroundFetchDelegate::~WebTestBackgroundFetchDelegate() = default;

void WebTestBackgroundFetchDelegate::GetIconDisplaySize(
    GetIconDisplaySizeCallback callback) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  std::move(callback).Run(gfx::Size(192, 192));
}

void WebTestBackgroundFetchDelegate::CreateDownloadJob(
    base::WeakPtr<Client> client,
    std::unique_ptr<BackgroundFetchDescription> fetch_description) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  // Lazily create the |download_service_| because only very few web tests
  // actually require Background Fetch.
  if (!download_service_) {
    auto clients = std::make_unique<download::DownloadClientMap>();
    auto background_fetch_client =
        std::make_unique<WebTestBackgroundFetchDownloadClient>(client);

    // Store a reference to the client for storing a GUID -> Unique ID mapping.
    background_fetch_client_ = background_fetch_client.get();

    clients->emplace(download::DownloadClient::BACKGROUND_FETCH,
                     std::move(background_fetch_client));

    SimpleFactoryKey* simple_key =
        SimpleKeyMap::GetInstance()->GetForBrowserContext(browser_context_);
    // Use a zero startup delay so web tests do not wait for the default
    // network startup delay (and avoid mutating global FeatureList state while
    // browser threads are running).
    download_service_ = download::BuildInMemoryDownloadService(
        simple_key, std::move(clients), GetNetworkConnectionTracker(),
        base::FilePath(),
        std::make_unique<TestURLLoaderFactoryGetter>(browser_context_),
        base::TimeDelta());
  }

  CHECK(fetch_description);
  const std::string job_id = fetch_description->job_unique_id;
  job_descriptions_.insert_or_assign(job_id, std::move(fetch_description));
}

void WebTestBackgroundFetchDelegate::DownloadUrl(
    const std::string& job_unique_id,
    const std::string& download_guid,
    const std::string& method,
    const GURL& url,
    ::network::mojom::CredentialsMode credentials_mode,
    ::network::mojom::RequestMode request_mode,
    const net::NetworkTrafficAnnotationTag& traffic_annotation,
    const net::HttpRequestHeaders& headers,
    bool has_request_body,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);

  background_fetch_client_->RegisterDownload(download_guid, job_unique_id,
                                             has_request_body);

  download::DownloadParams params;
  params.guid = download_guid;
  params.client = download::DownloadClient::BACKGROUND_FETCH;
  params.request_params.method = method;
  params.request_params.url = url;
  params.request_params.request_headers = headers;
  params.request_params.credentials_mode = credentials_mode;
  if (base::FeatureList::IsEnabled(download::kBackgroundFetchCorsEnforcement)) {
    CHECK(request_mode != network::mojom::RequestMode::kNoCors &&
          request_mode != network::mojom::RequestMode::kNavigate);
    params.request_params.fetch_request_mode = request_mode;
  }
  params.request_params.update_first_party_url_on_redirect = false;
  if (auto it = job_descriptions_.find(job_unique_id);
      it != job_descriptions_.end()) {
    params.request_params.initiator = it->second->origin;
    params.request_params.isolation_info = it->second->isolation_info;
  }
  params.request_params.url_loader_factory = std::move(url_loader_factory);
  params.traffic_annotation =
      net::MutableNetworkTrafficAnnotationTag(traffic_annotation);

  download_service_->StartDownload(std::move(params));
}

void WebTestBackgroundFetchDelegate::Abort(const std::string& job_unique_id) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  job_descriptions_.erase(job_unique_id);

  if (!download_service_) {
    return;
  }

  // Free up download slots so an aborted fetch cannot delay later tests.
  for (const std::string& guid :
       background_fetch_client_->TakeDownloadsForJob(job_unique_id)) {
    download_service_->CancelDownload(guid);
  }
}

void WebTestBackgroundFetchDelegate::MarkJobComplete(
    const std::string& job_unique_id) {
  DCHECK_CURRENTLY_ON(BrowserThread::UI);
  job_descriptions_.erase(job_unique_id);
}

void WebTestBackgroundFetchDelegate::UpdateUI(
    const std::string& job_unique_id,
    const std::optional<std::string>& title,
    const std::optional<SkBitmap>& icon) {
  background_fetch_client_->client()->OnUIUpdated(job_unique_id);
}

}  // namespace content
