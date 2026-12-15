// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/android/autofill/autofill_save_iban_bottom_sheet_bridge.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "base/android/jni_android.h"
#include "base/functional/bind.h"
#include "base/test/bind.h"
#include "chrome/browser/ui/android/autofill/autofill_save_iban_delegate.h"
#include "chrome/browser/ui/android/tab_model/tab_model_test_helper.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/autofill/core/browser/payments/autofill_save_iban_ui_info.h"
#include "components/autofill/core/browser/payments/payments_autofill_client.h"
#include "components/browser_ui/device_lock/android/test_device_lock_bridge.h"
#include "content/public/browser/web_contents.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/android/window_android.h"

namespace autofill {
namespace {

using SaveIbanOfferUserDecision =
    payments::PaymentsAutofillClient::SaveIbanOfferUserDecision;
using CallbackArgs = std::pair<SaveIbanOfferUserDecision, std::u16string>;

constexpr char16_t kSecondIban[] = u"DE89 3704 0044 0532 0130 00";

class AutofillSaveIbanBottomSheetBridgeTest
    : public ChromeRenderViewHostTestHarness {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    window_ = ui::WindowAndroid::CreateForTesting();
    window_->get()->AddChild(web_contents()->GetNativeView());
    tab_model_ = std::make_unique<TestTabModel>(profile());
    bridge_ = std::make_unique<AutofillSaveIbanBottomSheetBridge>(
        window_->get(), tab_model_.get());
  }

