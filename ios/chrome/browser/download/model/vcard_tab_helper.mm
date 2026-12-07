// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/model/vcard_tab_helper.h"

#import <utility>

#import "base/check.h"
#import "base/check_op.h"
#import "base/files/file_path.h"
#import "ios/chrome/browser/download/model/vcard_tab_helper_delegate.h"
#import "ios/chrome/browser/shared/model/utils/mime_type_util.h"
#import "ios/web/public/download/download_task.h"
#import "ios/web/public/navigation/navigation_context.h"

#pragma mark - Initialization

VcardTabHelper::VcardTabHelper(web::WebState* web_state)
    : web_state_(web_state) {
  CHECK(web_state_);
  web_state_observation_.Observe(web_state);
}

VcardTabHelper::~VcardTabHelper() {
  CancelPendingDownloads();
}

#pragma mark - Public

void VcardTabHelper::Download(std::unique_ptr<web::DownloadTask> task) {
  DCHECK(task->GetMimeType() == kVcardMimeType ||
         task->GetMimeType() == kXVcardMimeType);
  // Drop hidden-tab downloads to prevent background tabs from presenting
  // Contacts UI over another origin when later shown.
  if (!web_state_->IsVisible()) {
    return;
  }
  CancelPendingDownloads();
  // Store `task_` before calling Start() because Start() may notify
  // OnDownloadUpdated() synchronously.
  task_ = std::move(task);
  task_observation_.Observe(task_.get());
  task_->Start(base::FilePath());
}

#pragma mark - WebStateObserver

void VcardTabHelper::WasHidden(web::WebState* web_state) {
  CHECK_EQ(web_state_, web_state);
  // Cancel in-flight downloads and pending disk reads when the tab leaves the
  // foreground so they cannot complete in the background and unexpectedly
  // present Contacts UI if the user later returns to this tab.
  CancelPendingDownloads();
}

void VcardTabHelper::DidStartNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  CHECK_EQ(web_state_, web_state);
  if (!navigation_context->IsSameDocument()) {
    CancelPendingDownloads();
  }
}

void VcardTabHelper::DidFinishNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  CHECK_EQ(web_state_, web_state);
  if (navigation_context->HasCommitted() &&
      !navigation_context->IsSameDocument()) {
    CancelPendingDownloads();
  }
}

#pragma mark - DownloadTaskObserver

void VcardTabHelper::OnDownloadUpdated(web::DownloadTask* updated_task) {
  CHECK_EQ(task_.get(), updated_task);
  if (!updated_task->IsDone()) {
    return;
  }

  // Transfer ownership of the task to the callback so its temporary file stays
  // alive until the read completes.
  task_observation_.Reset();
  std::unique_ptr<web::DownloadTask> task = std::move(task_);
  web::DownloadTask* task_ptr = task.get();
  task_ptr->GetResponseData(base::BindOnce(&VcardTabHelper::OnDownloadDataRead,
                                           weak_factory_.GetWeakPtr(),
                                           std::move(task)));
}

#pragma mark - Private

void VcardTabHelper::CancelPendingDownloads() {
  weak_factory_.InvalidateWeakPtrs();
  task_observation_.Reset();
  if (std::unique_ptr<web::DownloadTask> task = std::move(task_)) {
    if (!task->IsDone()) {
      task->Cancel();
    }
  }
}

void VcardTabHelper::OnDownloadDataRead(std::unique_ptr<web::DownloadTask> task,
                                        NSData* data) {
  CHECK(task);
  if (web_state_->IsVisible()) {
    [delegate_ openVcardFromData:data];
  }
}
