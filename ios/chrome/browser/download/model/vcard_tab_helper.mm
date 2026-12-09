// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/model/vcard_tab_helper.h"

#import <Contacts/Contacts.h>

#import <algorithm>
#import <cstdint>
#import <optional>
#import <utility>

#import "base/check.h"
#import "base/check_op.h"
#import "base/files/file_path.h"
#import "base/functional/bind.h"
#import "base/location.h"
#import "base/metrics/histogram_functions.h"
#import "base/notreached.h"
#import "base/numerics/safe_conversions.h"
#import "base/task/sequenced_task_runner.h"
#import "base/task/task_traits.h"
#import "base/task/thread_pool.h"
#import "ios/chrome/browser/download/model/vcard_tab_helper_delegate.h"
#import "ios/chrome/browser/shared/model/utils/mime_type_util.h"
#import "ios/web/public/download/download_task.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "net/base/net_errors.h"

BASE_FEATURE(kIOSVcardDownloadSizeLimit, base::FEATURE_ENABLED_BY_DEFAULT);

constexpr base::FeatureParam<int> kIOSVcardDownloadSizeLimitBytes{
    &kIOSVcardDownloadSizeLimit, "max_bytes", kMaxVcardDownloadBytes};

namespace {

// Returns the active vCard download size limit in bytes, or `std::nullopt` when
// `kIOSVcardDownloadSizeLimit` is disabled. Non-positive parameter values fall
// back to `kMaxVcardDownloadBytes`.
std::optional<int> GetVcardDownloadSizeLimitBytes() {
  if (!base::FeatureList::IsEnabled(kIOSVcardDownloadSizeLimit)) {
    return std::nullopt;
  }
  const int param_bytes = kIOSVcardDownloadSizeLimitBytes.Get();
  return param_bytes > 0 ? param_bytes : kMaxVcardDownloadBytes;
}

// Returns whether `bytes` exceeds the active vCard download size limit.
bool ExceedsSizeLimit(int64_t bytes) {
  const std::optional<int> limit = GetVcardDownloadSizeLimitBytes();
  return limit.has_value() && bytes > *limit;
}

// Returns whether `task`'s declared total size or received byte count exceeds
// the active vCard download size limit.
bool DownloadExceedsSizeLimit(const web::DownloadTask* task) {
  return ExceedsSizeLimit(task->GetTotalBytes()) ||
         ExceedsSizeLimit(task->GetReceivedBytes());
}

// Records the size (in MiB) of a vCard download rejected for exceeding the
// active size limit.
void RecordDownloadSizeLimitExceeded(int64_t bytes) {
  base::UmaHistogramMemoryMB(kIOSVcardDownloadExceededSizeLimitHistogram,
                             base::saturated_cast<int>(bytes / (1024 * 1024)));
}

// Parses the first contact from `vcard_data` off the main thread, returning nil
// if `vcard_data` is empty or cannot be parsed.
CNContact* ParseVcardContact(NSData* vcard_data) {
  if (!vcard_data || vcard_data.length == 0) {
    return nil;
  }
  // TODO(crbug.com/40208267): Vcard download code only supports the first
  // contact.
  return [[CNContactVCardSerialization contactsWithData:vcard_data
                                                  error:nil] firstObject];
}

}  // namespace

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
  // Drop downloads when the tab is hidden, while a completed vCard is being
  // read or parsed (to avoid queueing concurrent background tasks), or when
  // declared size exceeds the active size limit.
  if (!web_state_->IsVisible() || is_processing_) {
    return;
  }
  if (DownloadExceedsSizeLimit(task.get())) {
    RecordDownloadSizeLimitExceeded(
        std::max(task->GetTotalBytes(), task->GetReceivedBytes()));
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
  // Cancel in-flight downloads, pending disk reads, and background parsing
  // when the tab leaves the foreground so they cannot complete in the
  // background and unexpectedly present Contacts UI if the user later returns.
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

  // Abort downloads exceeding the size limit as progress updates arrive and
  // before `GetResponseData()` reads the file into memory.
  if (DownloadExceedsSizeLimit(updated_task)) {
    RecordDownloadSizeLimitExceeded(std::max(updated_task->GetTotalBytes(),
                                             updated_task->GetReceivedBytes()));
    CancelPendingDownloads();
    return;
  }

  switch (updated_task->GetState()) {
    case web::DownloadTask::State::kInProgress:
      return;
    case web::DownloadTask::State::kCancelled:
    case web::DownloadTask::State::kFailed:
    case web::DownloadTask::State::kFailedNotResumable:
      CancelPendingDownloads();
      return;
    case web::DownloadTask::State::kComplete:
      break;
    case web::DownloadTask::State::kNotStarted:
      NOTREACHED();
  }

  if (updated_task->GetErrorCode() != net::OK) {
    CancelPendingDownloads();
    return;
  }

  // Transfer ownership of the task to the callback so its temporary file stays
  // alive until the read completes.
  task_observation_.Reset();
  std::unique_ptr<web::DownloadTask> task = std::move(task_);
  web::DownloadTask* task_ptr = task.get();

  CHECK(!is_processing_);
  is_processing_ = true;
  const uint64_t request_id = active_request_id_;
  task_ptr->GetResponseData(base::BindOnce(&VcardTabHelper::OnDownloadDataRead,
                                           weak_factory_.GetWeakPtr(),
                                           request_id, std::move(task)));
}

#pragma mark - Private

void VcardTabHelper::CancelPendingDownloads() {
  ++active_request_id_;
  task_observation_.Reset();
  if (std::unique_ptr<web::DownloadTask> task = std::move(task_)) {
    if (!task->IsDone()) {
      task->Cancel();
    }
  }
}

void VcardTabHelper::OnDownloadDataRead(uint64_t request_id,
                                        std::unique_ptr<web::DownloadTask> task,
                                        NSData* data) {
  CHECK(task);
  CHECK(is_processing_);
  if (request_id != active_request_id_ || !web_state_->IsVisible() || !data) {
    is_processing_ = false;
    return;
  }
  const NSUInteger data_length = data.length;
  if (data_length == 0) {
    is_processing_ = false;
    return;
  }
  const int64_t data_bytes = base::saturated_cast<int64_t>(data_length);
  if (ExceedsSizeLimit(data_bytes)) {
    RecordDownloadSizeLimitExceeded(data_bytes);
    is_processing_ = false;
    return;
  }

  if (!parsing_task_runner_) {
    parsing_task_runner_ = base::ThreadPool::CreateSequencedTaskRunner(
        {base::TaskPriority::USER_VISIBLE,
         base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN});
  }

  NSData* data_copy = [data copy];
  parsing_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(&ParseVcardContact, data_copy),
      base::BindOnce(&VcardTabHelper::OnVcardParsed, weak_factory_.GetWeakPtr(),
                     request_id));
}

void VcardTabHelper::OnVcardParsed(uint64_t request_id, CNContact* contact) {
  CHECK(is_processing_);
  is_processing_ = false;
  if (request_id != active_request_id_ || !web_state_->IsVisible() ||
      !contact) {
    return;
  }
  [delegate_ openVcardContact:contact forWebState:web_state_];
}
