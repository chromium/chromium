// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/autofill/email_verification_bottom_sheet_bridge.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/test/mock_callback.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/web_contents.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/android/window_android.h"
#include "ui/base/l10n/l10n_util.h"

namespace autofill {

class TestEmailVerificationBottomSheetBridge
    : public EmailVerificationBottomSheetBridge {
 public:
  explicit TestEmailVerificationBottomSheetBridge(
      content::WebContents* web_contents)
      : EmailVerificationBottomSheetBridge(web_contents) {}

  const std::u16string& last_title() const { return last_title_; }
  const std::u16string& last_description() const { return last_description_; }
  int last_link_start() const { return last_link_start_; }
  int last_link_end() const { return last_link_end_; }

 protected:
  // TODO(crbug.com/555673134): Avoid overriding protected methods in tests.
  void ShowJavaBottomSheet(const std::u16string& title,
                           const std::u16string& description,
                           int link_start,
                           int link_end) override {
    last_title_ = title;
    last_description_ = description;
    last_link_start_ = link_start;
    last_link_end_ = link_end;
  }

 private:
  std::u16string last_title_;
  std::u16string last_description_;
  int last_link_start_ = 0;
  int last_link_end_ = 0;
};

class EmailVerificationBottomSheetBridgeTest
    : public ChromeRenderViewHostTestHarness {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    window_ = ui::WindowAndroid::CreateForTesting();
    window_->get()->AddChild(web_contents()->GetNativeView());
    bridge_ = std::make_unique<TestEmailVerificationBottomSheetBridge>(
        web_contents());
  }

