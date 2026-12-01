// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/pasteboard_content_handler_ios.h"

#import "base/barrier_closure.h"
#import "base/functional/bind.h"
#import "base/metrics/histogram_functions.h"
#import "components/enterprise/connectors/core/cloud_content_scanning/clipboard_request_handler.h"
#import "components/policy/core/browser/browser_policy_connector.h"
#import "ios/chrome/browser/enterprise/cloud_content_scanning/model/paste_protection_metrics.h"
#import "ios/chrome/browser/enterprise/connectors/analysis/content_analysis_info.h"
#import "ios/chrome/browser/policy/model/browser_policy_connector_ios.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ui/base/clipboard/clipboard_format_type.h"

namespace enterprise_connectors {

namespace {

void RecordScanResultMetrics(const RequestHandlerResultActionLevel& level) {
  switch (level) {
    // `kNotScan` means clipboard content was empty.
    case RequestHandlerResultActionLevel::kNotScan:
    case RequestHandlerResultActionLevel::kAudit:
      base::UmaHistogramEnumeration(
          kIOSPasteProtectionScanTriggeredEventResultHistogram,
          EnterprisePasteProtectionEventResult::kAllow);
      break;
    case RequestHandlerResultActionLevel::kWarn:
      base::UmaHistogramEnumeration(
          kIOSPasteProtectionScanTriggeredEventResultHistogram,
          EnterprisePasteProtectionEventResult::kWarn);
      break;
    case RequestHandlerResultActionLevel::kBlock:
      base::UmaHistogramEnumeration(
          kIOSPasteProtectionScanTriggeredEventResultHistogram,
          EnterprisePasteProtectionEventResult::kBlock);
      break;
  }
}

}  // namespace

PasteboardContentHandlerIOS::PasteboardContentHandlerIOS(
    PasteboardInfo pasteboard_info,
    BinaryUploadService* upload_service,
    ReportingEventRouter* router,
    ContentMetaData::CopiedTextSource copied_source,
    std::unique_ptr<ContentAnalysisInfo> content_analysis_info,
    base::RepeatingCallback<policy::BrowserPolicyConnector*()> policy_callback,
    base::OnceCallback<void(RequestHandlerResult)> result_callback)
    : pasteboard_info_(std::move(pasteboard_info)),
      upload_service_(upload_service),
      router_(router),
      copied_source_(copied_source),
      content_analysis_info_(std::move(content_analysis_info)),
      policy_callback_(std::move(policy_callback)),
      result_callback_(std::move(result_callback)) {
  CHECK(content_analysis_info_);
}

PasteboardContentHandlerIOS::~PasteboardContentHandlerIOS() = default;

void PasteboardContentHandlerIOS::StartContentAnalysisRequest() {
  // This should not be called when there is an ongoing scan request.
  CHECK(!text_request_handler_);
  CHECK(!image_request_handler_);

  // This will only call OnGetRequestHandlerResults when both text request
  // and image request have received their respective scan result.
  base::RepeatingClosure barrier_closure = base::BarrierClosure(
      2U,
      base::BindOnce(&PasteboardContentHandlerIOS::OnGetRequestHandlerResults,
                     weak_ptr_factory_.GetWeakPtr()));

  // Start the timer to record how long it takes to upload the content before
  // receiving the scan result.
  scan_start_time_ = base::TimeTicks::Now();

  if (!pasteboard_info_.text.empty()) {
    base::UmaHistogramEnumeration(
        kIOSPasteProtectionScanTriggeredScanTypeHistogram,
        EnterprisePasteProtectionScanType::kText);

    text_request_handler_ = ClipboardRequestHandler::Create(
        content_analysis_info_.get(), upload_service_, router_,
        pasteboard_info_.destination_url,
        // `text` concatenates every text representation in the pasteboard.
        ui::ClipboardFormatType::PlainTextType(), DeepScanAccessPoint::PASTE,
        copied_source_, content_analysis_info_->GetContentAreaAccountEmail(),
        /*content_transfer_method=*/"", std::move(pasteboard_info_.text),
        base::BindOnce(&PasteboardContentHandlerIOS::OnGetTextResult,
                       weak_ptr_factory_.GetWeakPtr())
            .Then(barrier_closure),
        policy_callback_);
    text_request_handler_->UploadData();
  } else {
    text_result_.final_result = FinalContentAnalysisResult::SUCCESS;
    text_result_action_ = RequestHandlerResultActionLevel::kNotScan;
    barrier_closure.Run();
  }

  if (!pasteboard_info_.image.empty()) {
    base::UmaHistogramEnumeration(
        kIOSPasteProtectionScanTriggeredScanTypeHistogram,
        EnterprisePasteProtectionScanType::kImage);

    image_request_handler_ = ClipboardRequestHandler::Create(
        content_analysis_info_.get(), upload_service_, router_,
        pasteboard_info_.destination_url, ui::ClipboardFormatType::PngType(),
        DeepScanAccessPoint::PASTE, copied_source_,
        content_analysis_info_->GetContentAreaAccountEmail(),
        /*content_transfer_method=*/"", std::move(pasteboard_info_.image),
        base::BindOnce(&PasteboardContentHandlerIOS::OnGetImageResult,
                       weak_ptr_factory_.GetWeakPtr())
            .Then(barrier_closure),
        policy_callback_);
    image_request_handler_->UploadData();
  } else {
    image_result_.final_result = FinalContentAnalysisResult::SUCCESS;
    image_result_action_ = RequestHandlerResultActionLevel::kNotScan;
    barrier_closure.Run();
  }
}

void PasteboardContentHandlerIOS::OnGetTextResult(RequestHandlerResult result) {
  text_result_ = std::move(result);
  text_result_action_ = ResultToActionLevel(text_result_);
}

void PasteboardContentHandlerIOS::OnGetImageResult(
    RequestHandlerResult result) {
  image_result_ = std::move(result);
  image_result_action_ = ResultToActionLevel(image_result_);
}

void PasteboardContentHandlerIOS::OnGetRequestHandlerResults() {
  // Record the time after we receive both the scan results.
  base::UmaHistogramTimes(kIOSPasteProtectionScanTriggeredScanTimeHistogram,
                          base::TimeTicks::Now() - scan_start_time_);

  // Provide the highest action result (kBlock > kWarn > kAudit).
  if (text_result_action_ > image_result_action_) {
    RecordScanResultMetrics(text_result_action_);
    std::move(result_callback_).Run(std::move(text_result_));
  } else if (image_result_action_ > text_result_action_) {
    RecordScanResultMetrics(image_result_action_);
    std::move(result_callback_).Run(std::move(image_result_));
  } else {
    // Default to `text_result_` when both of image and text strings are empty.
    RecordScanResultMetrics(text_result_action_);
    std::move(result_callback_).Run(std::move(text_result_));
  }
}

void PasteboardContentHandlerIOS::ReportWarningBypass() {
  if (text_result_action_ == RequestHandlerResultActionLevel::kWarn) {
    text_request_handler_->ReportWarningBypass(
        /*user_justification=*/std::nullopt);
    base::UmaHistogramBoolean(
        kIOSPasteProtectionScanTriggeredWarningBypassedHistogram, true);
  }

  if (image_result_action_ == RequestHandlerResultActionLevel::kWarn) {
    image_request_handler_->ReportWarningBypass(
        /*user_justification=*/std::nullopt);
    base::UmaHistogramBoolean(
        kIOSPasteProtectionScanTriggeredWarningBypassedHistogram, true);
  }
}

}  // namespace enterprise_connectors
