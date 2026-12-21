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
  DefaultBrowserGenericPromoMediator* CreateMediator() {
    return [[DefaultBrowserGenericPromoMediator alloc]
        initWithPromosManager:&mock_promos_manager_];
  }

  testing::StrictMock<MockPromosManager> mock_promos_manager_;
};

// Tests that disconnecting the mediator reports the dismissal of the generic
// default browser promo to the Promos Manager, only once.
TEST_F(DefaultBrowserGenericPromoMediatorTest, DisconnectReportsDismissalOnce) {
  DefaultBrowserGenericPromoMediator* mediator = CreateMediator();
  EXPECT_CALL(mock_promos_manager_, CurrentPromo())
      .WillOnce(testing::Return(promos_manager::Promo::DefaultBrowser));
  EXPECT_CALL(mock_promos_manager_, PromoWasDismissed()).Times(1);

  [mediator disconnect];
  [mediator disconnect];
}

// Tests that disconnecting the mediator also dismisses an off-cycle default
// browser promo.
TEST_F(DefaultBrowserGenericPromoMediatorTest,
       DisconnectReportsOffCycleDismissal) {
  DefaultBrowserGenericPromoMediator* mediator = CreateMediator();
  EXPECT_CALL(mock_promos_manager_, CurrentPromo())
      .WillOnce(testing::Return(promos_manager::Promo::DefaultBrowserOffCycle));
  EXPECT_CALL(mock_promos_manager_, PromoWasDismissed()).Times(1);

  [mediator disconnect];
}

// Tests that disconnecting the mediator does not dismiss an unrelated promo.
TEST_F(DefaultBrowserGenericPromoMediatorTest,
       DisconnectDoesNotDismissUnrelatedPromo) {
  DefaultBrowserGenericPromoMediator* mediator = CreateMediator();
  EXPECT_CALL(mock_promos_manager_, CurrentPromo())
      .WillOnce(testing::Return(promos_manager::Promo::WhatsNew));
  EXPECT_CALL(mock_promos_manager_, PromoWasDismissed()).Times(0);

  [mediator disconnect];
}

}  // namespace
