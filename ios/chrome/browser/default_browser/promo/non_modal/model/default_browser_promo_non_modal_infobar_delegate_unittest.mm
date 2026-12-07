// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/promo/non_modal/model/default_browser_promo_non_modal_infobar_delegate.h"

#import <memory>
#import <string>

#import "base/functional/callback_helpers.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "ios/chrome/browser/default_browser/model/features.h"
#import "ios/chrome/browser/default_browser/model/utils.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util.h"

namespace {

// Expected title and message string IDs for an experiment arm.
struct ArmTestCase {
  std::string arm_value;
  int title_id;
  int message_id;
};

// Returns a delegate for `reason` with no-op callbacks.
std::unique_ptr<DefaultBrowserPromoNonModalInfoBarDelegate> CreateDelegate(
    NonModalDefaultBrowserPromoReason reason) {
  return std::make_unique<DefaultBrowserPromoNonModalInfoBarDelegate>(
      reason, base::DoNothing(), base::DoNothing());
}

// Expects the strings of a delegate for `reason` to match `title_id` and
// `message_id`.
void ExpectStrings(NonModalDefaultBrowserPromoReason reason,
                   int title_id,
                   int message_id) {
  auto delegate = CreateDelegate(reason);
  EXPECT_EQ(l10n_util::GetStringUTF16(title_id), delegate->GetTitleText());
  EXPECT_EQ(l10n_util::GetStringUTF16(message_id), delegate->GetMessageText());
}

}  // namespace

using DefaultBrowserPromoNonModalInfoBarDelegateTest = PlatformTest;

// Tests that the default Omnibox Paste strings are used when the experiment
// feature is disabled.
TEST_F(DefaultBrowserPromoNonModalInfoBarDelegateTest,
       OmniboxPasteFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kOmniboxPastePromoExperiment);

  ExpectStrings(
      NonModalDefaultBrowserPromoReason::PromoReasonOmniboxPaste,
      IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE,
      IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION);
}

// Tests that the first arm's strings are used when the Omnibox Paste
// experiment feature is enabled but no arm is specified.
TEST_F(DefaultBrowserPromoNonModalInfoBarDelegateTest,
       OmniboxPasteFeatureEnabledNoArm) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kOmniboxPastePromoExperiment);

  ExpectStrings(
      NonModalDefaultBrowserPromoReason::PromoReasonOmniboxPaste,
      IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP1,
      IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP1);
}

// Tests that the correct strings are used for each Omnibox Paste experiment
// arm.
TEST_F(DefaultBrowserPromoNonModalInfoBarDelegateTest,
       OmniboxPasteExperimentArms) {
  const ArmTestCase kTestCases[] = {
      {"1", IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP1,
       IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP1},
      {"2", IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP2,
       IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP2},
      {"3", IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP3,
       IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP3},
      {"4", IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP4,
       IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP4},
      {"5", IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP5,
       IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP5},
      {"6", IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP6,
       IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP6},
      {"7", IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP7,
       IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP7},
      {"8", IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP8,
       IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP8},
      {"9", IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP9,
       IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP9},
      {"10", IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_TITLE_EXP10,
       IDS_IOS_DEFAULT_BROWSER_NON_MODAL_OMNIBOX_NAVIGATION_DESCRIPTION_EXP10},
  };

  for (const ArmTestCase& test_case : kTestCases) {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        kOmniboxPastePromoExperiment, {{"arm", test_case.arm_value}});

    ExpectStrings(NonModalDefaultBrowserPromoReason::PromoReasonOmniboxPaste,
                  test_case.title_id, test_case.message_id);
  }
}

// Tests that the default App Switcher strings are used when the experiment
// feature is disabled.
TEST_F(DefaultBrowserPromoNonModalInfoBarDelegateTest,
       AppSwitcherFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kAppSwitcherPromoExperiment);

  ExpectStrings(NonModalDefaultBrowserPromoReason::PromoReasonAppSwitcher,
                IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_TITLE,
                IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_DESCRIPTION);
}

