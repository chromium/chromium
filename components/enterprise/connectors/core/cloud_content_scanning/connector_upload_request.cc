// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/enterprise/connectors/core/cloud_content_scanning/connector_upload_request.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "build/build_config.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/connector_data_pipe_getter.h"
#include "components/enterprise/connectors/core/features.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

namespace enterprise_connectors {

namespace {

// Synchronously unmaps and closes `file` (which must be non-null). Must run on
// a blocking sequence.
void CloseMemoryMappedFileBlocking(
    std::unique_ptr<ConnectorDataPipeGetter::InternalMemoryMappedFile> file) {
  CHECK(file);
#if BUILDFLAG(IS_POSIX)
  // On POSIX, `~InternalMemoryMappedFile()` either bounces unmapping to a
  // separate async task or skips it when `kEnableCancelUploadOnContentAnalysis`
  // is disabled. Close handles synchronously on this blocking worker instead.
  file->CloseHandles();
#endif
  // On non-POSIX (Windows), resetting `base::MemoryMappedFile` synchronously
  // unmaps the view and closes its mapping and file handles.
  file.reset();
}

}  // namespace

// static
ConnectorUploadRequestFactory* ConnectorUploadRequest::factory_ = nullptr;

ConnectorUploadRequest::ConnectorUploadRequest(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    const GURL& base_url,
    const std::string& metadata,
    const std::string& data,
    ConnectorUploadRequest::DataSource data_source,
    const std::string& histogram_suffix,
    const net::NetworkTrafficAnnotationTag& traffic_annotation,
    Callback callback,
    scoped_refptr<base::SequencedTaskRunner> ui_task_runner)
    : base_url_(base_url),
      metadata_(metadata),
      data_source_(data_source),
      data_(data),
      data_size_(data.size()),
      histogram_suffix_(histogram_suffix),
      callback_(std::move(callback)),
      ui_task_runner_(ui_task_runner),
      url_loader_factory_(url_loader_factory),
      traffic_annotation_(traffic_annotation) {}

ConnectorUploadRequest::ConnectorUploadRequest(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    const GURL& base_url,
    const std::string& metadata,
    const base::FilePath& path,
    uint64_t file_size,
    bool is_obfuscated,
    const std::string& histogram_suffix,
    const net::NetworkTrafficAnnotationTag& traffic_annotation,
    Callback callback,
    scoped_refptr<base::SequencedTaskRunner> ui_task_runner)
    : base_url_(base_url),
      metadata_(metadata),
      data_source_(FILE),
      path_(path),
      data_size_(file_size),
      is_obfuscated_(is_obfuscated),
      histogram_suffix_(histogram_suffix),
      callback_(std::move(callback)),
      ui_task_runner_(ui_task_runner),
      url_loader_factory_(url_loader_factory),
      traffic_annotation_(traffic_annotation) {}

ConnectorUploadRequest::ConnectorUploadRequest(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    const GURL& base_url,
    const std::string& metadata,
    base::ReadOnlySharedMemoryRegion page_region,
    const std::string& histogram_suffix,
    const net::NetworkTrafficAnnotationTag& traffic_annotation,
    Callback callback,
    scoped_refptr<base::SequencedTaskRunner> ui_task_runner)
    : base_url_(base_url),
      metadata_(metadata),
      data_source_(PAGE),
      page_region_(std::move(page_region)),
      data_size_(page_region_.GetSize()),
      histogram_suffix_(histogram_suffix),
      callback_(std::move(callback)),
      ui_task_runner_(ui_task_runner),
      url_loader_factory_(url_loader_factory),
      traffic_annotation_(traffic_annotation) {}

ConnectorUploadRequest::ConnectorUploadRequest(
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    const GURL& base_url,
    const std::string& metadata,
    scoped_refptr<network::ResourceRequestBody> request_body,
    const std::string& histogram_suffix,
    const net::NetworkTrafficAnnotationTag& traffic_annotation,
    Callback callback,
    scoped_refptr<base::SequencedTaskRunner> ui_task_runner)
    : base_url_(base_url),
      metadata_(metadata),
      data_source_(NETWORK_REQUEST),
      request_body_(request_body),
      histogram_suffix_(histogram_suffix),
      callback_(std::move(callback)),
      ui_task_runner_(ui_task_runner),
      url_loader_factory_(url_loader_factory),
      traffic_annotation_(traffic_annotation) {}

ConnectorUploadRequest::~ConnectorUploadRequest() {
  // Take ownership of the file in `data_pipe_getter_` if there is one to close
  // it on another thread since it makes blocking calls. Close unconditionally
  // via `CloseMemoryMappedFileBlocking()` on this blocking worker rather than
  // querying `kUnmapUploadFileBeforeCompletionCallback` during destruction.
  if (!data_pipe_getter_) {
    return;
  }

  auto file = data_pipe_getter_->ReleaseFile();
  if (file) {
    base::ThreadPool::PostTask(
        FROM_HERE, {base::MayBlock()},
        base::BindOnce(&CloseMemoryMappedFileBlocking, std::move(file)));
  }
}

void ConnectorUploadRequest::set_access_token(const std::string& access_token) {
  access_token_ = access_token;
}

void ConnectorUploadRequest::set_request_token(
    const std::string& request_token) {
  request_token_ = request_token;
}

void ConnectorUploadRequest::AssertCalledOnUIThread() {
  DCHECK(ui_task_runner_ && ui_task_runner_->RunsTasksInCurrentSequence());
}

void ConnectorUploadRequest::ReleaseDataPipeFile(
    base::OnceClosure on_released) {
  AssertCalledOnUIThread();
  if (!data_pipe_getter_ || !data_pipe_getter_->is_mmap_file_data_pipe() ||
      !base::FeatureList::IsEnabled(kUnmapUploadFileBeforeCompletionCallback)) {
    std::move(on_released).Run();
    return;
  }

  std::unique_ptr<ConnectorDataPipeGetter::InternalMemoryMappedFile> file =
      data_pipe_getter_->ReleaseFile();
  data_pipe_getter_.reset();
  CHECK(file);

#if BUILDFLAG(IS_WIN)
  // On Windows, active `MapViewOfFile` sections cause `DeleteFileW` /
  // `ReplaceFile` to fail with `ERROR_ACCESS_DENIED`, so wait for the unmap
  // and handle close to finish before running `on_released`.
  base::ThreadPool::PostTaskAndReply(
      FROM_HERE, {base::TaskPriority::USER_VISIBLE, base::MayBlock()},
      base::BindOnce(&CloseMemoryMappedFileBlocking, std::move(file)),
      std::move(on_released));
#else
  // On non-Windows platforms, unlinking or replacing a file succeeds while a
  // mapping is still open, so close it asynchronously without delaying
  // `on_released`.
  base::ThreadPool::PostTask(
      FROM_HERE, {base::TaskPriority::USER_VISIBLE, base::MayBlock()},
      base::BindOnce(&CloseMemoryMappedFileBlocking, std::move(file)));
  std::move(on_released).Run();
#endif
}

}  // namespace enterprise_connectors
