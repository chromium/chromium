// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/bwg/first_run/ui/gemini_consent_view_controller.h"

#import "ios/chrome/browser/intelligence/bwg/first_run/ui/gemini_consent_configuration.h"
#import "ios/chrome/browser/intelligence/bwg/first_run/ui/gemini_consent_configuration_factory.h"
#import "ios/chrome/browser/intelligence/bwg/first_run/ui/gemini_first_run_mutator.h"
#import "ios/chrome/browser/intelligence/bwg/first_run/ui/gemini_first_run_step.h"
#import "ios/chrome/browser/intelligence/bwg/utils/gemini_constants.h"
#import "ios/chrome/common/ui/button_stack/button_stack_configuration.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

namespace {

// Appends the subviews of `view` of class `view_class` to `views`, recursively.
void CollectSubviewsOfClass(UIView* view,
                            Class view_class,
                            NSMutableArray<UIView*>* views) {
  for (UIView* subview in view.subviews) {
    if ([subview isKindOfClass:view_class]) {
      [views addObject:subview];
    }
    CollectSubviewsOfClass(subview, view_class, views);
  }
}

}  // namespace

// Test fixture for GeminiConsentViewController.
class GeminiConsentViewControllerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    mock_mutator_ = OCMProtocolMock(@protocol(GeminiFirstRunMutator));
  }

  void TearDown() override {
    mock_mutator_ = nil;
    PlatformTest::TearDown();
  }

  GeminiConsentViewController* CreateViewController(
      BOOL is_account_managed,
      NSString* country = nil,
      BOOL use_strict_consent = NO) {
    GeminiConsentConfiguration* config = [GeminiConsentConfigurationFactory
        newUserConfigurationForManaged:is_account_managed
                                strict:use_strict_consent
                               country:country];
    GeminiConsentViewController* controller =
        [[GeminiConsentViewController alloc] initWithConfiguration:config];
    controller.mutator = mock_mutator_;
    // Force view initialization since this view controller is never added into
    // the hierarchy in this unit test.
    [controller view];
    [controller viewWillLayoutSubviews];
    return controller;
  }

  id mock_mutator_;
};

// Tests initialization with a managed account.
TEST_F(GeminiConsentViewControllerTest, InitializationWithManagedAccount) {
  GeminiConsentViewController* view_controller =
      CreateViewController(YES, @"us");

  EXPECT_NE(nil, view_controller);
  EXPECT_TRUE(view_controller.view);
  EXPECT_TRUE(view_controller.navigationItem.hidesBackButton);
}

// Tests initialization with a non-managed account.
TEST_F(GeminiConsentViewControllerTest, InitializationWithNonManagedAccount) {
  GeminiConsentViewController* view_controller =
      CreateViewController(NO, @"us");

  EXPECT_NE(nil, view_controller);
  EXPECT_TRUE(view_controller.view);
  EXPECT_TRUE(view_controller.navigationItem.hidesBackButton);
}

// Tests that VoiceOver announces the title of the Gemini Actor consent as a
// heading, and skips its decorative icons.
TEST_F(GeminiConsentViewControllerTest, ActorConsentAccessibility) {
  GeminiConsentViewController* view_controller =
      [[GeminiConsentViewController alloc]
          initWithConfiguration:[GeminiConsentConfigurationFactory
                                    actorConfiguration]];
  [view_controller view];

  NSMutableArray<UIView*>* labels = [NSMutableArray array];
  CollectSubviewsOfClass(view_controller.view, [UILabel class], labels);
  NSString* title = l10n_util::GetNSString(IDS_IOS_GEMINI_ACTOR_CONSENT_TITLE);
  BOOL found_title = NO;
  for (UILabel* label in labels) {
    if (![label.text isEqualToString:title]) {
      continue;
    }
    found_title = YES;
    EXPECT_TRUE(label.accessibilityTraits & UIAccessibilityTraitHeader);
  }
  EXPECT_TRUE(found_title);

  NSMutableArray<UIView*>* image_views = [NSMutableArray array];
  CollectSubviewsOfClass(view_controller.view, [UIImageView class],
                         image_views);
  // The header icon and the icon of each of the three rows.
  EXPECT_EQ(image_views.count, 4u);
  for (UIView* image_view in image_views) {
    EXPECT_FALSE(image_view.isAccessibilityElement);
  }
}

// Tests that tapping the primary button calls the right mutator function.
TEST_F(GeminiConsentViewControllerTest, PrimaryButtonCallsMutator) {
  GeminiConsentViewController* view_controller =
      CreateViewController(NO, @"us");
  OCMExpect([mock_mutator_ didAcceptConsent]);
  [view_controller didTapPrimaryButton];
  EXPECT_OCMOCK_VERIFY(mock_mutator_);
}

// Tests that tapping the secondary button calls the right mutator function.
TEST_F(GeminiConsentViewControllerTest, SecondaryButtonCallsMutator) {
  GeminiConsentViewController* view_controller =
      CreateViewController(NO, @"us");
  OCMExpect([mock_mutator_ didDeclineConsent]);
  [view_controller didTapSecondaryButton];
  EXPECT_OCMOCK_VERIFY(mock_mutator_);
}

// Tests that buttonStackConfiguration returns the appropriate primary button
// string for standard and strict consent.
TEST_F(GeminiConsentViewControllerTest, ButtonStackConfigurationStrings) {
  GeminiConsentViewController* normal_controller = CreateViewController(
      /*is_account_managed=*/NO, @"us", /*use_strict_consent=*/NO);
  ButtonStackConfiguration* normal_config =
      [normal_controller buttonStackConfiguration];
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_BWG_CONSENT_PRIMARY_BUTTON),
              normal_config.primaryActionString);

  GeminiConsentViewController* u18_controller = CreateViewController(
      /*is_account_managed=*/NO, @"us", /*use_strict_consent=*/YES);
  ButtonStackConfiguration* u18_config =
      [u18_controller buttonStackConfiguration];
  EXPECT_NSEQ(
      l10n_util::GetNSString(IDS_IOS_GEMINI_CONSENT_PRIMARY_BUTTON_STRICT),
      u18_config.primaryActionString);
}
