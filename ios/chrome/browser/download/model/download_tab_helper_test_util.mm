// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/model/download_tab_helper_test_util.h"

#import "base/check.h"
#import "ios/web/public/download/download_task.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_web_state.h"

DownloadCancellationObserver::DownloadCancellationObserver(
    web::DownloadTask* task) {
  CHECK(task);
  observation_.Observe(task);
}

DownloadCancellationObserver::~DownloadCancellationObserver() = default;

void DownloadCancellationObserver::OnDownloadUpdated(web::DownloadTask* task) {
  if (task->GetState() == web::DownloadTask::State::kCancelled) {
    cancelled_ = true;
  }
}

void DownloadCancellationObserver::OnDownloadDestroyed(
    web::DownloadTask* task) {
  observation_.Reset();
}

void DispatchSameDocumentNavigationStarted(web::FakeWebState* web_state) {
  CHECK(web_state);
  web::FakeNavigationContext context;
  context.SetIsSameDocument(true);
  web_state->OnNavigationStarted(&context);
}

void DispatchCrossDocumentNavigationStarted(web::FakeWebState* web_state) {
  CHECK(web_state);
  web::FakeNavigationContext context;
  context.SetIsSameDocument(false);
  web_state->OnNavigationStarted(&context);
}

void DispatchUncommittedCrossDocumentNavigationFinished(
    web::FakeWebState* web_state) {
  CHECK(web_state);
  web::FakeNavigationContext context;
  context.SetIsSameDocument(false);
  context.SetHasCommitted(false);
  web_state->OnNavigationFinished(&context);
}

void DispatchCommittedSameDocumentNavigationFinished(
    web::FakeWebState* web_state) {
  CHECK(web_state);
  web::FakeNavigationContext context;
  context.SetIsSameDocument(true);
  context.SetHasCommitted(true);
  web_state->OnNavigationFinished(&context);
}

void DispatchCommittedCrossDocumentNavigationFinished(
    web::FakeWebState* web_state) {
  CHECK(web_state);
  web::FakeNavigationContext context;
  context.SetIsSameDocument(false);
  context.SetHasCommitted(true);
  web_state->OnNavigationFinished(&context);
}
