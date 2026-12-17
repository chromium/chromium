// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/download/content/internal/download_driver_impl.h"

#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/trace_event/memory_usage_estimator.h"
#include "components/download/internal/background_service/driver_entry.h"
#include "components/download/internal/background_service/entry_utils.h"
#include "components/download/network/download_http_utils.h"
#include "components/download/public/common/download_features.h"
#include "components/download/public/common/download_interrupt_reasons.h"
#include "components/download/public/common/download_url_parameters.h"
#include "components/download/public/common/simple_download_manager_coordinator.h"
#include "net/http/http_byte_range.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_status_code.h"

namespace download {

namespace {

// Converts a DownloadItem::DownloadState to DriverEntry::State.
DriverEntry::State ToDriverEntryState(
    DownloadItem::DownloadState state) {
  switch (state) {
    case DownloadItem::IN_PROGRESS:
      return DriverEntry::State::IN_PROGRESS;
    case DownloadItem::COMPLETE:
      return DriverEntry::State::COMPLETE;
    case DownloadItem::CANCELLED:
      return DriverEntry::State::CANCELLED;
    case DownloadItem::INTERRUPTED:
      return DriverEntry::State::INTERRUPTED;
    case DownloadItem::MAX_DOWNLOAD_STATE:
      return DriverEntry::State::UNKNOWN;
    default:
      NOTREACHED();
  }
}

FailureType FailureTypeFromInterruptReason(DownloadInterruptReason reason) {
  switch (reason) {
    case DOWNLOAD_INTERRUPT_REASON_FILE_ACCESS_DENIED:
    case DOWNLOAD_INTERRUPT_REASON_FILE_NO_SPACE:
    case DOWNLOAD_INTERRUPT_REASON_FILE_NAME_TOO_LONG:
    case DOWNLOAD_INTERRUPT_REASON_FILE_TOO_LARGE:
    case DOWNLOAD_INTERRUPT_REASON_FILE_VIRUS_INFECTED:
    case DOWNLOAD_INTERRUPT_REASON_FILE_BLOCKED:
    case DOWNLOAD_INTERRUPT_REASON_FILE_SECURITY_CHECK_FAILED:
    case DOWNLOAD_INTERRUPT_REASON_SERVER_UNAUTHORIZED:
    case DOWNLOAD_INTERRUPT_REASON_SERVER_CERT_PROBLEM:
    case DOWNLOAD_INTERRUPT_REASON_SERVER_FORBIDDEN:
    case DOWNLOAD_INTERRUPT_REASON_USER_CANCELED:
      return FailureType::NOT_RECOVERABLE;
    default:
      return FailureType::RECOVERABLE;
  }
}

// Logs interrupt reason when download fails.
void LogDownloadInterruptReason(download::DownloadInterruptReason reason) {
  base::UmaHistogramSparse("Download.Service.Driver.InterruptReason", reason);
}

}  // namespace

// static
DriverEntry DownloadDriverImpl::CreateDriverEntry(
    const DownloadItem* item) {
  DCHECK(item);
  DriverEntry entry;
  entry.guid = item->GetGuid();
  entry.state = ToDriverEntryState(item->GetState());
  entry.paused = item->IsPaused();
  entry.done = item->IsDone();
  entry.bytes_downloaded = item->GetReceivedBytes();
  entry.expected_total_size = item->GetTotalBytes();
  entry.current_file_path =
      item->GetState() == DownloadItem::DownloadState::COMPLETE
          ? item->GetTargetFilePath()
          : item->GetFullPath();
  entry.completion_time = item->GetEndTime();
  entry.response_headers = item->GetResponseHeaders();
  if (entry.response_headers) {
    entry.can_resume =
        entry.response_headers->HasHeaderValue("Accept-Ranges", "bytes") ||
        (entry.response_headers->HasHeader("Content-Range") &&
         entry.response_headers->response_code() == net::HTTP_PARTIAL_CONTENT);
    entry.can_resume &= entry.response_headers->HasStrongValidators();
  } else {
    // If we haven't issued the request yet, treat this like a resume based on
    // the etag and last modified time.
    entry.can_resume =
        !item->GetETag().empty() || !item->GetLastModifiedTime().empty();
  }
  entry.url_chain = item->GetUrlChain();

  if (item->GetState() == DownloadItem::DownloadState::COMPLETE) {
    std::string hash = item->GetHash();
    if (!hash.empty()) {
      entry.hash256 = base::HexEncode(hash);
    }
  }

  return entry;
}

DownloadDriverImpl::DownloadDriverImpl(
    SimpleDownloadManagerCoordinator* download_manager_coordinator,
    const base::FilePath& files_storage_dir)
    : client_(nullptr),
      download_manager_coordinator_(download_manager_coordinator),
      files_storage_dir_(files_storage_dir.StripTrailingSeparators()) {
  DCHECK(download_manager_coordinator_);
  DETACH_FROM_SEQUENCE(sequence_checker_);
}

DownloadDriverImpl::~DownloadDriverImpl() {
  if (download_manager_coordinator_)
    download_manager_coordinator_->GetNotifier()->RemoveObserver(this);

  CHECK(!IsInObserverList());
}

void DownloadDriverImpl::Initialize(DownloadDriver::Client* client) {
  DCHECK(!client_);
  client_ = client;
  DCHECK(client_);

  // |download_manager_| may be shut down. Informs the client.
  if (!download_manager_coordinator_) {
    client_->OnDriverReady(false);
    return;
  }

  download_manager_coordinator_->GetNotifier()->AddObserver(this);

  if (base::FeatureList::IsEnabled(
          download::features::kDeferredDownloadHistoryLoading)) {
    download_manager_coordinator_->WaitForActiveDownloadsInitialization(
        base::BindOnce(&DownloadDriverImpl::NotifyDriverReady,
                       weak_ptr_factory_.GetWeakPtr()));
  }
}

void DownloadDriverImpl::NotifyDriverReady() {
  if (!client_ || is_ready_ || !download_manager_coordinator_) {
    return;
  }
  is_ready_ = true;
  client_->OnDriverReady(true);
}

void DownloadDriverImpl::HardRecover() {
  // TODO(dtrainor, xingliu): Implement recovery for the DownloadManager.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&DownloadDriverImpl::OnHardRecoverComplete,
                                weak_ptr_factory_.GetWeakPtr(), true));
}

