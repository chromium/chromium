// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_SAFE_BROWSING_DOWNLOAD_PROTECTION_DEEP_SCANNING_METADATA_H_
#define CHROME_BROWSER_SAFE_BROWSING_DOWNLOAD_PROTECTION_DEEP_SCANNING_METADATA_H_

#include <optional>

#include "base/files/file_path.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "chrome/browser/download/download_item_warning_data.h"
#include "chrome/browser/safe_browsing/download_protection/download_protection_util.h"
#include "chrome/browser/safe_browsing/download_protection/download_request_maker.h"
#include "components/download/public/common/download_danger_type.h"
#include "components/download/public/common/download_item.h"
#include "components/enterprise/connectors/core/common.h"
#include "components/safe_browsing/core/common/proto/csd.pb.h"
#include "content/public/browser/browser_context.h"
#include "url/gurl.h"

namespace content {
class WebContents;
}  // namespace content

namespace safe_browsing {

// Download metadata interface with the subset of methods needed for safe
// browsing deep scanning operations.
class DeepScanningMetadata {
 public:
  // Wraps a `ScopedObservation` in order to stop observing when the metadata or
  // the observer is destroyed.
  class DownloadScopedObservation {
   public:
    DownloadScopedObservation(DeepScanningMetadata* metadata,
                              download::DownloadItem::Observer* observer);
    ~DownloadScopedObservation();

    void Stop();
    void Observe(download::DownloadItem* source);

   private:
    std::unique_ptr<base::ScopedObservation<download::DownloadItem,
                                            download::DownloadItem::Observer>>
        observation_;
    raw_ptr<DeepScanningMetadata> metadata_;
  };

  virtual ~DeepScanningMetadata() = default;

  // File metadata accessor methods used in deep scanning.
  virtual content::BrowserContext* GetBrowserContext() const = 0;
  virtual safe_browsing::ReferrerChain GetReferrerChain() const = 0;
  virtual const base::FilePath& GetFullPath() const = 0;
  virtual const base::FilePath& GetTargetFilePath() const = 0;
  virtual const std::string& GetHash() const = 0;
  virtual int64_t GetTotalBytes() const = 0;
  virtual std::string GetMimeType() const = 0;
  virtual const GURL& GetURL() const = 0;
  virtual const GURL& GetTabUrl() const = 0;
  virtual bool HasUserGesture() const = 0;
  virtual bool IsObfuscated() const = 0;
  // Makes `IsObfuscated()` return false. Call this before deobfuscating so the
  // file is not deobfuscated twice, which fails and cancels the download.
  virtual void MarkDeobfuscated() = 0;
  virtual bool IsTopLevelEncryptedArchive() const = 0;
  virtual bool IsForDownloadItem(download::DownloadItem* download) const = 0;

  // Returns danger type before deep scanning begins, and used as a fallback
  // value if deep scanning fails or is interrupted.
  // For `DownloadItem`, danger type is updated with `DownloadCheckResult` when
  // content checks are completed.
  virtual download::DownloadDangerType GetDangerType() const = 0;

  // Converts pre-scan danger type to the corresponding event result.
  virtual enterprise_connectors::EventResult GetPreScanEventResult(
      download::DownloadDangerType danger_type) const = 0;

  // Populates download request fields from download metadata.
  virtual std::unique_ptr<DownloadRequestMaker>
  CreateDownloadRequestFromMetadata(
      scoped_refptr<BinaryFeatureExtractor> binary_feature_extractor) const = 0;

  // Methods currently only relevant to deep scan requests on `DownloadItem`.
  virtual void SetDeepScanTrigger(
      DownloadItemWarningData::DeepScanTrigger trigger) const {}
  virtual void SetHasIncorrectPassword(bool has_incorrect_password) const {}
  virtual void OpenDownload() const {}

  // Show deep scan prompt for password for encrypted archives.
  virtual void PromptForPassword() const {}

  // Attaches file metadata to corresponding scanning response for
  // `DownloadItem`.
  virtual void AddScanResultMetadata(
      const enterprise_connectors::FileMetadata& file_metadata) const {}

  // Makes `observer` start observing this metadata's underlying DownloadItem.
  // Returns a `DownloadScopedObservation` object that will stop the observation
  // when destroyed.
  // IMPORTANT: The returned `DownloadScopedObservation` must be destroyed
  // before this `DeepScanningMetadata` to avoid potential use-after-free
  // issues.
  virtual std::unique_ptr<DownloadScopedObservation> GetDownloadObservation(
      download::DownloadItem::Observer* observer) = 0;

  // Removes the observation from the internal tracking.
  // Called by `DownloadScopedObservation` when it's destroyed.
  virtual void RemoveObservation(download::DownloadItem::Observer* observer) {}

  // Runs download callback with appropriate deep scan result.
  virtual void ProcessScanResult(DownloadCheckResultReason reason,
                                 DownloadCheckResult deep_scan_result) = 0;

  // Returns the list of URLs ordered from the frame that initiated the download
  // up to the top-level frame. The first element is the URL of the frame
  // containing the download link, not the URL of the file itself.
  virtual google::protobuf::RepeatedPtrField<std::string> CollectFrameUrls()
      const = 0;

  // Returns the web contents the download originated from. This can return
  // nullptr, for example in cases when the tab that opened the download was
  // closed.
  virtual content::WebContents* web_contents() const = 0;

  // Returns info about the extension that initiated the download, if known.
  // Defaults to `std::nullopt`.
  virtual std::optional<ExtensionTelemetryReportRequest::ExtensionInfo>
  extension_initiator() const;

  // Returns the content area account captured when the download was created,
  // which can be empty, or `std::nullopt` if none was captured. Defaults to
  // `std::nullopt`.
  virtual std::optional<std::string> captured_content_area_account_email()
      const;

 protected:
  // Potentially overrides the deep scan result based on verdict reason and
  // precedence.
  DownloadCheckResult MaybeOverrideScanResult(
      DownloadCheckResultReason reason,
      DownloadCheckResult deep_scan_result);
};

}  // namespace safe_browsing

#endif  // CHROME_BROWSER_SAFE_BROWSING_DOWNLOAD_PROTECTION_DEEP_SCANNING_METADATA_H_
