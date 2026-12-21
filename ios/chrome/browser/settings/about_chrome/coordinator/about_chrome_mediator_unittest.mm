// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/settings/about_chrome/coordinator/about_chrome_mediator.h"

#import "ios/chrome/browser/shared/model/pasteboard/fake_pasteboard.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {

// Test fixture for `AboutChromeMediator`.
class AboutChromeMediatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    mediator_ = [[AboutChromeMediator alloc]
        initWithPasteboardService:&pasteboard_service_];
  }

  void TearDown() override {
    [mediator_ disconnect];
    mediator_ = nil;
    PlatformTest::TearDown();
  }

  FakePasteboard fake_pasteboard_;
  PasteboardService pasteboard_service_ = fake_pasteboard_.CreateService();
  AboutChromeMediator* mediator_;
};

// Tests that `copyText:` forwards the string to `PasteboardService`.
TEST_F(AboutChromeMediatorTest, CopyTextStoresTextInPasteboard) {
  [mediator_ copyText:@"1.0.0.0"];

  EXPECT_EQ(1u, fake_pasteboard_.write_count());
  EXPECT_NSEQ(@"1.0.0.0", fake_pasteboard_.StoredText());
}

// Tests that `copyText:` is ignored after `-disconnect`.
TEST_F(AboutChromeMediatorTest, CopyTextIgnoredAfterDisconnect) {
  [mediator_ disconnect];

  [mediator_ copyText:@"1.0.0.0"];

  EXPECT_EQ(0u, fake_pasteboard_.write_count());
}

}  // namespace
