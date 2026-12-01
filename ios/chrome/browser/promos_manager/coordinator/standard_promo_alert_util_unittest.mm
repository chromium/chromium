// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/promos_manager/coordinator/standard_promo_alert_util.h"

#import "components/feature_engagement/public/feature_constants.h"
#import "ios/chrome/browser/promos_manager/coordinator/standard_promo_alert_provider.h"
#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/promo_config.h"
#import "ios/chrome/grit/ios_strings.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util_mac.h"

// Alert provider without the optional button texts. Records whether one of its
// own actions was invoked.
@interface StandardPromoAlertUtilTestProvider
    : NSObject <StandardPromoAlertProvider>

// Whether one of the provider's own alert actions was invoked.
@property(nonatomic, readonly) BOOL actionInvoked;

@end

@implementation StandardPromoAlertUtilTestProvider

- (PromoConfig)config {
  return PromoConfig(promos_manager::Promo::Test,
                     feature_engagement::kIPHDummyFeature);
}

- (void)standardPromoAlertDefaultAction {
  _actionInvoked = YES;
}

- (void)standardPromoAlertCancelAction {
  _actionInvoked = YES;
}

- (NSString*)title {
  return @"alert_title";
}

- (NSString*)message {
  return @"alert_message";
}

@end

// Alert provider that only customizes the text of the default action button.
@interface StandardPromoAlertUtilTestProviderWithDefaultButtonText
    : StandardPromoAlertUtilTestProvider
@end

@implementation StandardPromoAlertUtilTestProviderWithDefaultButtonText

- (NSString*)defaultActionButtonText {
  return @"default_action_text";
}

@end

// Alert provider that only customizes the text of the cancel action button.
@interface StandardPromoAlertUtilTestProviderWithCancelButtonText
    : StandardPromoAlertUtilTestProvider
@end

@implementation StandardPromoAlertUtilTestProviderWithCancelButtonText

- (NSString*)cancelActionButtonText {
  return @"cancel_action_text";
}

@end

namespace {

using StandardPromoAlertUtilTest = PlatformTest;

// Simulates a tap on `action`. `UIAlertAction` has no public API to trigger
// its block, so this reads it through key-value coding.
void TapAlertAction(UIAlertAction* action) {
  PromoAlertActionBlock action_block = [action valueForKey:@"handler"];
  if (action_block) {
    action_block(action);
  }
}

// Tests that the alert shows the title and the message of the provider, and
// falls back to the default button titles when the provider has none.
TEST_F(StandardPromoAlertUtilTest, UsesDefaultButtonTitles) {
  UIAlertController* alert = CreateStandardPromoAlert(
      [[StandardPromoAlertUtilTestProvider alloc] init], nil, nil);

  EXPECT_EQ(UIAlertControllerStyleAlert, alert.preferredStyle);
  EXPECT_NSEQ(@"alert_title", alert.title);
  EXPECT_NSEQ(@"alert_message", alert.message);

  ASSERT_EQ(2u, alert.actions.count);
  UIAlertAction* default_action = alert.actions[0];
  EXPECT_NSEQ(
      l10n_util::GetNSString(
          IDS_IOS_PROMOS_MANAGER_ALERT_PROMO_DEFAULT_PRIMARY_BUTTON_TEXT),
      default_action.title);
  EXPECT_EQ(UIAlertActionStyleDefault, default_action.style);
  EXPECT_EQ(default_action, alert.preferredAction);

  UIAlertAction* cancel_action = alert.actions[1];
  EXPECT_NSEQ(
      l10n_util::GetNSString(
          IDS_IOS_PROMOS_MANAGER_ALERT_PROMO_DEFAULT_CANCEL_BUTTON_TEXT),
      cancel_action.title);
  EXPECT_EQ(UIAlertActionStyleCancel, cancel_action.style);
}

// Tests that the alert uses the default button text of the provider when it
// has one, without affecting the cancel button.
TEST_F(StandardPromoAlertUtilTest, UsesProviderDefaultButtonText) {
  UIAlertController* alert = CreateStandardPromoAlert(
      [[StandardPromoAlertUtilTestProviderWithDefaultButtonText alloc] init],
      nil, nil);

  ASSERT_EQ(2u, alert.actions.count);
  EXPECT_NSEQ(@"default_action_text", alert.actions[0].title);
  EXPECT_NSEQ(
      l10n_util::GetNSString(
          IDS_IOS_PROMOS_MANAGER_ALERT_PROMO_DEFAULT_CANCEL_BUTTON_TEXT),
      alert.actions[1].title);
}

// Tests that the alert uses the cancel button text of the provider when it has
// one, without affecting the default button.
TEST_F(StandardPromoAlertUtilTest, UsesProviderCancelButtonText) {
  UIAlertController* alert = CreateStandardPromoAlert(
      [[StandardPromoAlertUtilTestProviderWithCancelButtonText alloc] init],
      nil, nil);

  ASSERT_EQ(2u, alert.actions.count);
  EXPECT_NSEQ(
      l10n_util::GetNSString(
          IDS_IOS_PROMOS_MANAGER_ALERT_PROMO_DEFAULT_PRIMARY_BUTTON_TEXT),
      alert.actions[0].title);
  EXPECT_NSEQ(@"cancel_action_text", alert.actions[1].title);
}

// Tests that tapping an action only runs the block of that action, passes the
// tapped `UIAlertAction`, and leaves the actions of the provider to the caller.
TEST_F(StandardPromoAlertUtilTest, RunsBlockOfTappedAction) {
  StandardPromoAlertUtilTestProvider* provider =
      [[StandardPromoAlertUtilTestProvider alloc] init];
  __block int default_block_run_count = 0;
  __block int cancel_block_run_count = 0;
  __block UIAlertAction* tapped_default_action = nil;
  __block UIAlertAction* tapped_cancel_action = nil;
  UIAlertController* alert = CreateStandardPromoAlert(
      provider,
      ^(UIAlertAction* action) {
        default_block_run_count++;
        tapped_default_action = action;
      },
      ^(UIAlertAction* action) {
        cancel_block_run_count++;
        tapped_cancel_action = action;
      });
  ASSERT_EQ(2u, alert.actions.count);

  TapAlertAction(alert.actions[0]);
  EXPECT_EQ(1, default_block_run_count);
  EXPECT_EQ(0, cancel_block_run_count);
  EXPECT_EQ(alert.actions[0], tapped_default_action);

  TapAlertAction(alert.actions[1]);
  EXPECT_EQ(1, default_block_run_count);
  EXPECT_EQ(1, cancel_block_run_count);
  EXPECT_EQ(alert.actions[1], tapped_cancel_action);

  EXPECT_FALSE(provider.actionInvoked);
}

// Tests that passing `nil` blocks installs no action blocks and tapping an
// action does nothing.
TEST_F(StandardPromoAlertUtilTest, ToleratesNilBlocks) {
  StandardPromoAlertUtilTestProvider* provider =
      [[StandardPromoAlertUtilTestProvider alloc] init];
  UIAlertController* alert = CreateStandardPromoAlert(provider, nil, nil);
  ASSERT_EQ(2u, alert.actions.count);
  EXPECT_FALSE([alert.actions[0] valueForKey:@"handler"]);
  EXPECT_FALSE([alert.actions[1] valueForKey:@"handler"]);

  TapAlertAction(alert.actions[0]);
  TapAlertAction(alert.actions[1]);

  EXPECT_FALSE(provider.actionInvoked);
}

}  // namespace
