// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_DOWNLOAD_CONTENT_INTERNAL_DOWNLOAD_DRIVER_IMPL_H_
#define COMPONENTS_DOWNLOAD_CONTENT_INTERNAL_DOWNLOAD_DRIVER_IMPL_H_

#include <memory>
#include <set>
#include <string>

#include "base/files/file_path.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "components/download/internal/background_service/download_driver.h"
#include "components/download/public/background_service/download_params.h"
#include "components/download/public/common/all_download_event_notifier.h"
#include "net/traffic_annotation/network_traffic_annotation.h"

namespace download {

class SimpleDownloadManagerCoordinator;

struct DriverEntry;

// Aggregates and handles all interaction between download service and content
// download logic.
class DownloadDriverImpl : public DownloadDriver,
                           public AllDownloadEventNotifier::Observer {
 public:
  // Creates a driver entry based on a download item.
  static DriverEntry CreateDriverEntry(const download::DownloadItem* item);

  // Creates the driver. Service-managed `DownloadItem`s must be transient and
  // have paths contained within the non-empty `files_storage_dir`.
  DownloadDriverImpl(
      SimpleDownloadManagerCoordinator* download_manager_coordinator,
      const base::FilePath& files_storage_dir);

  DownloadDriverImpl(const DownloadDriverImpl&) = delete;
  DownloadDriverImpl& operator=(const DownloadDriverImpl&) = delete;

  ~DownloadDriverImpl() override;

  // DownloadDriver implementation.
  void Initialize(DownloadDriver::Client* client) override;
  void HardRecover() override;
  bool IsReady() const override;
  void Start(
      const RequestParams& request_params,
      const std::string& guid,
      const base::FilePath& file_path,
      scoped_refptr<network::ResourceRequestBody> post_body,
      const net::NetworkTrafficAnnotationTag& traffic_annotation) override;
  void Remove(const std::string& guid, bool remove_file) override;
  void Pause(const std::string& guid) override;
  void ResumeWithFactory(
      const std::string& guid,
      scoped_refptr<network::SharedURLLoaderFactory> factory,
      const std::optional<url::Origin>& request_initiator,
      const std::optional<net::IsolationInfo>& isolation_info,
      std::optional<::network::mojom::RequestMode> fetch_request_mode) override;
  std::optional<DriverEntry> Find(const std::string& guid) override;
  std::set<std::string> GetActiveDownloads() override;
  size_t EstimateMemoryUsage() const override;

 private:
  // content::AllDownloadEventNotifier::Observer implementation.
  void OnDownloadsInitialized(SimpleDownloadManagerCoordinator* coordinator,
                              bool active_downloads_only) override;
  void OnManagerGoingDown(
      SimpleDownloadManagerCoordinator* coordinator) override;
  void OnDownloadCreated(SimpleDownloadManagerCoordinator* coordinator,
                         download::DownloadItem* item) override;
  void OnDownloadUpdated(SimpleDownloadManagerCoordinator* coordinator,
                         download::DownloadItem* item) override;
  void OnDownloadRemoved(SimpleDownloadManagerCoordinator* coordinator,
                         download::DownloadItem* item) override;

  // Returns true if `item` is non-null and represents a transient service
  // download with a valid GUID and paths contained within `files_storage_dir_`
  // (with a non-empty target path once complete). Returns false if `item` is
  // `nullptr`.
  bool IsValidServiceDownloadItem(const download::DownloadItem* item) const;

  // Returns the DownloadItem for `guid` if it exists and satisfies
  // `IsValidServiceDownloadItem()`, or nullptr otherwise.
  download::DownloadItem* GetValidServiceDownloadItem(const std::string& guid);

  // Posts a task to notify `client_` of a non-recoverable failure for `guid`.
  void PostStartFailure(const std::string& guid);

  // Notifies `client_` of a non-recoverable failure for `guid` unless it is
  // already queued for removal.
  void NotifyClientOfNonRecoverableFailure(const std::string& guid);

  void NotifyClientOfUpdatedState(const DriverEntry& entry,
                                  download::DownloadItem::DownloadState state,
                                  download::DownloadInterruptReason reason,
                                  bool valid_service_item);
  void NotifyClientOfCreatedState(const DriverEntry& entry,
                                  bool valid_service_item);

  void OnUploadProgress(const std::string& guid, uint64_t bytes_uploaded);

  void NotifyDriverReady();

  void OnHardRecoverComplete(bool success);

  // Remove the download, used to be posted to the task queue.
  void DoRemoveDownload(const std::string& guid, bool remove_file);

  // The client that receives updates from low level download logic.
  raw_ptr<DownloadDriver::Client> client_;

  // Pending guid set of downloads that will be removed soon.
  std::set<std::string> guid_to_remove_;

  // Coordinator for handling the actual download when |download_manager_| is
  // no longer used.
  raw_ptr<SimpleDownloadManagerCoordinator> download_manager_coordinator_;

  // Directory containing files managed by BackgroundDownloadService.
  const base::FilePath files_storage_dir_;

  // Whether this object is ready to handle download requests.
  bool is_ready_ = false;

  SEQUENCE_CHECKER(sequence_checker_);

  // Only used to post tasks on the same thread.
  base::WeakPtrFactory<DownloadDriverImpl> weak_ptr_factory_{this};
};

}  // namespace download

#endif  // COMPONENTS_DOWNLOAD_CONTENT_INTERNAL_DOWNLOAD_DRIVER_IMPL_H_
