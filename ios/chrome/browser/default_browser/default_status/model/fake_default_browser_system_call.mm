// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/default_status/model/fake_default_browser_system_call.h"

#import <utility>

#import "base/functional/bind.h"
#import "base/types/expected.h"
#import "testing/gtest/include/gtest/gtest.h"

FakeDefaultBrowserSystemCall::FakeDefaultBrowserSystemCall() = default;

FakeDefaultBrowserSystemCall::~FakeDefaultBrowserSystemCall() {
  EXPECT_FALSE(next_result_.has_value())
      << "Scheduled system status result was never queried.";
}

DefaultBrowserAPISystemCall FakeDefaultBrowserSystemCall::AsCallback() {
  // Unretained is safe because the fake outlives every call tracker holding
  // this callback.
  return base::BindRepeating(&FakeDefaultBrowserSystemCall::Invoke,
                             base::Unretained(this));
}

void FakeDefaultBrowserSystemCall::SetNextResult(
    DefaultBrowserAPISystemResult result) {
  ASSERT_FALSE(next_result_.has_value())
      << "Previously scheduled system status result was never queried.";
  next_result_ = std::move(result);
}

DefaultBrowserAPISystemResult FakeDefaultBrowserSystemCall::Invoke() {
  if (!next_result_.has_value()) {
    ADD_FAILURE() << "Unexpected system status query.";
    return base::unexpected(DefaultBrowserAPISystemFailure{
        .error = DefaultBrowserAPISystemError::kUnavailable});
  }
  DefaultBrowserAPISystemResult result = std::move(*next_result_);
  next_result_.reset();
  return result;
}
