// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/reader_mode/model/reader_mode_web_state_delegate.h"

#import <memory>

#import "base/functional/callback_helpers.h"
#import "base/memory/raw_ptr.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/ui/context_menu_params.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/origin.h"

namespace {

// FakeWebState subclass that tracks its WebStateDelegate.
class FakeWebStateWithDelegate : public web::FakeWebState {
 public:
  web::WebStateDelegate* GetDelegate() override { return delegate_; }
  void SetDelegate(web::WebStateDelegate* delegate) override {
    delegate_ = delegate;
  }

 private:
  raw_ptr<web::WebStateDelegate> delegate_ = nullptr;
};

class MockWebStateDelegate : public web::WebStateDelegate {
 public:
  MOCK_METHOD(web::WebState*,
              CreateNewWebState,
              (web::WebState*, const GURL&, const GURL&, bool),
              (override));
  MOCK_METHOD(void, CloseWebState, (web::WebState*), (override));
  MOCK_METHOD(web::WebState*,
              OpenURLFromWebState,
              (web::WebState*, const web::WebState::OpenURLParams&),
              (override));
  MOCK_METHOD(void,
              ShowRepostFormWarningDialog,
              (web::WebState*,
               web::FormWarningType,
               base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(web::JavaScriptDialogPresenter*,
              GetJavaScriptDialogPresenter,
              (web::WebState*),
              (override));
  MOCK_METHOD(void,
              HandlePermissionsDecisionRequest,
              (web::WebState*,
               NSArray<NSNumber*>*,
               const url::Origin&,
               web::WebStatePermissionDecisionHandler),
              (override));
  MOCK_METHOD(void,
              OnAuthRequired,
              (web::WebState*,
               NSURLProtectionSpace*,
               NSURLCredential*,
               HTTPAuthCallback),
              (override));
  MOCK_METHOD(void,
              OnAuthRequired,
              (web::WebState*, NSURLProtectionSpace*, ClientCertAuthCallback),
              (override));
  MOCK_METHOD(void,
              ContextMenuConfiguration,
              (web::WebState*,
               const web::ContextMenuParams&,
               void (^)(UIContextMenuConfiguration*)),
              (override));
  MOCK_METHOD(void,
              ContextMenuWillCommitWithAnimator,
              (web::WebState*, id<UIContextMenuInteractionCommitAnimating>),
              (override));
  MOCK_METHOD(void,
              ShouldAllowCopy,
              (web::WebState*, base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(void,
              ShouldAllowPaste,
              (web::WebState*, base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(void,
              ShouldAllowCut,
              (web::WebState*, base::OnceCallback<void(bool)>),
              (override));
  MOCK_METHOD(void, DidFinishClipboardRead, (web::WebState*), (override));
};

}  // namespace

// Test fixture for ReaderModeWebStateDelegate.
class ReaderModeWebStateDelegateTest : public PlatformTest {
 protected:
  ReaderModeWebStateDelegateTest()
      : reader_mode_web_state_delegate_(&original_web_state_) {
    original_web_state_.SetDelegate(&mock_web_state_delegate_);
  }

  ~ReaderModeWebStateDelegateTest() override {
    original_web_state_.SetDelegate(nullptr);
  }

  testing::StrictMock<MockWebStateDelegate> mock_web_state_delegate_;
  FakeWebStateWithDelegate original_web_state_;
  ReaderModeWebStateDelegate reader_mode_web_state_delegate_;
};

// Tests that CreateNewWebState is forwarded with the original WebState as
// source.
TEST_F(ReaderModeWebStateDelegateTest, CreateNewWebStateForwarded) {
  EXPECT_CALL(mock_web_state_delegate_,
              CreateNewWebState(&original_web_state_, GURL(), GURL(), false));
  reader_mode_web_state_delegate_.CreateNewWebState(nullptr, GURL(), GURL(),
                                                    false);
}

// Tests that GetJavaScriptDialogPresenter is not forwarded.
TEST_F(ReaderModeWebStateDelegateTest,
       GetJavaScriptDialogPresenterNotForwarded) {
  EXPECT_CALL(mock_web_state_delegate_, GetJavaScriptDialogPresenter(nullptr))
      .Times(0);
  reader_mode_web_state_delegate_.GetJavaScriptDialogPresenter(nullptr);
}

// Tests that ShowRepostFormWarningDialog is not forwarded.
TEST_F(ReaderModeWebStateDelegateTest,
       ShowRepostFormWarningDialogNotForwarded) {
  EXPECT_CALL(mock_web_state_delegate_,
              ShowRepostFormWarningDialog(testing::_, testing::_, testing::_))
      .Times(0);
  __block bool callback_called = false;
  reader_mode_web_state_delegate_.ShowRepostFormWarningDialog(
      nullptr, web::FormWarningType::kRepost,
      base::BindOnce([](bool* result, bool proceed) { *result = true; },
                     &callback_called));
  EXPECT_TRUE(callback_called);
}

// Tests that OnAuthRequired for HTTP auth is not forwarded.
TEST_F(ReaderModeWebStateDelegateTest, OnAuthRequiredNotForwarded) {
  EXPECT_CALL(mock_web_state_delegate_,
              OnAuthRequired(testing::_, testing::_, testing::_, testing::_))
      .Times(0);
  __block bool callback_called = false;
  reader_mode_web_state_delegate_.OnAuthRequired(
      nullptr, nil, nil,
      base::BindOnce([](bool* result, NSString* username,
                        NSString* password) { *result = true; },
                     &callback_called));
  EXPECT_TRUE(callback_called);
}

// Tests that OnAuthRequired for client certs is not forwarded.
TEST_F(ReaderModeWebStateDelegateTest, OnClientCertAuthRequiredNotForwarded) {
  EXPECT_CALL(mock_web_state_delegate_,
              OnAuthRequired(testing::_, testing::_, testing::_))
      .Times(0);
  __block bool callback_called = false;
  reader_mode_web_state_delegate_.OnAuthRequired(
      nullptr, nil,
      base::BindOnce(
          [](bool* result, SecIdentityRef identity) { *result = true; },
          &callback_called));
  EXPECT_TRUE(callback_called);
}

// Tests that HandlePermissionsDecisionRequest is not forwarded.
TEST_F(ReaderModeWebStateDelegateTest,
       HandlePermissionsDecisionRequestNotForwarded) {
  EXPECT_CALL(mock_web_state_delegate_,
              HandlePermissionsDecisionRequest(testing::_, testing::_,
                                               testing::_, testing::_))
      .Times(0);
  __block bool callback_called = false;
  web::WebStatePermissionDecisionHandler handler =
      ^(web::PermissionDecision decision) {
        callback_called = true;
      };
  reader_mode_web_state_delegate_.HandlePermissionsDecisionRequest(
      nullptr, @[], url::Origin::Create(GURL("https://example.com")),
      std::move(handler));
  EXPECT_TRUE(callback_called);
}

// Tests that ContextMenuConfiguration is forwarded.
TEST_F(ReaderModeWebStateDelegateTest, ContextMenuConfigurationForwarded) {
  EXPECT_CALL(mock_web_state_delegate_,
              ContextMenuConfiguration(nullptr, testing::_, testing::_));
  reader_mode_web_state_delegate_.ContextMenuConfiguration(
      nullptr, web::ContextMenuParams(),
      ^(UIContextMenuConfiguration*){
      });
}

// Tests that ContextMenuWillCommitWithAnimator is forwarded.
TEST_F(ReaderModeWebStateDelegateTest,
       ContextMenuWillCommitWithAnimatorForwarded) {
  EXPECT_CALL(mock_web_state_delegate_,
              ContextMenuWillCommitWithAnimator(nullptr, nil));
  reader_mode_web_state_delegate_.ContextMenuWillCommitWithAnimator(nullptr,
                                                                    nil);
}

// Tests that ShouldAllowCopy is forwarded.
TEST_F(ReaderModeWebStateDelegateTest, ShouldAllowCopyForwarded) {
  EXPECT_CALL(mock_web_state_delegate_, ShouldAllowCopy(nullptr, testing::_));
  reader_mode_web_state_delegate_.ShouldAllowCopy(nullptr, base::DoNothing());
}

// Tests that ShouldAllowPaste is forwarded.
TEST_F(ReaderModeWebStateDelegateTest, ShouldAllowPasteForwarded) {
  EXPECT_CALL(mock_web_state_delegate_, ShouldAllowPaste(nullptr, testing::_));
  reader_mode_web_state_delegate_.ShouldAllowPaste(nullptr, base::DoNothing());
}

// Tests that ShouldAllowCut is forwarded.
TEST_F(ReaderModeWebStateDelegateTest, ShouldAllowCutForwarded) {
  EXPECT_CALL(mock_web_state_delegate_, ShouldAllowCut(nullptr, testing::_));
  reader_mode_web_state_delegate_.ShouldAllowCut(nullptr, base::DoNothing());
}

// Tests that DidFinishClipboardRead is forwarded.
TEST_F(ReaderModeWebStateDelegateTest, DidFinishClipboardReadForwarded) {
  EXPECT_CALL(mock_web_state_delegate_, DidFinishClipboardRead(nullptr));
  reader_mode_web_state_delegate_.DidFinishClipboardRead(nullptr);
}

// Tests that calls resolve the host WebState's current delegate dynamically,
// handle a null delegate safely while detached, and do not retain a dangling
// pointer when the original delegate is destroyed.
TEST_F(ReaderModeWebStateDelegateTest,
       ForwardsToUpdatedHostDelegateAfterDelegateChange) {
  FakeWebStateWithDelegate host_web_state;
  auto first_delegate =
      std::make_unique<testing::StrictMock<MockWebStateDelegate>>();
  host_web_state.SetDelegate(first_delegate.get());

  ReaderModeWebStateDelegate reader_mode_delegate(&host_web_state);

  EXPECT_CALL(*first_delegate,
              CreateNewWebState(&host_web_state, GURL(), GURL(), true));
  reader_mode_delegate.CreateNewWebState(nullptr, GURL(), GURL(), true);
  testing::Mock::VerifyAndClearExpectations(first_delegate.get());

  // Detach and destroy the original delegate (simulating moving the tab out of
  // a Browser that is subsequently destroyed).
  host_web_state.SetDelegate(nullptr);
  first_delegate.reset();

  // Forwarded methods fall back safely while the host has no delegate.
  EXPECT_EQ(nullptr, reader_mode_delegate.CreateNewWebState(nullptr, GURL(),
                                                            GURL(), true));
  __block bool context_menu_called = false;
  reader_mode_delegate.ContextMenuConfiguration(
      nullptr, web::ContextMenuParams(), ^(UIContextMenuConfiguration* config) {
        EXPECT_EQ(nil, config);
        context_menu_called = true;
      });
  EXPECT_TRUE(context_menu_called);
  reader_mode_delegate.ContextMenuWillCommitWithAnimator(nullptr, nil);
  bool copy_allowed = false;
  reader_mode_delegate.ShouldAllowCopy(
      nullptr, base::BindOnce([](bool* out, bool allowed) { *out = allowed; },
                              &copy_allowed));
  EXPECT_TRUE(copy_allowed);
  bool paste_allowed = false;
  reader_mode_delegate.ShouldAllowPaste(
      nullptr, base::BindOnce([](bool* out, bool allowed) { *out = allowed; },
                              &paste_allowed));
  EXPECT_TRUE(paste_allowed);
  bool cut_allowed = false;
  reader_mode_delegate.ShouldAllowCut(
      nullptr, base::BindOnce([](bool* out, bool allowed) { *out = allowed; },
                              &cut_allowed));
  EXPECT_TRUE(cut_allowed);
  reader_mode_delegate.DidFinishClipboardRead(nullptr);

  // Attach a new delegate (simulating insertion into a new Browser).
  testing::StrictMock<MockWebStateDelegate> second_delegate;
  host_web_state.SetDelegate(&second_delegate);

  EXPECT_CALL(second_delegate,
              CreateNewWebState(&host_web_state, GURL(), GURL(), true));
  reader_mode_delegate.CreateNewWebState(nullptr, GURL(), GURL(), true);
  EXPECT_CALL(second_delegate, ShouldAllowCopy(nullptr, testing::_));
  reader_mode_delegate.ShouldAllowCopy(nullptr, base::DoNothing());
  EXPECT_CALL(second_delegate, DidFinishClipboardRead(nullptr));
  reader_mode_delegate.DidFinishClipboardRead(nullptr);

  host_web_state.SetDelegate(nullptr);
}