bool DownloadDriverImpl::IsReady() const {
  if (base::FeatureList::IsEnabled(
          download::features::kDeferredDownloadHistoryLoading)) {
    return client_ && download_manager_coordinator_ && is_ready_;
  }
  return client_ && download_manager_coordinator_ &&
         download_manager_coordinator_->initialized();
}

void DownloadDriverImpl::Start(
    const RequestParams& request_params,
    const std::string& guid,
    const base::FilePath& file_path,
    scoped_refptr<network::ResourceRequestBody> post_body,
    const net::NetworkTrafficAnnotationTag& traffic_annotation) {
  if (!download_manager_coordinator_ || guid.empty()) {
    return;
  }
  if (!request_params.url.is_valid() ||
      !request_params.url.SchemeIsHTTPOrHTTPS() ||
      !util::IsValidDownloadTargetFilePath(files_storage_dir_, guid,
                                           file_path) ||
      download_manager_coordinator_->GetDownloadByGuid(guid) != nullptr) {
    PostStartFailure(guid);
    return;
  }

  std::unique_ptr<DownloadUrlParameters> download_url_params(
      new DownloadUrlParameters(request_params.url, traffic_annotation));

  for (net::HttpRequestHeaders::Iterator it(request_params.request_headers);
       it.GetNext();) {
    // Range and If-Range are managed by download core instead.
    if (it.name() == net::HttpRequestHeaders::kRange ||
        it.name() == net::HttpRequestHeaders::kIfRange) {
      continue;
    }

    download_url_params->add_request_header(it.name(), it.value());
  }

  if (request_params.request_headers.HasHeader(
          net::HttpRequestHeaders::kRange)) {
    std::optional<net::HttpByteRange> byte_range =
        ParseRangeHeader(request_params.request_headers);
    if (!byte_range.has_value()) {
      PostStartFailure(guid);
      return;
    }
    download_url_params->set_use_if_range(false);
    if (byte_range->IsSuffixByteRange()) {
      download_url_params->set_range_request_offset(
          kInvalidRange, byte_range->suffix_length());
    } else {
      download_url_params->set_range_request_offset(
          byte_range->first_byte_position(), byte_range->last_byte_position());
    }
  }

  download_url_params->set_guid(guid);
  download_url_params->set_transient(true);
  download_url_params->set_disallow_parent_symlinks(true);
  download_url_params->set_method(request_params.method);
  download_url_params->set_credentials_mode(request_params.credentials_mode);
  download_url_params->set_fetch_request_mode(
      request_params.fetch_request_mode);
  download_url_params->set_file_path(file_path);
  if (request_params.fetch_error_body)
    download_url_params->set_fetch_error_body(true);
  download_url_params->set_download_source(
      download::DownloadSource::INTERNAL_API);
  download_url_params->set_post_body(post_body);
  download_url_params->set_cross_origin_redirects(
      network::mojom::RedirectMode::kFollow);
  download_url_params->set_upload_progress_callback(
      base::BindRepeating(&DownloadDriverImpl::OnUploadProgress,
                          weak_ptr_factory_.GetWeakPtr(), guid));
  download_url_params->set_require_safety_checks(
      request_params.require_safety_checks);
  if (request_params.isolation_info) {
    download_url_params->set_isolation_info(
        request_params.isolation_info.value());
  }
  download_url_params->set_update_first_party_url_on_redirect(
      request_params.update_first_party_url_on_redirect);
  if (request_params.initiator) {
    download_url_params->set_initiator(request_params.initiator.value());
  }
  if (request_params.url_loader_factory) {
    download_url_params->set_url_loader_factory(
        request_params.url_loader_factory->Clone());
  }

  download_manager_coordinator_->DownloadUrl(std::move(download_url_params));
}

