// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_DOWNLOAD_MODEL_VCARD_TAB_HELPER_H_
#define IOS_CHROME_BROWSER_DOWNLOAD_MODEL_VCARD_TAB_HELPER_H_

#import <Foundation/Foundation.h>

#import <cstdint>
#import <memory>

#import "base/feature_list.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/scoped_refptr.h"
#import "base/memory/weak_ptr.h"
#import "base/metrics/field_trial_params.h"
#import "base/scoped_observation.h"
#import "ios/web/public/download/download_task_observer.h"
#import "ios/web/public/web_state_observer.h"
#import "ios/web/public/web_state_user_data.h"

@class CNContact;
@protocol VcardTabHelperDelegate;

namespace base {
class SequencedTaskRunner;
}  // namespace base

namespace web {
class DownloadTask;
class NavigationContext;
class WebState;
}  // namespace web

// Enables enforcing a maximum size limit on vCard downloads.
BASE_DECLARE_FEATURE(kIOSVcardDownloadSizeLimit);

// Default maximum allowed size in bytes for a downloaded vCard file (2 MiB).
inline constexpr int kMaxVcardDownloadBytes = 2 * 1024 * 1024;

// Feature parameter overriding the maximum allowed vCard download size in bytes
// when `kIOSVcardDownloadSizeLimit` is enabled. Non-positive values fall back
// to `kMaxVcardDownloadBytes`.
extern const base::FeatureParam<int> kIOSVcardDownloadSizeLimitBytes;

// Histogram recording the size (in MiB) of vCard downloads rejected for
// exceeding the configured size limit.
inline constexpr char kIOSVcardDownloadExceededSizeLimitHistogram[] =
    "IOS.Download.Vcard.ExceededSizeLimit";

// TabHelper which manages Vcard.
class VcardTabHelper : public web::DownloadTaskObserver,
                       public web::WebStateObserver,
                       public web::WebStateUserData<VcardTabHelper> {
 public:
  VcardTabHelper(const VcardTabHelper&) = delete;
  VcardTabHelper& operator=(const VcardTabHelper&) = delete;

  ~VcardTabHelper() override;

  id<VcardTabHelperDelegate> delegate() { return delegate_; }

  // `delegate` is not retained by this instance.
  void set_delegate(id<VcardTabHelperDelegate> delegate) {
    delegate_ = delegate;
  }

  // Asynchronously downloads the Vcard file using the given `task` when the
  // WebState is visible. Downloads triggered while hidden, while an earlier
  // download's response read or off-main-thread parse is still running, or with
  // declared size exceeding the active size limit are dropped without affecting
  // any active download; otherwise any prior in-progress download is cancelled
  // before starting `task`. Asks delegate to open the first parsed contact when
  // the download and off-main-thread parsing complete.
  virtual void Download(std::unique_ptr<web::DownloadTask> task);

 protected:
  // Allow subclassing from VcardTabHelper for testing purposes.
  explicit VcardTabHelper(web::WebState* web_state);

 private:
  friend class web::WebStateUserData<VcardTabHelper>;

  // web::WebStateObserver overrides:
  void WasHidden(web::WebState* web_state) override;
  void DidStartNavigation(web::WebState* web_state,
                          web::NavigationContext* navigation_context) override;
  void DidFinishNavigation(web::WebState* web_state,
                           web::NavigationContext* navigation_context) override;

  // web::DownloadTaskObserver overrides:
  void OnDownloadUpdated(web::DownloadTask* task) override;

  // Cancels the active download task and advances `active_request_id_` so any
  // in-flight response read or parse result is discarded when it replies.
  void CancelPendingDownloads();

  // Called when the downloaded data is available for `request_id`.
  void OnDownloadDataRead(uint64_t request_id,
                          std::unique_ptr<web::DownloadTask> task,
                          NSData* data);

  // Called on the main sequence after off-main-thread vCard parsing completes
  // for `request_id`.
  void OnVcardParsed(uint64_t request_id, CNContact* contact);

  raw_ptr<web::WebState> web_state_ = nullptr;
  __weak id<VcardTabHelperDelegate> delegate_ = nil;

  // Currently active download task, if any.
  std::unique_ptr<web::DownloadTask> task_;
  base::ScopedObservation<web::DownloadTask, web::DownloadTaskObserver>
      task_observation_{this};

  // True while a completed download's response data is being read or parsed on
  // a background sequence. Cleared only when the background callback replies so
  // cancelled requests cannot be replaced before their background work exits.
  bool is_processing_ = false;

  // Monotonic identifier incremented on cancellation to discard stale async
  // callbacks without prematurely resetting `is_processing_`.
  uint64_t active_request_id_ = 0;

  // Lazily created background sequence used for `CNContactVCardSerialization`.
  scoped_refptr<base::SequencedTaskRunner> parsing_task_runner_;

  base::ScopedObservation<web::WebState, web::WebStateObserver>
      web_state_observation_{this};

  base::WeakPtrFactory<VcardTabHelper> weak_factory_{this};
};

#endif  // IOS_CHROME_BROWSER_DOWNLOAD_MODEL_VCARD_TAB_HELPER_H_