// Tests that the first arm's strings are used when the App Switcher experiment
// feature is enabled but no arm is specified.
TEST_F(DefaultBrowserPromoNonModalInfoBarDelegateTest,
       AppSwitcherFeatureEnabledNoArm) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kAppSwitcherPromoExperiment);

  ExpectStrings(NonModalDefaultBrowserPromoReason::PromoReasonAppSwitcher,
                IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_TITLE_EXP1,
                IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_DESCRIPTION_EXP1);
}

// Tests that the correct strings are used for each App Switcher experiment arm.
TEST_F(DefaultBrowserPromoNonModalInfoBarDelegateTest,
       AppSwitcherExperimentArms) {
  const ArmTestCase kTestCases[] = {
      {"1", IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_TITLE_EXP1,
       IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_DESCRIPTION_EXP1},
      {"2", IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_TITLE_EXP2,
       IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_DESCRIPTION_EXP2},
      {"3", IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_TITLE_EXP3,
       IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_DESCRIPTION_EXP3},
      {"4", IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_TITLE_EXP4,
       IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_DESCRIPTION_EXP4},
      {"5", IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_TITLE_EXP5,
       IDS_IOS_DEFAULT_BROWSER_NON_MODAL_1P_APP_DESCRIPTION_EXP5},
  };

  for (const ArmTestCase& test_case : kTestCases) {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        kAppSwitcherPromoExperiment,
        {{"AppSwitcherPromoExperimentArm", test_case.arm_value}});

    ExpectStrings(NonModalDefaultBrowserPromoReason::PromoReasonAppSwitcher,
                  test_case.title_id, test_case.message_id);
  }
}

// Tests the strings of the Share promo.
TEST_F(DefaultBrowserPromoNonModalInfoBarDelegateTest, ShareStrings) {
  ExpectStrings(NonModalDefaultBrowserPromoReason::PromoReasonShare,
                IDS_IOS_DEFAULT_BROWSER_NON_MODAL_SHARE_TITLE,
                IDS_IOS_DEFAULT_BROWSER_NON_MODAL_SHARE_DESCRIPTION);
}

// Tests the banner configuration shared by all promo reasons.
TEST_F(DefaultBrowserPromoNonModalInfoBarDelegateTest, BannerConfiguration) {
  auto delegate =
      CreateDelegate(NonModalDefaultBrowserPromoReason::PromoReasonShare);

  EXPECT_EQ(infobars::InfoBarDelegate::
                DEFAULT_BROWSER_NON_MODAL_PROMO_INFOBAR_DELEGATE_IOS,
            delegate->GetIdentifier());
  EXPECT_EQ(ConfirmInfoBarDelegate::BUTTON_OK, delegate->GetButtons());
  EXPECT_EQ(
      l10n_util::GetStringUTF16(IDS_IOS_DEFAULT_NON_MODAL_PRIMARY_BUTTON_TEXT),
      delegate->GetButtonLabel(ConfirmInfoBarDelegate::BUTTON_OK));
  EXPECT_FALSE(delegate->UseIconBackgroundTint());
  EXPECT_FALSE(delegate->ShouldExpire({}));
}

// Tests that accepting the promo runs the accept callback once.
TEST_F(DefaultBrowserPromoNonModalInfoBarDelegateTest, AcceptRunsCallback) {
  base::test::TestFuture<void> accept_future;
  DefaultBrowserPromoNonModalInfoBarDelegate delegate(
      NonModalDefaultBrowserPromoReason::PromoReasonShare,
      accept_future.GetCallback(), base::DoNothing());

  EXPECT_TRUE(delegate.Accept());
  EXPECT_TRUE(accept_future.IsReady());
  // A second tap must not crash nor run the callback again.
  EXPECT_TRUE(delegate.Accept());
}

// Tests that destroying the delegate runs the destroyed callback.
TEST_F(DefaultBrowserPromoNonModalInfoBarDelegateTest,
       DestructionRunsCallback) {
  base::test::TestFuture<void> destroyed_future;
  auto delegate = std::make_unique<DefaultBrowserPromoNonModalInfoBarDelegate>(
      NonModalDefaultBrowserPromoReason::PromoReasonShare, base::DoNothing(),
      destroyed_future.GetCallback());
  EXPECT_FALSE(destroyed_future.IsReady());

  delegate.reset();
  EXPECT_TRUE(destroyed_future.IsReady());
}