void DownloadDriverImpl::Remove(const std::string& guid, bool remove_file) {
  if (guid.empty()) {
    return;
  }
  if (download_manager_coordinator_) {
    DownloadItem* item = download_manager_coordinator_->GetDownloadByGuid(guid);
    if (item && !IsValidServiceDownloadItem(item)) {
      return;
    }
  }
  guid_to_remove_.emplace(guid);

  // DownloadItem::Remove will cause the item object removed from memory, post
  // the remove task to avoid the object being accessed in the same call stack.
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&DownloadDriverImpl::DoRemoveDownload,
                     weak_ptr_factory_.GetWeakPtr(), guid, remove_file));
}

void DownloadDriverImpl::DoRemoveDownload(const std::string& guid,
                                          bool remove_file) {
  if (!download_manager_coordinator_)
    return;
  DownloadItem* item = download_manager_coordinator_->GetDownloadByGuid(guid);
  if (!item) {
    return;
  }
  if (!IsValidServiceDownloadItem(item)) {
    guid_to_remove_.erase(guid);
    return;
  }
  // Cancels the download and removes the persisted records in content layer.
  // Remove the download file for completed download.
  if (remove_file) {
    item->DeleteFile(base::DoNothing());
  }
  item->Remove();
}

void DownloadDriverImpl::Pause(const std::string& guid) {
  if (DownloadItem* item = GetValidServiceDownloadItem(guid)) {
    item->Pause();
  }
}

void DownloadDriverImpl::ResumeWithFactory(
    const std::string& guid,
    scoped_refptr<network::SharedURLLoaderFactory> factory,
    const std::optional<url::Origin>& request_initiator,
    const std::optional<net::IsolationInfo>& isolation_info,
    std::optional<::network::mojom::RequestMode> fetch_request_mode) {
  if (DownloadItem* item = GetValidServiceDownloadItem(guid)) {
    if (factory) {
      item->SetURLLoaderFactory(std::move(factory));
    }
    if (request_initiator) {
      item->SetRequestInitiator(request_initiator);
    }
    if (isolation_info) {
      item->SetIsolationInfo(isolation_info);
    }
    if (fetch_request_mode) {
      item->SetFetchRequestMode(*fetch_request_mode);
    }
    item->Resume(true);
  }
}

std::optional<DriverEntry> DownloadDriverImpl::Find(const std::string& guid) {
  if (DownloadItem* item = GetValidServiceDownloadItem(guid)) {
    return CreateDriverEntry(item);
  }
  return std::nullopt;
}

