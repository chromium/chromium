// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_CONNECTORS_TEST_FAKE_CONTENT_ANALYSIS_DELEGATE_H_
#define CHROME_BROWSER_ENTERPRISE_CONNECTORS_TEST_FAKE_CONTENT_ANALYSIS_DELEGATE_H_

#include <memory>

#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/enterprise/connectors/analysis/content_analysis_delegate.h"
#include "chrome/browser/enterprise/connectors/test/fake_files_request_handler.h"
#include "components/enterprise/common/proto/connectors.pb.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/binary_upload_request.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/clipboard_request_handler.h"
#include "components/enterprise/connectors/core/cloud_content_scanning/common.h"
#include "ui/base/clipboard/clipboard_format_type.h"

namespace content {
class WebContents;
}

namespace enterprise_connectors::test {

// A derivative of ContentAnalysisDelegate that overrides calls to the
// real binary upload service and re-implements them locally.
class FakeContentAnalysisDelegate : public ContentAnalysisDelegate {
 public:
  // Callback that determines the scan status of the file specified.  To
  // simulate a file that passes a scan return a successful response, such
  // as the value returned by SuccessfulResponse().  To simulate a file that
  // does not pass a scan return a failed response, such as the value returned
  // by MalwareResponse() or DlpResponse().
  //
  // For text requests, contents is not empty and path is empty.
  // For print requests, both contents and path are empty.
  using StatusCallback = base::RepeatingCallback<ContentAnalysisResponse(
      const std::string& contents,
      const base::FilePath&)>;

  FakeContentAnalysisDelegate(base::RepeatingClosure delete_closure,
                              StatusCallback status_callback,
                              std::string dm_token,
                              content::WebContents* web_contents,
                              Data data,
                              CompletionCallback callback,
                              DeepScanAccessPoint access_point);
  ~FakeContentAnalysisDelegate() override;

  // Use with ContentAnalysisDelegate::SetFactoryForTesting() to create
  // fake instances of this class.  Note that all but the last three arguments
  // will need to be bound at base::BindRepeating() time.
  static std::unique_ptr<ContentAnalysisDelegate> Create(
      base::RepeatingClosure delete_closure,
      StatusCallback status_callback,
      std::string dm_token,
      content::WebContents* web_contents,
      Data data,
      CompletionCallback callback,
      DeepScanAccessPoint access_point);

  // Sets a delay to have before returning responses. This is used by tests that
  // need to simulate response taking some time.
  static void SetResponseDelay(base::TimeDelta delay);

  // Returns a content analysis response that represents a successful scan and
  // includes the given tags.
  static ContentAnalysisResponse SuccessfulResponse(
      const std::set<std::string>& tags);

  // Returns a content analysis response with a specific malware action.
  static ContentAnalysisResponse MalwareResponse(TriggeredRule::Action action);

  // Returns a content analysis response with a specific DLP action.
  static ContentAnalysisResponse DlpResponse(
      ContentAnalysisResponse::Result::Status status,
      const std::string& rule_name,
      TriggeredRule::Action action);

  // Returns a content analysis response with specific malware and DLP actions.
  static ContentAnalysisResponse MalwareAndDlpResponse(
      TriggeredRule::Action malware_action,
      ContentAnalysisResponse::Result::Status dlp_status,
      const std::string& dlp_rule_name,
      TriggeredRule::Action dlp_action);

  // Sets the BinaryUploadService::Result to use in the next response callback.
  static void SetResponseResult(ScanRequestUploadResult result);

  static void ResetStaticDialogFlagsAndTotalRequestsCount();
  static bool WasDialogShown();
  static bool WasDialogCanceled();
  static bool WasToastShown();
  static int GetTotalAnalysisRequestsCount();

  ContentAnalysisResponse GetStatus(const std::string& contents,
                                    const base::FilePath& path);

  virtual void FakeUploadClipboardDataForDeepScanning(
      ui::ClipboardFormatType format_type,
      std::unique_ptr<BinaryUploadRequest> request);

 protected:
  // Simulates a response from the binary upload service.  the |path|
  // argument is used to call |status_callback_| to determine if the path
  // should succeed or fail.
  void Response(std::string contents,
                base::FilePath path,
                std::unique_ptr<BinaryUploadRequest> request,
                std::optional<FakeFilesRequestHandler::FakeFileRequestCallback>
                    file_request_callback,
                bool is_image_request);

  // ContentAnalysisDelegate overrides.
  bool ShowFinalResultInDialog() override;
  bool ShowFinalResultInToast() override;
  bool CancelDialog() override;
  BinaryUploadService* GetBinaryUploadService() override;

  // Fake upload callback for deep scanning. Virtual to be overridden by other
  // fakes.
  virtual void FakeUploadFileForDeepScanning(
      ScanRequestUploadResult result,
      const base::FilePath& path,
      std::unique_ptr<BinaryUploadRequest> request,
      FakeFilesRequestHandler::FakeFileRequestCallback callback);
  void FakeUploadPageForDeepScanning(
      std::unique_ptr<BinaryUploadRequest> request);

  static ScanRequestUploadResult result_;
  static bool dialog_shown_;
  static bool dialog_canceled_;
  static bool toast_shown_;
  static int64_t total_analysis_requests_count_;

  base::RepeatingClosure delete_closure_;
  StatusCallback status_callback_;
  std::string dm_token_;

  base::WeakPtrFactory<FakeContentAnalysisDelegate> weakptr_factory_{this};
};

}  // namespace enterprise_connectors::test

#endif  // CHROME_BROWSER_ENTERPRISE_CONNECTORS_TEST_FAKE_CONTENT_ANALYSIS_DELEGATE_H_
