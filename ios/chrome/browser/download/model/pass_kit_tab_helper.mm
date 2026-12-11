// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/model/pass_kit_tab_helper.h"

#import <PassKit/PassKit.h>

#import <algorithm>
#import <cstdint>
#import <optional>
#import <string>
#import <utility>

#import "base/check_op.h"
#import "base/files/file_path.h"
#import "base/memory/ptr_util.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/histogram_macros.h"
#import "base/numerics/safe_conversions.h"
#import "ios/chrome/browser/download/model/pass_kit_tab_helper_delegate.h"
#import "ios/chrome/browser/shared/model/utils/mime_type_util.h"
#import "ios/chrome/browser/shared/public/commands/web_content_commands.h"
#import "ios/web/public/download/download_task.h"
#import "ios/web/public/navigation/navigation_context.h"

BASE_FEATURE(kIOSPassKitDownloadSizeLimit, base::FEATURE_ENABLED_BY_DEFAULT);

constexpr base::FeatureParam<int> kIOSPassKitDownloadSizeLimitBytes{
    &kIOSPassKitDownloadSizeLimit, "max_bytes", kMaxPassKitDownloadBytes};

namespace {

// Returns the active PassKit download/unzip size limit in bytes, or
// `std::nullopt` when `kIOSPassKitDownloadSizeLimit` is disabled. Non-positive
// parameter values fall back to `kMaxPassKitDownloadBytes`.
std::optional<int> GetPassKitDownloadSizeLimitBytes() {
  if (!base::FeatureList::IsEnabled(kIOSPassKitDownloadSizeLimit)) {
    return std::nullopt;
  }
  const int param_bytes = kIOSPassKitDownloadSizeLimitBytes.Get();
  return param_bytes > 0 ? param_bytes : kMaxPassKitDownloadBytes;
}

// Returns DownloadPassKitResult for the given competed download task http code.
DownloadPassKitResult GetUmaHttpResult(web::DownloadTask* task) {
  if (task->GetHttpCode() == 401 || task->GetHttpCode() == 403) {
    return DownloadPassKitResult::kUnauthorizedFailure;
  }

  if (task->GetMimeType() != kPkPassMimeType &&
      task->GetMimeType() != kPkBundledPassMimeType) {
    return DownloadPassKitResult::kWrongMimeTypeFailure;
  }

  if (task->GetErrorCode()) {
    return DownloadPassKitResult::kOtherFailure;
  }

  return DownloadPassKitResult::kSuccessful;
}

// Returns the task's larger byte count if it exceeds the active PassKit
// download size limit, or `std::nullopt` otherwise.
std::optional<int64_t> DownloadExceededSizeLimitBytes(
    const web::DownloadTask* task) {
  const std::optional<int> limit = GetPassKitDownloadSizeLimitBytes();
  if (!limit.has_value()) {
    return std::nullopt;
  }
  const int64_t download_bytes =
      std::max(task->GetTotalBytes(), task->GetReceivedBytes());
  return download_bytes > *limit ? std::optional<int64_t>(download_bytes)
                                 : std::nullopt;
}

// Records the size (in MiB) of a PassKit download rejected for exceeding the
// active size limit.
void RecordDownloadSizeLimitExceeded(int64_t bytes) {
  base::UmaHistogramMemoryMB(kIOSPassKitDownloadExceededSizeLimitHistogram,
                             base::saturated_cast<int>(bytes / (1024 * 1024)));
}

// Returns the UMA result histogram name for `mime_type`, falling back to
// `kUmaDownloadPassKitResult` for non-bundled MIME types.
const char* GetHistogramNameForMimeType(const std::string& mime_type) {
  return mime_type == kPkBundledPassMimeType ? kUmaDownloadBundledPassKitResult
                                             : kUmaDownloadPassKitResult;
}

// Maps `DownloadPassKitResult::kSuccessful` to `kDownloadSizeLimitExceeded`
// when rejecting a download exceeding the size limit, while preserving prior
// HTTP, network, or MIME-type failure results.
DownloadPassKitResult SizeLimitExceededUmaResult(
    DownloadPassKitResult uma_result) {
  return uma_result == DownloadPassKitResult::kSuccessful
             ? DownloadPassKitResult::kDownloadSizeLimitExceeded
             : uma_result;
}

}  // namespace

#pragma mark - Initialization

PassKitTabHelper::PassKitTabHelper(web::WebState* web_state)
    : web_state_(web_state) {
  CHECK(web_state_);
  web_state_observation_.Observe(web_state);
}

PassKitTabHelper::~PassKitTabHelper() {
  CancelPendingDownloads();
}

#pragma mark - Public

void PassKitTabHelper::Download(std::unique_ptr<web::DownloadTask> task) {
  DCHECK(task->GetMimeType() == kPkPassMimeType ||
         task->GetMimeType() == kPkBundledPassMimeType);
  // Drop hidden-tab downloads to prevent background tabs from presenting
  // PassKit UI over another origin when later shown.
  if (!web_state_->IsVisible()) {
    return;
  }
  CancelPendingDownloads();
  // Reject downloads whose declared size already exceeds the active size limit
  // before starting the transfer.
  if (const std::optional<int64_t> exceeded_bytes =
          DownloadExceededSizeLimitBytes(task.get())) {
    RecordDownloadSizeLimitExceeded(*exceeded_bytes);
    OnDownloadDataAllRead(GetHistogramNameForMimeType(task->GetMimeType()),
                          DownloadPassKitResult::kDownloadSizeLimitExceeded,
                          nil);
    return;
  }
  // Start may call OnDownloadUpdated immediately, so store `task_` first.
  task_ = std::move(task);
  task_->AddObserver(this);
  task_->Start(base::FilePath());
}