std::set<std::string> DownloadDriverImpl::GetActiveDownloads() {
  std::set<std::string> guids;
  if (!download_manager_coordinator_)
    return guids;

  std::vector<raw_ptr<DownloadItem, DanglingUntriaged>> items;
  download_manager_coordinator_->GetAllDownloads(&items);

  for (download::DownloadItem* item : items) {
    if (guid_to_remove_.contains(item->GetGuid())) {
      continue;
    }
    DriverEntry::State state = ToDriverEntryState(item->GetState());
    if (state == DriverEntry::State::IN_PROGRESS)
      guids.insert(item->GetGuid());
  }

  return guids;
}

size_t DownloadDriverImpl::EstimateMemoryUsage() const {
  return base::trace_event::EstimateMemoryUsage(guid_to_remove_);
}

bool DownloadDriverImpl::IsValidServiceDownloadItem(
    const DownloadItem* item) const {
  if (!item || files_storage_dir_.empty() || !item->IsTransient() ||
      !util::IsValidDownloadGuid(item->GetGuid())) {
    return false;
  }
  const base::FilePath& full_path = item->GetFullPath();
  if (!full_path.empty() &&
      !(item->GetState() == DownloadItem::COMPLETE
            ? util::IsValidDownloadTargetFilePath(files_storage_dir_,
                                                  item->GetGuid(), full_path)
            : util::IsPathInDownloadDirectory(files_storage_dir_, full_path))) {
    return false;
  }
  const base::FilePath& target_path = item->GetTargetFilePath();
  if (!target_path.empty() &&
      !util::IsValidDownloadTargetFilePath(files_storage_dir_, item->GetGuid(),
                                           target_path)) {
    return false;
  }
  const base::FilePath& forced_path = item->GetForcedFilePath();
  if (!forced_path.empty() &&
      !util::IsValidDownloadTargetFilePath(files_storage_dir_, item->GetGuid(),
                                           forced_path)) {
    return false;
  }
  // Reject items with a partial file path (or interrupted items) lacking both
  // a validated target path and forced path, so target determination cannot
  // redirect the download outside `files_storage_dir_`.
  if ((!full_path.empty() || item->GetState() == DownloadItem::INTERRUPTED) &&
      target_path.empty() && forced_path.empty()) {
    return false;
  }
  return item->GetState() != DownloadItem::COMPLETE || !target_path.empty();
}

DownloadItem* DownloadDriverImpl::GetValidServiceDownloadItem(
    const std::string& guid) {
  if (!download_manager_coordinator_ || guid.empty()) {
    return nullptr;
  }
  DownloadItem* item = download_manager_coordinator_->GetDownloadByGuid(guid);
  return IsValidServiceDownloadItem(item) ? item : nullptr;
}

void DownloadDriverImpl::PostStartFailure(const std::string& guid) {
  if (!client_) {
    return;
  }
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&DownloadDriverImpl::NotifyClientOfNonRecoverableFailure,
                     weak_ptr_factory_.GetWeakPtr(), guid));
}

void DownloadDriverImpl::NotifyClientOfNonRecoverableFailure(
    const std::string& guid) {
  if (!client_ || guid_to_remove_.contains(guid)) {
    return;
  }
  DriverEntry entry;
  entry.guid = guid;
  entry.state = DriverEntry::State::CANCELLED;
  entry.done = true;
  client_->OnDownloadFailed(entry, FailureType::NOT_RECOVERABLE);
}

void DownloadDriverImpl::OnDownloadUpdated(
    SimpleDownloadManagerCoordinator* coordinator,
    DownloadItem* item) {
  DCHECK(client_);
  // Blocks the observer call if we asked to remove the download.
  if (guid_to_remove_.find(item->GetGuid()) != guid_to_remove_.end())
    return;

  using DownloadState = DownloadItem::DownloadState;
  DownloadState state = item->GetState();
  download::DownloadInterruptReason reason = item->GetLastReason();
  const bool valid_service_item = IsValidServiceDownloadItem(item);
  DriverEntry entry = CreateDriverEntry(item);

  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&DownloadDriverImpl::NotifyClientOfUpdatedState,
                                weak_ptr_factory_.GetWeakPtr(), entry, state,
                                reason, valid_service_item));
}

