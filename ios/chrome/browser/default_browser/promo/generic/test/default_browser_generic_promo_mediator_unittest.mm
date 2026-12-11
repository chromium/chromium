// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/default_browser/promo/generic/coordinator/default_browser_generic_promo_mediator.h"

#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/mock_promos_manager.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

// Test fixture for `DefaultBrowserGenericPromoMediator`.
class DefaultBrowserGenericPromoMediatorTest : public PlatformTest {
 protected:
  DefaultBrowserGenericPromoMediator* CreateMediator(BOOL fromRemindMeLater) {
    return [[DefaultBrowserGenericPromoMediator alloc]
        initWithPromosManager:&mock_promos_manager_
            fromRemindMeLater:fromRemindMeLater];
  }

  testing::StrictMock<MockPromosManager> mock_promos_manager_;
};

// Tests that disconnecting the mediator reports the dismissal of the generic
// default browser promo to the Promos Manager, only once.
TEST_F(DefaultBrowserGenericPromoMediatorTest, DisconnectReportsDismissalOnce) {
  DefaultBrowserGenericPromoMediator* mediator = CreateMediator(NO);
  EXPECT_CALL(mock_promos_manager_, CurrentPromo())
      .WillOnce(testing::Return(promos_manager::Promo::DefaultBrowser));
  EXPECT_CALL(mock_promos_manager_, PromoWasDismissed()).Times(1);

  [mediator disconnect];
  [mediator disconnect];
}

// Tests that disconnecting a generic mediator also dismisses an off-cycle
// default browser promo.
TEST_F(DefaultBrowserGenericPromoMediatorTest,
       DisconnectReportsOffCycleDismissal) {
  DefaultBrowserGenericPromoMediator* mediator = CreateMediator(NO);
  EXPECT_CALL(mock_promos_manager_, CurrentPromo())
      .WillOnce(testing::Return(promos_manager::Promo::DefaultBrowserOffCycle));
  EXPECT_CALL(mock_promos_manager_, PromoWasDismissed()).Times(1);

  [mediator disconnect];
}

// Tests that disconnecting a generic mediator does not dismiss an incoming
// Remind Me Later promo.
TEST_F(DefaultBrowserGenericPromoMediatorTest,
       GenericMediatorDoesNotDismissRemindMeLaterPromo) {
  DefaultBrowserGenericPromoMediator* mediator = CreateMediator(NO);
  EXPECT_CALL(mock_promos_manager_, CurrentPromo())
      .WillOnce(
          testing::Return(promos_manager::Promo::DefaultBrowserRemindMeLater));
  EXPECT_CALL(mock_promos_manager_, PromoWasDismissed()).Times(0);

  [mediator disconnect];
}

// Tests that disconnecting a Remind Me Later mediator dismisses
// `DefaultBrowserRemindMeLater` and skips unrelated promos.
TEST_F(DefaultBrowserGenericPromoMediatorTest,
       RemindMeLaterMediatorGuardsAgainstCurrentPromo) {
  DefaultBrowserGenericPromoMediator* matching_mediator = CreateMediator(YES);
  EXPECT_CALL(mock_promos_manager_, CurrentPromo())
      .WillOnce(
          testing::Return(promos_manager::Promo::DefaultBrowserRemindMeLater));
  EXPECT_CALL(mock_promos_manager_, PromoWasDismissed()).Times(1);
  [matching_mediator disconnect];

  DefaultBrowserGenericPromoMediator* mismatched_mediator = CreateMediator(YES);
  EXPECT_CALL(mock_promos_manager_, CurrentPromo())
      .WillOnce(testing::Return(promos_manager::Promo::WhatsNew));
  EXPECT_CALL(mock_promos_manager_, PromoWasDismissed()).Times(0);
  [mismatched_mediator disconnect];
}

}  // namespace
