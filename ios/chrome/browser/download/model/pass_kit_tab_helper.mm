// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/model/pass_kit_tab_helper.h"

#import <PassKit/PassKit.h>

#import <string>
#import <utility>

#import "base/files/file_path.h"
#import "base/memory/ptr_util.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/histogram_macros.h"
#import "ios/chrome/browser/download/model/download_task_util.h"
#import "ios/chrome/browser/download/model/pass_kit_tab_helper_delegate.h"
#import "ios/chrome/browser/shared/model/utils/mime_type_util.h"
#import "ios/chrome/browser/shared/public/commands/web_content_commands.h"
#import "ios/web/public/download/download_task.h"
#import "ios/web/public/navigation/navigation_context.h"

const char kUmaDownloadPassKitResult[] = "Download.IOSDownloadPassKitResult";
const char kUmaDownloadBundledPassKitResult[] =
    "Download.IOSDownloadBundledPassKitResult";

namespace {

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
  web::DownloadTask* task_ptr = task.get();
  // Start may call OnDownloadUpdated immediately, so add the task to the set of
  // unfinished tasks.
  tasks_.insert(std::move(task));
  task_ptr->AddObserver(this);
  task_ptr->Start(base::FilePath());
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
  auto iterator = tasks_.find(updated_task);
  DCHECK(iterator != tasks_.end());
  if (!updated_task->IsDone()) {
    return;
  }

  // Extract the std::unique_ptr<> from the std::set<>.
  auto node = tasks_.extract(iterator);
  auto task = std::move(node.value());
  DCHECK_EQ(task.get(), updated_task);

  // Stop observing the task as its ownership is transfered to the callback
  // that will destroy when it is invoked or cancelled.
  updated_task->RemoveObserver(this);

  DownloadPassKitResult uma_result = GetUmaHttpResult(task.get());

  if (task->GetMimeType() == kPkBundledPassMimeType) {
    updated_task->GetResponseData(
        base::BindOnce(&PassKitTabHelper::OnDownloadBundledPassesDataRead,
                       weak_factory_.GetWeakPtr(), uma_result));
  } else {
    updated_task->GetResponseData(
        base::BindOnce(&PassKitTabHelper::OnDownloadPassDataRead,
                       weak_factory_.GetWeakPtr(), uma_result));
  }
}

#pragma mark - Private

void PassKitTabHelper::CancelPendingDownloads() {
  weak_factory_.InvalidateWeakPtrs();
  CancelAndClearDownloadTasks(&tasks_, this);
}

void PassKitTabHelper::OnDownloadBundledPassesDataRead(
    DownloadPassKitResult uma_result,
    NSData* data) {
  base::WeakPtr<PassKitTabHelper> weak_pointer = weak_factory_.GetWeakPtr();

  auto completion_callback =
      base::BindOnce(&PassKitTabHelper::OnUnzipCompleted,
                     weak_factory_.GetWeakPtr(), uma_result);

  UnzipData(data, std::move(completion_callback));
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
  auto new_uma_result =
      (result.error && uma_result == DownloadPassKitResult::kSuccessful)
          ? DownloadPassKitResult::kParsingFailure
          : uma_result;

  OnDownloadDataAllRead(kUmaDownloadBundledPassKitResult, new_uma_result,
                        result.unzipped_files);
}
