// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_STATUS_MODEL_FAKE_DEFAULT_BROWSER_SYSTEM_CALL_H_
#define IOS_CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_STATUS_MODEL_FAKE_DEFAULT_BROWSER_SYSTEM_CALL_H_

#import <optional>

#import "ios/chrome/browser/default_browser/default_status/model/default_browser_api_call_tracker.h"

// Configurable fake for `DefaultBrowserAPISystemCall` that fails the test on
// any unscheduled invocation, and on destruction if a scheduled result was
// never queried.
class FakeDefaultBrowserSystemCall {
 public:
  FakeDefaultBrowserSystemCall();
  FakeDefaultBrowserSystemCall(const FakeDefaultBrowserSystemCall&) = delete;
  FakeDefaultBrowserSystemCall& operator=(const FakeDefaultBrowserSystemCall&) =
      delete;
  ~FakeDefaultBrowserSystemCall();

  // Returns a callback answering with the scheduled result. The fake must
  // outlive every call tracker holding the returned callback.
  DefaultBrowserAPISystemCall AsCallback();

  // Schedules `result` as the answer to the next system API query.
  void SetNextResult(DefaultBrowserAPISystemResult result);

 private:
  // Returns the scheduled result, or fails the test if none is scheduled.
  DefaultBrowserAPISystemResult Invoke();

  std::optional<DefaultBrowserAPISystemResult> next_result_;
};

#endif  // IOS_CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_STATUS_MODEL_FAKE_DEFAULT_BROWSER_SYSTEM_CALL_H_
