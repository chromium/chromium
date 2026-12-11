// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_CONNECTORS_CORE_CLOUD_CONTENT_SCANNING_CONNECTOR_UPLOAD_REQUEST_H_
#define COMPONENTS_ENTERPRISE_CONNECTORS_CORE_CLOUD_CONTENT_SCANNING_CONNECTOR_UPLOAD_REQUEST_H_

#include <memory>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/sequenced_task_runner.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/common.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/connector_data_pipe_getter.h"
#include "components/file_access/scoped_file_access.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/resource_request_body.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "url/gurl.h"

namespace network {
class SharedURLLoaderFactory;
class SimpleURLLoader;
}  // namespace network

namespace enterprise_connectors {

class ConnectorUploadRequestFactory;

// This class encapsulates the base class of uploading metadata and file.
// This class is neither movable nor copyable.
class ConnectorUploadRequest {
 public:
  enum DataSource {
    STRING = 0,
    FILE = 1,
    PAGE = 2,
    IMAGE = 3,
    NETWORK_REQUEST = 4,
  };

  using Callback = base::OnceCallback<
      void(bool success, int http_status, const std::string& response_data)>;

  // Makes the passed `factory` the factory used to instantiate a
  // MultipartUploadRequest. Useful for tests.
  static void RegisterFactoryForTests(ConnectorUploadRequestFactory* factory) {
    factory_ = factory;
  }

  // Creates a ConnectorUploadRequest, which will upload `metadata` and `data`
  // to the given `base_url`.
  ConnectorUploadRequest(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      const GURL& base_url,
      const std::string& metadata,
      const std::string& data,
      ConnectorUploadRequest::DataSource data_source,
      const std::string& histogram_suffix,
      const net::NetworkTrafficAnnotationTag& traffic_annotation,
      Callback callback,
      scoped_refptr<base::SequencedTaskRunner> ui_task_runner);

  // Creates a ConnectorUploadRequest, which will upload `metadata` and the file
  // corresponding to `path` to the given `base_url`.
  ConnectorUploadRequest(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      const GURL& base_url,
      const std::string& metadata,
      const base::FilePath& path,
      uint64_t file_size,
      bool is_obfuscated,
      const std::string& histogram_suffix,
      const net::NetworkTrafficAnnotationTag& traffic_annotation,
      Callback callback,
      scoped_refptr<base::SequencedTaskRunner> ui_task_runner);

  // Creates a  ConnectorUploadRequest, which will upload `metadata` and the
  // page in `page_region` to the given `base_url`.
  ConnectorUploadRequest(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      const GURL& base_url,
      const std::string& metadata,
      base::ReadOnlySharedMemoryRegion page_region,
      const std::string& histogram_suffix,
      const net::NetworkTrafficAnnotationTag& traffic_annotation,
      Callback callback,
      scoped_refptr<base::SequencedTaskRunner> ui_task_runner);

  // Creates a  ConnectorUploadRequest, which will upload `metadata` and the
  // network request in `request_body` to the given `base_url`.
  ConnectorUploadRequest(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      const GURL& base_url,
      const std::string& metadata,
      scoped_refptr<network::ResourceRequestBody> request_body,
      const std::string& histogram_suffix,
      const net::NetworkTrafficAnnotationTag& traffic_annotation,
      Callback callback,
      scoped_refptr<base::SequencedTaskRunner> ui_task_runner);

  ConnectorUploadRequest(const ConnectorUploadRequest&) = delete;
  ConnectorUploadRequest& operator=(const ConnectorUploadRequest&) = delete;
  ConnectorUploadRequest(ConnectorUploadRequest&&) = delete;
  ConnectorUploadRequest& operator=(ConnectorUploadRequest&&) = delete;

  virtual ~ConnectorUploadRequest();

  ConnectorDataPipeGetter* data_pipe_getter_for_testing() {
    return data_pipe_getter_.get();
  }

  void set_access_token(const std::string& access_token);

  void set_request_token(const std::string& request_token);

  // Start the upload. This must be called on the UI thread. When complete, this
  // will call `callback_` on the UI thread.
  virtual void Start() = 0;

  // Return the upload protocol and scanning type of the request. E.g.,
  // "Multipart - Pending", "Multipart - Complete", "Resumable - Pending",
  // "Resumable - Metadata only scan", "Resumable - Full content scan".
  virtual std::string GetUploadInfo() = 0;