  void TearDown() override {
    // A delegate still held by the bridge points at `web_contents()`, which
    // the harness destroys below.
    bridge_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  // Creates a delegate whose decision is recorded in `*result`.
  std::unique_ptr<AutofillSaveIbanDelegate> CreateDelegate(
      std::optional<CallbackArgs>* result) {
    return std::make_unique<AutofillSaveIbanDelegate>(
        base::BindOnce(
            [](std::optional<CallbackArgs>* result,
               SaveIbanOfferUserDecision decision,
               std::u16string_view nickname) {
              result->emplace(decision, std::u16string(nickname));
            },
            result),
        web_contents());
  }

  // Replaces the device lock bridge of `delegate` with a test double and
  // returns it. The returned reference is owned by `delegate`.
  TestDeviceLockBridge& InjectTestDeviceLockBridge(
      AutofillSaveIbanDelegate& delegate) {
    auto device_lock_bridge = std::make_unique<TestDeviceLockBridge>();
    TestDeviceLockBridge& device_lock_bridge_ref = *device_lock_bridge;
    delegate.SetDeviceLockBridgeForTesting(std::move(device_lock_bridge));
    return device_lock_bridge_ref;
  }

  AutofillSaveIbanBottomSheetBridge& bridge() { return *bridge_; }

 private:
  std::unique_ptr<ui::WindowAndroid::ScopedWindowAndroidForTesting> window_;
  std::unique_ptr<TestTabModel> tab_model_;
  std::unique_ptr<AutofillSaveIbanBottomSheetBridge> bridge_;
};

// Regression test for crbug.com/593958653: a second save IBAN request that
// arrives while a first prompt is still pending must not replace the pending
// delegate. Otherwise the sheet showing the first IBAN would save the second.
TEST_F(AutofillSaveIbanBottomSheetBridgeTest,
       RequestShowContent_WhilePending_DropsNewRequest) {
  static constexpr char16_t kNickname[] = u"My savings";
  std::optional<CallbackArgs> first_result;
  std::optional<CallbackArgs> second_result;
  std::unique_ptr<AutofillSaveIbanDelegate> first_delegate =
      CreateDelegate(&first_result);
  // Owned by `first_delegate`, which the bridge keeps alive until the first
  // prompt is resolved below.
  TestDeviceLockBridge& first_device_lock_bridge =
      InjectTestDeviceLockBridge(*first_delegate);
  bridge().SetSaveIbanDelegateForTesting(std::move(first_delegate));

  bridge().RequestShowContent(
      AutofillSaveIbanUiInfo::CreateForLocalSave(kSecondIban),
      CreateDelegate(&second_result));

  // The second request is dropped without running its callback: the user
  // never saw a prompt for it, so it must not count as ignored (strike).
  EXPECT_FALSE(second_result.has_value());
  EXPECT_FALSE(first_result.has_value());

  // Accepting the sheet still runs the delegate of the first (displayed) IBAN.
  bridge().OnUiAccepted(base::android::AttachCurrentThread(), kNickname);
  first_device_lock_bridge.SimulateFinishedCheckingDeviceLockRequirements(
      /*are_device_lock_requirements_met=*/true);
  EXPECT_THAT(first_result,
              testing::Optional(testing::Pair(
                  SaveIbanOfferUserDecision::kAccepted, kNickname)));
  EXPECT_FALSE(second_result.has_value());
}

TEST_F(AutofillSaveIbanBottomSheetBridgeTest,
       RequestShowContent_WhilePending_FirstPromptCanStillBeCanceled) {
  std::optional<CallbackArgs> first_result;
  std::optional<CallbackArgs> second_result;
  bridge().SetSaveIbanDelegateForTesting(CreateDelegate(&first_result));

  bridge().RequestShowContent(
      AutofillSaveIbanUiInfo::CreateForLocalSave(kSecondIban),
      CreateDelegate(&second_result));
  bridge().OnUiCanceled(base::android::AttachCurrentThread());

  EXPECT_THAT(first_result,
              testing::Optional(testing::Pair(
                  SaveIbanOfferUserDecision::kDeclined, std::u16string())));
  EXPECT_FALSE(second_result.has_value());
}

// The test window has no BottomSheetController attached, so the Java bridge
// cannot create a sheet and reports that back. Native must then drop the
// delegate (without running its callback) instead of keeping it pending,
// which would block all later prompts.
TEST_F(AutofillSaveIbanBottomSheetBridgeTest,
       RequestShowContent_JavaCannotShowSheet_DropsDelegate) {
  static constexpr char16_t kIban[] = u"CH56 0483 5012 3456 7800 9";
  std::optional<CallbackArgs> result;
  bridge().RequestShowContent(AutofillSaveIbanUiInfo::CreateForLocalSave(kIban),
                              CreateDelegate(&result));
  EXPECT_FALSE(result.has_value());

  // Had the delegate been kept, this would run its callback with kDeclined.
  bridge().OnUiCanceled(base::android::AttachCurrentThread());
  EXPECT_FALSE(result.has_value());
}

// Hide() dismisses the current prompt without a user decision; the pending
// delegate must not survive it.
TEST_F(AutofillSaveIbanBottomSheetBridgeTest, Hide_DropsPendingDelegate) {
  std::optional<CallbackArgs> result;
  bridge().SetSaveIbanDelegateForTesting(CreateDelegate(&result));

  bridge().Hide();
  EXPECT_FALSE(result.has_value());

  bridge().OnUiCanceled(base::android::AttachCurrentThread());
  EXPECT_FALSE(result.has_value());
}

// The save callback runs inside AutofillSaveIbanDelegate::OnAfterDeviceLockUi()
// and may re-enter the bridge, e.g. IbanUploadCompleted() -> Hide(), which
// destroys the very delegate that is running the callback. The delegate must
// not touch its members afterwards (ASan bots catch a regression here).
TEST_F(AutofillSaveIbanBottomSheetBridgeTest,
       OnUiAccepted_SaveCallbackHidesBridge_DoesNotUseDestroyedDelegate) {
  bool callback_run = false;
  auto delegate = std::make_unique<AutofillSaveIbanDelegate>(
      base::BindLambdaForTesting(
          [&](SaveIbanOfferUserDecision decision,
              std::u16string_view /*user_provided_nickname*/) {
            EXPECT_EQ(decision, SaveIbanOfferUserDecision::kAccepted);
            callback_run = true;
            bridge().Hide();
          }),
      web_contents());
  TestDeviceLockBridge& device_lock_bridge =
      InjectTestDeviceLockBridge(*delegate);
  bridge().SetSaveIbanDelegateForTesting(std::move(delegate));

  bridge().OnUiAccepted(base::android::AttachCurrentThread(), u"");
  device_lock_bridge.SimulateFinishedCheckingDeviceLockRequirements(
      /*are_device_lock_requirements_met=*/true);
  EXPECT_TRUE(callback_run);

  // The delegate is gone; a late UI event must be a no-op.
  bridge().OnUiCanceled(base::android::AttachCurrentThread());
}

}  // namespace
}  // namespace autofill