  void TearDown() override {
    bridge_.reset();
    window_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window_;
  std::unique_ptr<TestEmailVerificationBottomSheetBridge> bridge_;
};

// Tests that accepting the bottom sheet runs the on_accepted callback.
TEST_F(EmailVerificationBottomSheetBridgeTest, OnUiAccepted) {
  base::MockCallback<base::OnceClosure> on_accepted;
  base::MockCallback<base::OnceCallback<void(
      AutofillClient::EmailVerificationPermissionUiStatus)>>
      on_dismissed;
  EXPECT_CALL(on_accepted, Run);
  EXPECT_CALL(on_dismissed, Run).Times(0);

  bridge_->RequestShowContent(u"google.com", u"user@example.com",
                              on_accepted.Get(), on_dismissed.Get(),
                              base::DoNothing());
  bridge_->OnUiAccepted(/*env=*/nullptr);

  // Accepting the prompt does not dismiss it.
  testing::Mock::VerifyAndClearExpectations(&on_dismissed);

  // When destroyed while still loading, on_dismissed is resolved with kOther.
  EXPECT_CALL(on_dismissed,
              Run(AutofillClient::EmailVerificationPermissionUiStatus::kOther));
  bridge_.reset();
}

// Tests that declining the bottom sheet forwards kDeclined to on_dismissed.
TEST_F(EmailVerificationBottomSheetBridgeTest, OnUiDismissedDeclined) {
  base::MockCallback<base::OnceClosure> on_accepted;
  base::MockCallback<base::OnceCallback<void(
      AutofillClient::EmailVerificationPermissionUiStatus)>>
      on_dismissed;
  EXPECT_CALL(on_accepted, Run).Times(0);
  EXPECT_CALL(
      on_dismissed,
      Run(AutofillClient::EmailVerificationPermissionUiStatus::kDeclined));

  bridge_->RequestShowContent(u"google.com", u"user@example.com",
                              on_accepted.Get(), on_dismissed.Get(),
                              base::DoNothing());
  bridge_->OnUiDismissed(
      /*env=*/nullptr,
      static_cast<int>(
          AutofillClient::EmailVerificationPermissionUiStatus::kDeclined));
}

// Tests that user dismissal (e.g. back press or swipe) forwards kUserAborted.
TEST_F(EmailVerificationBottomSheetBridgeTest, OnUiDismissedUserAborted) {
  base::MockCallback<base::OnceClosure> on_accepted;
  base::MockCallback<base::OnceCallback<void(
      AutofillClient::EmailVerificationPermissionUiStatus)>>
      on_dismissed;
  EXPECT_CALL(on_accepted, Run).Times(0);
  EXPECT_CALL(
      on_dismissed,
      Run(AutofillClient::EmailVerificationPermissionUiStatus::kUserAborted));

  bridge_->RequestShowContent(u"google.com", u"user@example.com",
                              on_accepted.Get(), on_dismissed.Get(),
                              base::DoNothing());
  bridge_->OnUiDismissed(
      /*env=*/nullptr,
      static_cast<int>(
          AutofillClient::EmailVerificationPermissionUiStatus::kUserAborted));
}

// Tests that tab destruction or tab switching forwards kTabGone.
TEST_F(EmailVerificationBottomSheetBridgeTest, OnUiDismissedTabGone) {
  base::MockCallback<base::OnceClosure> on_accepted;
  base::MockCallback<base::OnceCallback<void(
      AutofillClient::EmailVerificationPermissionUiStatus)>>
      on_dismissed;
  EXPECT_CALL(on_accepted, Run).Times(0);
  EXPECT_CALL(
      on_dismissed,
      Run(AutofillClient::EmailVerificationPermissionUiStatus::kTabGone));

  bridge_->RequestShowContent(u"google.com", u"user@example.com",
                              on_accepted.Get(), on_dismissed.Get(),
                              base::DoNothing());
  bridge_->OnUiDismissed(
      /*env=*/nullptr,
      static_cast<int>(
          AutofillClient::EmailVerificationPermissionUiStatus::kTabGone));
}

// Tests that fallback/unknown dismissal status forwards kOther.
TEST_F(EmailVerificationBottomSheetBridgeTest, OnUiDismissedOther) {
  base::MockCallback<base::OnceClosure> on_accepted;
  base::MockCallback<base::OnceCallback<void(
      AutofillClient::EmailVerificationPermissionUiStatus)>>
      on_dismissed;
  EXPECT_CALL(on_accepted, Run).Times(0);
  EXPECT_CALL(on_dismissed,
              Run(AutofillClient::EmailVerificationPermissionUiStatus::kOther));

  bridge_->RequestShowContent(u"google.com", u"user@example.com",
                              on_accepted.Get(), on_dismissed.Get(),
                              base::DoNothing());
  bridge_->OnUiDismissed(
      /*env=*/nullptr,
      static_cast<int>(
          AutofillClient::EmailVerificationPermissionUiStatus::kOther));
}

// Tests that calling Hide when Java bridge is not created is safe and does not
// crash.
TEST_F(EmailVerificationBottomSheetBridgeTest, HideWithoutJavaBridgeIsSafe) {
  bridge_->Hide();
}

// Tests that destroying the bridge while showing resolves callback with kOther.
TEST_F(EmailVerificationBottomSheetBridgeTest,
       DestroyWhileShowingInvokesCallback) {
  base::MockCallback<base::OnceCallback<void(
      AutofillClient::EmailVerificationPermissionUiStatus)>>
      on_dismissed;
  EXPECT_CALL(on_dismissed,
              Run(AutofillClient::EmailVerificationPermissionUiStatus::kOther));

  bridge_->RequestShowContent(u"google.com", u"user@example.com",
                              base::DoNothing(), on_dismissed.Get(),
                              base::DoNothing());
  bridge_.reset();
}

// Tests that requesting a new prompt while already showing rejects the new
// request with kOverlappingPrompt and leaves the existing callbacks active.
TEST_F(EmailVerificationBottomSheetBridgeTest,
       ReentrantRequestShowContentRejectsNewCallback) {
  base::MockCallback<base::OnceClosure> on_accepted1;
  base::MockCallback<base::OnceCallback<void(
      AutofillClient::EmailVerificationPermissionUiStatus)>>
      on_dismissed1;
  base::MockCallback<base::OnceClosure> on_accepted2;
  base::MockCallback<base::OnceCallback<void(
      AutofillClient::EmailVerificationPermissionUiStatus)>>
      on_dismissed2;

  EXPECT_CALL(on_accepted1, Run);
  EXPECT_CALL(on_dismissed1, Run).Times(0);
  EXPECT_CALL(on_dismissed2,
              Run(AutofillClient::EmailVerificationPermissionUiStatus::
                      kOverlappingPrompt));

  bridge_->RequestShowContent(u"google.com", u"user1@example.com",
                              on_accepted1.Get(), on_dismissed1.Get(),
                              base::DoNothing());
  bridge_->RequestShowContent(u"google.com", u"user2@example.com",
                              on_accepted2.Get(), on_dismissed2.Get(),
                              base::DoNothing());
  bridge_->OnUiAccepted(/*env=*/nullptr);

  testing::Mock::VerifyAndClearExpectations(&on_dismissed1);
  EXPECT_CALL(on_dismissed1,
              Run(AutofillClient::EmailVerificationPermissionUiStatus::kOther));
  bridge_.reset();
}

// Tests that requesting a new prompt while the sheet is in the loading state
// (after OnUiAccepted) rejects the new request with kOverlappingPrompt.
TEST_F(EmailVerificationBottomSheetBridgeTest,
       RequestShowContentWhileLoadingRejectsNewCallback) {
  base::MockCallback<base::OnceClosure> on_accepted1;
  base::MockCallback<base::OnceCallback<void(
      AutofillClient::EmailVerificationPermissionUiStatus)>>
      on_dismissed1;
  base::MockCallback<base::OnceCallback<void(
      AutofillClient::EmailVerificationPermissionUiStatus)>>
      on_dismissed2;

  EXPECT_CALL(on_accepted1, Run);
  EXPECT_CALL(on_dismissed1, Run).Times(0);
  EXPECT_CALL(on_dismissed2,
              Run(AutofillClient::EmailVerificationPermissionUiStatus::
                      kOverlappingPrompt));

  bridge_->RequestShowContent(u"google.com", u"user1@example.com",
                              on_accepted1.Get(), on_dismissed1.Get(),
                              base::DoNothing());
  bridge_->OnUiAccepted(/*env=*/nullptr);

  // Requesting again while loading must reject callback2 with
  // kOverlappingPrompt.
  bridge_->RequestShowContent(u"google.com", u"user2@example.com",
                              base::DoNothing(), on_dismissed2.Get(),
                              base::DoNothing());

  testing::Mock::VerifyAndClearExpectations(&on_dismissed1);
  EXPECT_CALL(on_dismissed1,
              Run(AutofillClient::EmailVerificationPermissionUiStatus::kOther));
  bridge_.reset();
}

// Tests that instantiating the bridge with a WebContents succeeds.
TEST_F(EmailVerificationBottomSheetBridgeTest, ConstructorWithWebContents) {
  auto bridge =
      std::make_unique<EmailVerificationBottomSheetBridge>(web_contents());
  EXPECT_NE(bridge, nullptr);
}

// Tests that the real bridge lazily constructs the Java bridge on
// RequestShowContent, handles Hide, and cleans up on destruction when a
// WindowAndroid is attached.
TEST_F(EmailVerificationBottomSheetBridgeTest,
       RequestShowContentAndHideWithWindow) {
  auto bridge =
      std::make_unique<EmailVerificationBottomSheetBridge>(web_contents());
  base::MockCallback<base::OnceCallback<void(
      AutofillClient::EmailVerificationPermissionUiStatus)>>
      on_dismissed1;
  // Since the test WindowAndroid has no BottomSheetController attached, the
  // Java bridge synchronously dismisses with kOther.
  EXPECT_CALL(on_dismissed1,
              Run(AutofillClient::EmailVerificationPermissionUiStatus::kOther));
  bridge->RequestShowContent(u"google.com", u"user@example.com",
                             base::DoNothing(), on_dismissed1.Get(),
                             base::DoNothing());
  bridge->Hide();

  // A second request should reconstruct the Java bridge and invoke it again.
  base::MockCallback<base::OnceCallback<void(
      AutofillClient::EmailVerificationPermissionUiStatus)>>
      on_dismissed2;
  EXPECT_CALL(on_dismissed2,
              Run(AutofillClient::EmailVerificationPermissionUiStatus::kOther));
  bridge->RequestShowContent(u"google.com", u"user@example.com",
                             base::DoNothing(), on_dismissed2.Get(),
                             base::DoNothing());
  bridge->Hide();
}

// Tests that RequestShowContent resolves with kOther when WebContents has no
// native window.
TEST_F(EmailVerificationBottomSheetBridgeTest,
       RequestShowContentWithNoWindowResolvesOther) {
  window_.reset();
  base::MockCallback<base::OnceCallback<void(
      AutofillClient::EmailVerificationPermissionUiStatus)>>
      on_dismissed;
  EXPECT_CALL(on_dismissed,
              Run(AutofillClient::EmailVerificationPermissionUiStatus::kOther));
  bridge_->RequestShowContent(u"google.com", u"user@example.com",
                              base::DoNothing(), on_dismissed.Get(),
                              base::DoNothing());
}

// Tests that OnUiDismissed invokes the dismissal callback passed to
// RequestShowContent when the sheet was accepted and remained open in loading
// state.
TEST_F(EmailVerificationBottomSheetBridgeTest, OnUiDismissedAfterAccepted) {
  base::MockCallback<base::OnceClosure> on_accepted;
  base::MockCallback<base::OnceCallback<void(
      AutofillClient::EmailVerificationPermissionUiStatus)>>
      on_dismissed;
  EXPECT_CALL(on_accepted, Run);
  EXPECT_CALL(
      on_dismissed,
      Run(AutofillClient::EmailVerificationPermissionUiStatus::kUserAborted));

  bridge_->RequestShowContent(u"google.com", u"user@example.com",
                              on_accepted.Get(), on_dismissed.Get(),
                              base::DoNothing());
  bridge_->OnUiAccepted(/*env=*/nullptr);
  bridge_->OnUiDismissed(
      /*env=*/nullptr,
      static_cast<int>(
          AutofillClient::EmailVerificationPermissionUiStatus::kUserAborted));
}

// Tests that after dismissal, subsequent RequestShowContent calls succeed.
TEST_F(EmailVerificationBottomSheetBridgeTest,
       RequestShowContentAfterDismissalSucceeds) {
  base::MockCallback<base::OnceClosure> on_accepted1;
  base::MockCallback<base::OnceCallback<void(
      AutofillClient::EmailVerificationPermissionUiStatus)>>
      on_dismissed1;
  EXPECT_CALL(
      on_dismissed1,
      Run(AutofillClient::EmailVerificationPermissionUiStatus::kDeclined));

  bridge_->RequestShowContent(u"google.com", u"user@example.com",
                              on_accepted1.Get(), on_dismissed1.Get(),
                              base::DoNothing());
  bridge_->OnUiDismissed(
      /*env=*/nullptr,
      static_cast<int>(
          AutofillClient::EmailVerificationPermissionUiStatus::kDeclined));

  // Second request on the same bridge should succeed.
  base::MockCallback<base::OnceClosure> on_accepted2;
  base::MockCallback<base::OnceCallback<void(
      AutofillClient::EmailVerificationPermissionUiStatus)>>
      on_dismissed2;
  EXPECT_CALL(on_accepted2, Run);
  EXPECT_CALL(
      on_dismissed2,
      Run(AutofillClient::EmailVerificationPermissionUiStatus::kAllowed));

  bridge_->RequestShowContent(u"google.com", u"user@example.com",
                              on_accepted2.Get(), on_dismissed2.Get(),
                              base::DoNothing());
  bridge_->OnUiAccepted(/*env=*/nullptr);
  bridge_->OnUiDismissed(
      /*env=*/nullptr,
      static_cast<int>(
          AutofillClient::EmailVerificationPermissionUiStatus::kAllowed));
}

// Tests that RequestShowContent formats the title and description with the
// settings link and passes the exact UTF-16 range of the link substring to
// Java.
TEST_F(EmailVerificationBottomSheetBridgeTest,
       ShowJavaBottomSheetFormatsDescriptionAndLinkRange) {
  bridge_->RequestShowContent(u"google.com", u"user@example.com",
                              base::DoNothing(), base::DoNothing(),
                              base::DoNothing());

  EXPECT_EQ(
      bridge_->last_title(),
      l10n_util::GetStringUTF16(IDS_AUTOFILL_EMAIL_VERIFIER_PROMPT_TITLE));
  const std::u16string link_text = l10n_util::GetStringUTF16(
      IDS_AUTOFILL_EMAIL_VERIFIER_PROMPT_SETTINGS_LINK);
  const std::u16string expected_description =
      l10n_util::GetStringFUTF16(IDS_AUTOFILL_EMAIL_VERIFIER_PROMPT_BODY,
                                 u"google.com", u"user@example.com", link_text);
  EXPECT_EQ(bridge_->last_description(), expected_description);
  ASSERT_GE(bridge_->last_link_start(), 0);
  ASSERT_LT(bridge_->last_link_start(), bridge_->last_link_end());
  ASSERT_LE(static_cast<size_t>(bridge_->last_link_end()),
            bridge_->last_description().size());
  EXPECT_EQ(bridge_->last_description().substr(
                bridge_->last_link_start(),
                bridge_->last_link_end() - bridge_->last_link_start()),
            link_text);
}

// Tests that OnSettingsLinkClicked invokes the repeating callback while shown.
TEST_F(EmailVerificationBottomSheetBridgeTest,
       OnSettingsLinkClickedInvokesCallback) {
  base::MockCallback<base::RepeatingClosure> on_settings_link_clicked;
  EXPECT_CALL(on_settings_link_clicked, Run).Times(2);

  bridge_->RequestShowContent(u"google.com", u"user@example.com",
                              base::DoNothing(), base::DoNothing(),
                              on_settings_link_clicked.Get());
  bridge_->OnSettingsLinkClicked(/*env=*/nullptr);
  bridge_->OnSettingsLinkClicked(/*env=*/nullptr);
}

// Tests that OnSettingsLinkClicked safely handles a callback that synchronously
// dismisses the sheet (e.g. navigating to settings in the same window).
TEST_F(EmailVerificationBottomSheetBridgeTest,
       OnSettingsLinkClickedHandlesReentrantDismissal) {
  base::MockCallback<base::OnceCallback<void(
      AutofillClient::EmailVerificationPermissionUiStatus)>>
      on_dismissed;
  EXPECT_CALL(
      on_dismissed,
      Run(AutofillClient::EmailVerificationPermissionUiStatus::kTabGone));

  int click_count = 0;
  bridge_->RequestShowContent(
      u"google.com", u"user@example.com", base::DoNothing(), on_dismissed.Get(),
      base::BindRepeating(
          [](TestEmailVerificationBottomSheetBridge* bridge, int* click_count) {
            ++(*click_count);
            bridge->OnUiDismissed(
                /*env=*/nullptr,
                static_cast<int>(
                    AutofillClient::EmailVerificationPermissionUiStatus::
                        kTabGone));
          },
          bridge_.get(), &click_count));

  bridge_->OnSettingsLinkClicked(/*env=*/nullptr);
  EXPECT_EQ(click_count, 1);
}

}  // namespace autofill
