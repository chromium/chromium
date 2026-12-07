// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ENTERPRISE_CONNECTORS_CORE_CLOUD_CONTENT_SCANNING_CLIPBOARD_REQUEST_HANDLER_H_
#define COMPONENTS_ENTERPRISE_CONNECTORS_CORE_CLOUD_CONTENT_SCANNING_CLIPBOARD_REQUEST_HANDLER_H_

#include "components/enterprise/connectors/core/cloud_content_scanning/binary_upload_request.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/clipboard_analysis_request.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/common.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/request_handler_base.h"
#include "ui/base/clipboard/clipboard_format_type.h"

namespace enterprise_connectors {

class ContentAnalysisInfoBase;
class ReportingEventRouter;

// Handles the management of a `ClipboardAnalysisRequest` and reporting for a
// single paste user action. This class should be kept alive by for as long as
// there is a possibility that `ReportWarningBypass` is called, or if scanning
// is cancelled.
class ClipboardRequestHandler : public RequestHandlerBase {
 public:
  using CompletionCallback = base::OnceCallback<void(RequestHandlerResult)>;

  // `format_type` is the clipboard format of `data`. PNG, bitmap, and SVG data
  // is scanned as an image, and every other format is scanned as text.
  static std::unique_ptr<ClipboardRequestHandler> Create(
      ContentAnalysisInfoBase* content_analysis_info,
      BinaryUploadService* upload_service,
      ReportingEventRouter* router,
      GURL url,
      ui::ClipboardFormatType format_type,
      DeepScanAccessPoint access_point,
      ContentMetaData::CopiedTextSource clipboard_source,
      std::string source_content_area_email,
      std::string content_transfer_method,
      std::string data,
      CompletionCallback callback,
      BinaryUploadRequest::BrowserPolicyConnectorGetter policy_getter);

  using TestFactory = base::RepeatingCallback<decltype(Create)>;
  static void SetFactoryForTesting(TestFactory factory);
  static void ResetFactoryForTesting();

  ~ClipboardRequestHandler() override;

  // Called after obtaining a response from `BinaryUploadService`.
  void OnContentAnalysisResponse(ScanRequestUploadResult result,
                                 ContentAnalysisResponse response);

  // RequestHandlerBase:
  void ReportWarningBypass(
      std::optional<std::u16string> user_justification) override;
  DataTransferEventTrigger data_transfer_trigger() const override;

 protected:
  // Calls `BinaryUploadService` with the passed request to obtain a scanning
  // response. Virtual for tests.
  virtual void UploadForDeepScanning(
      std::unique_ptr<ClipboardAnalysisRequest> request);

  ClipboardRequestHandler(
      ContentAnalysisInfoBase* content_analysis_info,
      BinaryUploadService* upload_service,
      ReportingEventRouter* router,
      GURL url,
      ui::ClipboardFormatType format_type,
      DeepScanAccessPoint access_point,
      ContentMetaData::CopiedTextSource clipboard_source,
      std::string source_content_area_email,
      std::string content_transfer_method,
      std::string data,
      CompletionCallback callback,
      BinaryUploadRequest::BrowserPolicyConnectorGetter policy_getter);

  // Protected instead of private for test sub-classes.
  ui::ClipboardFormatType format_type_;

 private:
  // RequestHandlerBase:
  bool UploadDataImpl() override;

  // Returns true if the data to scan is an image.
  bool IsImage() const;

  // The bytes of the text or image to scan. This will be moved for scanning, so
  // don't assumed this is still valid data for code that runs afterwards
  // (response handling, reporting).
  std::string data_;

  // The total bytes of the pasted text or image. This is stored separately from
  // `data_` as it will have moved for scanning.
  size_t content_size_ = 0;

  ContentMetaData::CopiedTextSource clipboard_source_;
  std::string source_content_area_email_;
  std::string content_transfer_method_;
  raw_ptr<ReportingEventRouter> reporting_event_router_ = nullptr;

  // The response obtained by `OnContentAnalysisResponse()`. This might be left
  // unchanged in error cases where a proper response couldn't be obtained.
  ContentAnalysisResponse response_;

  // Called after a response has been obtained from scanning, or if an error
  // `BinaryUploadService::Result` was received.
  CompletionCallback callback_;

  BinaryUploadRequest::BrowserPolicyConnectorGetter browser_policy_getter_;

  base::WeakPtrFactory<ClipboardRequestHandler> weak_ptr_factory_{this};
};

}  // namespace enterprise_connectors

#endif  // COMPONENTS_ENTERPRISE_CONNECTORS_CORE_CLOUD_CONTENT_SCANNING_CLIPBOARD_REQUEST_HANDLER_H_