void PassKitTabHelper::SetWebContentsHandler(id<WebContentCommands> handler) {
  handler_ = handler;
}

#pragma mark - WebStateObserver

void PassKitTabHelper::WasHidden(web::WebState* web_state) {
  CHECK_EQ(web_state_, web_state);
  // Cancel in-flight downloads and pending async callbacks (e.g., `.pkpasses`
  // unzips) when the tab leaves the foreground so they cannot complete in the
  // background and unexpectedly present PassKit UI if the user later returns.
  CancelPendingDownloads();
}

void PassKitTabHelper::DidStartNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  CHECK_EQ(web_state_, web_state);
  if (!navigation_context->IsSameDocument()) {
    CancelPendingDownloads();
  }
}

void PassKitTabHelper::DidFinishNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  CHECK_EQ(web_state_, web_state);
  if (navigation_context->HasCommitted() &&
      !navigation_context->IsSameDocument()) {
    CancelPendingDownloads();
  }
}

#pragma mark - DownloadTaskObserver

void PassKitTabHelper::OnDownloadUpdated(web::DownloadTask* updated_task) {
  CHECK_EQ(task_.get(), updated_task);

  // Abort downloads exceeding the size limit mid-flight (e.g. chunked
  // transfers) and before `GetResponseData()` reads the file into memory.
  if (const std::optional<int64_t> exceeded_bytes =
          DownloadExceededSizeLimitBytes(updated_task)) {
    const char* histogram =
        GetHistogramNameForMimeType(updated_task->GetMimeType());
    DownloadPassKitResult uma_result =
        SizeLimitExceededUmaResult(GetUmaHttpResult(updated_task));
    if (uma_result == DownloadPassKitResult::kDownloadSizeLimitExceeded) {
      RecordDownloadSizeLimitExceeded(*exceeded_bytes);
    }
    CancelPendingDownloads();
    OnDownloadDataAllRead(histogram, uma_result, nil);
    return;
  }

  if (!updated_task->IsDone()) {
    return;
  }

  std::unique_ptr<web::DownloadTask> task = std::move(task_);
  task->RemoveObserver(this);

  DownloadPassKitResult uma_result = GetUmaHttpResult(task.get());

  if (task->GetMimeType() == kPkBundledPassMimeType) {
    task->GetResponseData(
        base::BindOnce(&PassKitTabHelper::OnDownloadBundledPassesDataRead,
                       weak_factory_.GetWeakPtr(), uma_result));
  } else {
    task->GetResponseData(
        base::BindOnce(&PassKitTabHelper::OnDownloadPassDataRead,
                       weak_factory_.GetWeakPtr(), uma_result));
  }
}

#pragma mark - Private

void PassKitTabHelper::CancelPendingDownloads() {
  weak_factory_.InvalidateWeakPtrs();
  if (std::unique_ptr<web::DownloadTask> task = std::move(task_)) {
    task->RemoveObserver(this);
    if (!task->IsDone()) {
      task->Cancel();
    }
  }
}

void PassKitTabHelper::OnDownloadBundledPassesDataRead(
    DownloadPassKitResult uma_result,
    NSData* data) {
  const std::optional<int> max_bytes = GetPassKitDownloadSizeLimitBytes();
  UnzipData(data,
            max_bytes ? std::optional<uint64_t>(
                            base::checked_cast<uint64_t>(*max_bytes))
                      : std::nullopt,
            base::BindOnce(&PassKitTabHelper::OnUnzipCompleted,
                           weak_factory_.GetWeakPtr(), uma_result));
}

void PassKitTabHelper::OnDownloadPassDataRead(DownloadPassKitResult uma_result,
                                              NSData* data) {
  NSArray<NSData*>* results = data ? @[ data ] : nil;
  OnDownloadDataAllRead(kUmaDownloadPassKitResult, uma_result, results);
}

void PassKitTabHelper::OnDownloadDataAllRead(std::string uma_histogram,
                                             DownloadPassKitResult uma_result,
                                             NSArray<NSData*>* all_data) {
  // Drop presentations if the tab is no longer visible to avoid presenting
  // Wallet UI over another tab or wasting main-thread parsing work.
  if (!web_state_->IsVisible()) {
    return;
  }

  NSMutableArray<PKPass*>* passes = [NSMutableArray array];
  for (NSData* data in all_data) {
    // TODO(crbug.com/40283195): This should happen on background thread.
    PKPass* pass = [[PKPass alloc] initWithData:data error:nil];
    if (pass) {
      [passes addObject:pass];
    } else if (uma_result == DownloadPassKitResult::kSuccessful) {
      uma_result = DownloadPassKitResult::kParsingFailure;
    }
  }
  if (passes.count > 0 &&
      uma_result == DownloadPassKitResult::kParsingFailure) {
    uma_result = DownloadPassKitResult::kPartialFailure;
  }

  [handler_ showDialogForPassKitPasses:passes];

  base::UmaHistogramEnumeration(uma_histogram, uma_result);
}

void PassKitTabHelper::OnUnzipCompleted(DownloadPassKitResult uma_result,
                                        UnzipResultData result) {
  if (result.error && uma_result == DownloadPassKitResult::kSuccessful) {
    const bool limit_exceeded =
        [result.error.domain isEqualToString:kRustUnzipperErrorDomain] &&
        result.error.code ==
            static_cast<NSInteger>(RustUnzipperErrorCode::kLimitExceeded);
    uma_result = limit_exceeded ? DownloadPassKitResult::kUnzipLimitExceeded
                                : DownloadPassKitResult::kParsingFailure;
  }

  OnDownloadDataAllRead(kUmaDownloadBundledPassKitResult, uma_result,
                        result.unzipped_files);
}
