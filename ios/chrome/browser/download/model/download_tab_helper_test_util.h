// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_DOWNLOAD_MODEL_DOWNLOAD_TAB_HELPER_TEST_UTIL_H_
#define IOS_CHROME_BROWSER_DOWNLOAD_MODEL_DOWNLOAD_TAB_HELPER_TEST_UTIL_H_

#import "base/scoped_observation.h"
#import "ios/web/public/download/download_task_observer.h"

namespace web {
class DownloadTask;
class FakeWebState;
}  // namespace web

// Test observer that records whether a `DownloadTask` enters
// `web::DownloadTask::State::kCancelled`.
class DownloadCancellationObserver final : public web::DownloadTaskObserver {
 public:
  explicit DownloadCancellationObserver(web::DownloadTask* task);

  DownloadCancellationObserver(const DownloadCancellationObserver&) = delete;
  DownloadCancellationObserver& operator=(const DownloadCancellationObserver&) =
      delete;

  ~DownloadCancellationObserver() override;

  // Returns true if the observed `DownloadTask` transitioned to
  // `web::DownloadTask::State::kCancelled`.
  bool cancelled() const { return cancelled_; }

  // web::DownloadTaskObserver:
  void OnDownloadUpdated(web::DownloadTask* task) override;
  void OnDownloadDestroyed(web::DownloadTask* task) override;

 private:
  base::ScopedObservation<web::DownloadTask, web::DownloadTaskObserver>
      observation_{this};
  bool cancelled_ = false;
};

// Dispatches a same-document `DidStartNavigation` event on `web_state`.
void DispatchSameDocumentNavigationStarted(web::FakeWebState* web_state);

// Dispatches a cross-document `DidStartNavigation` event on `web_state`.
void DispatchCrossDocumentNavigationStarted(web::FakeWebState* web_state);

// Dispatches an uncommitted cross-document `DidFinishNavigation` event on
// `web_state`.
void DispatchUncommittedCrossDocumentNavigationFinished(
    web::FakeWebState* web_state);

// Dispatches a committed same-document `DidFinishNavigation` event on
// `web_state`.
void DispatchCommittedSameDocumentNavigationFinished(
    web::FakeWebState* web_state);

// Dispatches a committed cross-document `DidFinishNavigation` event on
// `web_state`.
void DispatchCommittedCrossDocumentNavigationFinished(
    web::FakeWebState* web_state);

#endif  // IOS_CHROME_BROWSER_DOWNLOAD_MODEL_DOWNLOAD_TAB_HELPER_TEST_UTIL_H_
