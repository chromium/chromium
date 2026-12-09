// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/context_menu/ui_bundled/link_preview/link_preview_web_state_delegate.h"

#import "base/functional/bind.h"
#import "ios/web/public/navigation/form_warning_type.h"
#import "ios/web/public/permissions/permissions.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "url/gurl.h"
#import "url/origin.h"

// Test fixture for LinkPreviewWebStateDelegate.
class LinkPreviewWebStateDelegateTest : public PlatformTest {
 protected:
  LinkPreviewWebStateDelegate delegate_;
};

// Tests that `ShowRepostFormWarningDialog` disallows form reposts.
TEST_F(LinkPreviewWebStateDelegateTest, ShowRepostFormWarningDialogDisallows) {
  bool callback_called = false;
  bool allowed = true;
  delegate_.ShowRepostFormWarningDialog(
      nullptr, web::FormWarningType::kRepost,
      base::BindOnce(
          [](bool* callback_called, bool* allowed, bool result) {
            *callback_called = true;
            *allowed = result;
          },
          &callback_called, &allowed));
  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(allowed);
}

// Tests that `ShouldAllowCopy` disallows copy.
TEST_F(LinkPreviewWebStateDelegateTest, ShouldAllowCopyDisallows) {
  bool callback_called = false;
  bool allowed = true;
  delegate_.ShouldAllowCopy(
      nullptr, base::BindOnce(
                   [](bool* callback_called, bool* allowed, bool result) {
                     *callback_called = true;
                     *allowed = result;
                   },
                   &callback_called, &allowed));
  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(allowed);
}

// Tests that `ShouldAllowPaste` disallows paste.
TEST_F(LinkPreviewWebStateDelegateTest, ShouldAllowPasteDisallows) {
  bool callback_called = false;
  bool allowed = true;
  delegate_.ShouldAllowPaste(
      nullptr, base::BindOnce(
                   [](bool* callback_called, bool* allowed, bool result) {
                     *callback_called = true;
                     *allowed = result;
                   },
                   &callback_called, &allowed));
  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(allowed);
}

// Tests that `ShouldAllowCut` disallows cut.
TEST_F(LinkPreviewWebStateDelegateTest, ShouldAllowCutDisallows) {
  bool callback_called = false;
  bool allowed = true;
  delegate_.ShouldAllowCut(
      nullptr, base::BindOnce(
                   [](bool* callback_called, bool* allowed, bool result) {
                     *callback_called = true;
                     *allowed = result;
                   },
                   &callback_called, &allowed));
  EXPECT_TRUE(callback_called);
  EXPECT_FALSE(allowed);
}

// Tests that `HandlePermissionsDecisionRequest` denies permissions.
TEST_F(LinkPreviewWebStateDelegateTest,
       HandlePermissionsDecisionRequestDenies) {
  __block bool handler_called = false;
  __block web::PermissionDecision captured_decision =
      web::PermissionDecisionShowDefaultPrompt;
  delegate_.HandlePermissionsDecisionRequest(
      nullptr, @[ @(web::PermissionCamera), @(web::PermissionMicrophone) ],
      url::Origin::Create(GURL("https://chromium.test")),
      ^(web::PermissionDecision decision) {
        handler_called = true;
        captured_decision = decision;
      });
  EXPECT_TRUE(handler_called);
  EXPECT_EQ(captured_decision, web::PermissionDecisionDeny);
}

// Tests that `RequestGeolocationPermission` denies the permission.
TEST_F(LinkPreviewWebStateDelegateTest, RequestGeolocationPermissionDenies) {
  __block bool handler_called = false;
  __block web::PermissionDecision captured_decision =
      web::PermissionDecisionShowDefaultPrompt;
  delegate_.RequestGeolocationPermission(nullptr, GURL("https://chromium.test"),
                                         ^(web::PermissionDecision decision) {
                                           handler_called = true;
                                           captured_decision = decision;
                                         });
  EXPECT_TRUE(handler_called);
  EXPECT_EQ(captured_decision, web::PermissionDecisionDeny);
}

// Tests that `OnProxyAuthChallenge` cancels the challenge.
TEST_F(LinkPreviewWebStateDelegateTest, OnProxyAuthChallengeCancels) {
  if (@available(iOS 18.1, *)) {
    __block bool callback_called = false;
    __block NSString* captured_username = @"username";
    __block NSString* captured_password = @"password";
    __block NSError* captured_error = nil;
    delegate_.OnProxyAuthChallenge(
        nullptr, nil, nil, nil,
        base::BindOnce(
            ^(NSString* username, NSString* password, NSError* error) {
              callback_called = true;
              captured_username = username;
              captured_password = password;
              captured_error = error;
            }));
    EXPECT_TRUE(callback_called);
    EXPECT_NSEQ(nil, captured_username);
    EXPECT_NSEQ(nil, captured_password);
    ASSERT_TRUE(captured_error);
    EXPECT_NSEQ(NSURLErrorDomain, captured_error.domain);
    EXPECT_EQ(NSURLErrorCancelled, captured_error.code);
  }
}