 protected:
  void AssertCalledOnUIThread();

  // When `kUnmapUploadFileBeforeCompletionCallback` is enabled and
  // `data_pipe_getter_` owns a memory-mapped file, resets `data_pipe_getter_`
  // and posts a blocking task to unmap and close that file. On Windows, waits
  // for the blocking task to complete before running `on_released` on the UI
  // sequence because active `MapViewOfFile` sections cause `DeleteFileW` /
  // `ReplaceFile` to fail with `ERROR_ACCESS_DENIED`. On other platforms, and
  // when no memory-mapped file needs to be released, runs `on_released`
  // immediately.
  void ReleaseDataPipeFile(base::OnceClosure on_released);

  static ConnectorUploadRequestFactory* factory_;

  GURL base_url_;
  std::string metadata_;

  // Indicates what the source of the data to upload is.
  DataSource data_source_;

  // String of content to upload. Only populated for STRING requests.
  std::string data_;

  // Path to read the file to upload. Only populated for FILE requests.
  base::FilePath path_;

  // Memory to upload. Only populated for PAGE requests.
  base::ReadOnlySharedMemoryRegion page_region_;

  // The body of the network request being evaluated. Only populated for
  // NETWORK_REQUEST requests.
  scoped_refptr<network::ResourceRequestBody> request_body_;

  // Size of the file or page region.
  uint64_t data_size_ = 0;

  // Whether the file has been obfuscated. Only populated for FILE requests.
  bool is_obfuscated_ = false;

  // Data pipe getter used to svtream a file or a page. Only populated for the
  // corresponding requests.
  std::unique_ptr<ConnectorDataPipeGetter> data_pipe_getter_;

  // Suffix to be used for common histograms broken out by consumer.
  std::string histogram_suffix_;

  // ContentAnalysisRequest::request_token, used for attaching http header info
  // to the safe browsing debug page.
  std::string request_token_;

  Callback callback_;

  scoped_refptr<base::SequencedTaskRunner> ui_task_runner_;
  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;
  std::unique_ptr<network::SimpleURLLoader> url_loader_;
  net::NetworkTrafficAnnotationTag traffic_annotation_;

  std::string access_token_;

  std::unique_ptr<file_access::ScopedFileAccess> scoped_file_access_;
};

class ConnectorUploadRequestFactory {
 public:
  virtual ~ConnectorUploadRequestFactory() = default;
  virtual std::unique_ptr<ConnectorUploadRequest> CreateStringRequest(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      const GURL& base_url,
      const std::string& metadata,
      const std::string& data,
      ConnectorUploadRequest::DataSource data_source,
      const std::string& histogram_suffix,
      const net::NetworkTrafficAnnotationTag& traffic_annotation,
      ConnectorUploadRequest::Callback callback) = 0;
  virtual std::unique_ptr<ConnectorUploadRequest> CreateFileRequest(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      const GURL& base_url,
      const std::string& metadata,
      ScanRequestUploadResult get_data_result,
      const base::FilePath& path,
      uint64_t file_size,
      bool is_obfuscated,
      const std::string& histogram_suffix,
      const net::NetworkTrafficAnnotationTag& traffic_annotation,
      ConnectorUploadRequest::Callback callback) = 0;
  virtual std::unique_ptr<ConnectorUploadRequest> CreatePageRequest(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      const GURL& base_url,
      const std::string& metadata,
      ScanRequestUploadResult get_data_result,
      base::ReadOnlySharedMemoryRegion page_region,
      const std::string& histogram_suffix,
      const net::NetworkTrafficAnnotationTag& traffic_annotation,
      ConnectorUploadRequest::Callback callback) = 0;
  virtual std::unique_ptr<ConnectorUploadRequest> CreateNetworkRequest(
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      const GURL& base_url,
      const std::string& metadata,
      ScanRequestUploadResult get_data_result,
      scoped_refptr<network::ResourceRequestBody> request_body,
      const std::string& histogram_suffix,
      const net::NetworkTrafficAnnotationTag& traffic_annotation,
      ConnectorUploadRequest::Callback callback) = 0;
};

}  // namespace enterprise_connectors

#endif  // COMPONENTS_ENTERPRISE_CONNECTORS_CORE_CLOUD_CONTENT_SCANNING_CONNECTOR_UPLOAD_REQUEST_H_