void DownloadDriverImpl::NotifyClientOfUpdatedState(
    const DriverEntry& entry,
    download::DownloadItem::DownloadState state,
    download::DownloadInterruptReason reason,
    bool valid_service_item) {
  if (!client_ || guid_to_remove_.contains(entry.guid)) {
    return;
  }
  // Untracked non-service downloads are still forwarded below so the controller
  // can throttle background downloads while external downloads are active.
  // Tracked downloads with invalid DownloadItems must fail cleanly instead of
  // publishing or hanging.
  if (!valid_service_item && client_->IsTrackingDownload(entry.guid)) {
    NotifyClientOfNonRecoverableFailure(entry.guid);
    return;
  }

  if (state == download::DownloadItem::DownloadState::COMPLETE) {
    client_->OnDownloadSucceeded(entry);
  } else if (state == download::DownloadItem::DownloadState::IN_PROGRESS) {
    client_->OnDownloadUpdated(entry);
  } else if (reason != DOWNLOAD_INTERRUPT_REASON_NONE) {
    if (client_->IsTrackingDownload(entry.guid)) {
      LogDownloadInterruptReason(reason);
    }
    client_->OnDownloadFailed(entry, FailureTypeFromInterruptReason(reason));
  }
}

void DownloadDriverImpl::OnDownloadRemoved(
    SimpleDownloadManagerCoordinator* coordinator,
    DownloadItem* download) {
  guid_to_remove_.erase(download->GetGuid());
  // |download| is about to be deleted.
}

void DownloadDriverImpl::OnDownloadCreated(
    SimpleDownloadManagerCoordinator* coordinator,
    DownloadItem* item) {
  if (guid_to_remove_.find(item->GetGuid()) != guid_to_remove_.end()) {
    // Client has removed the download before content persistence layer created
    // the record, remove the download immediately.
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&DownloadDriverImpl::DoRemoveDownload,
                                  weak_ptr_factory_.GetWeakPtr(),
                                  item->GetGuid(), false /* remove_file */));
    return;
  }

  // Listens to all downloads.
  DCHECK(client_);

  if (base::FeatureList::IsEnabled(
          download::features::kDeferredDownloadHistoryLoading)) {
    // Ignore restored historical downloads loaded from disk after active
    // download initialization.
    if (item->GetState() != download::DownloadItem::IN_PROGRESS &&
        !coordinator->has_all_history_downloads()) {
      return;
    }
  }

  const bool valid_service_item = IsValidServiceDownloadItem(item);
  DriverEntry entry = CreateDriverEntry(item);

  // Only notifies the client about new downloads. Existing download data will
  // be loaded before the driver is ready.
  if (IsReady()) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&DownloadDriverImpl::NotifyClientOfCreatedState,
                       weak_ptr_factory_.GetWeakPtr(), entry,
                       valid_service_item));
  }
}

void DownloadDriverImpl::NotifyClientOfCreatedState(const DriverEntry& entry,
                                                    bool valid_service_item) {
  if (!client_ || guid_to_remove_.contains(entry.guid)) {
    return;
  }
  // Forward untracked external downloads for throttling, but drop invalid items
  // that collide with a tracked service GUID.
  if (!valid_service_item && client_->IsTrackingDownload(entry.guid)) {
    return;
  }
  if (IsReady()) {
    client_->OnDownloadCreated(entry);
  }
}

void DownloadDriverImpl::OnUploadProgress(const std::string& guid,
                                          uint64_t bytes_uploaded) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  client_->OnUploadProgress(guid, bytes_uploaded);
}

void DownloadDriverImpl::OnDownloadsInitialized(
    SimpleDownloadManagerCoordinator* coordinator,
    bool active_downloads_only) {
  DCHECK_EQ(download_manager_coordinator_, coordinator);
  DCHECK(download_manager_coordinator_);

  if (base::FeatureList::IsEnabled(
          download::features::kDeferredDownloadHistoryLoading)) {
    NotifyDriverReady();
    return;
  }

  if (!client_)
    return;

  if (is_ready_)
    return;

  client_->OnDriverReady(true);
  is_ready_ = true;
}

void DownloadDriverImpl::OnManagerGoingDown(
    SimpleDownloadManagerCoordinator* coordinator) {
  DCHECK_EQ(download_manager_coordinator_, coordinator);
  if (!is_ready_ && client_) {
    client_->OnDriverReady(false);
  }
  download_manager_coordinator_ = nullptr;
  weak_ptr_factory_.InvalidateWeakPtrs();
}

void DownloadDriverImpl::OnHardRecoverComplete(bool success) {
  client_->OnDriverHardRecoverComplete(success);
}

}  // namespace download
