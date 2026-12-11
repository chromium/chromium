// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/safari_data_import/coordinator/safari_data_import_reminder_promo_display_handler.h"

#import <memory>

#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/mock_promos_manager.h"
#import "ios/chrome/browser/safari_data_import/public/safari_data_import_ui_handler.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"

namespace {

// Test fixture for `SafariDataImportReminderPromoDisplayHandler`.
class SafariDataImportReminderPromoDisplayHandlerTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    mock_scene_handler_ = OCMProtocolMock(@protocol(SceneCommands));
    mock_promos_manager_ =
        std::make_unique<testing::StrictMock<MockPromosManager>>();
    handler_ = [[SafariDataImportReminderPromoDisplayHandler alloc]
        initWithSceneHandler:mock_scene_handler_
               promosManager:mock_promos_manager_.get()];
    ASSERT_TRUE(
        [handler_ conformsToProtocol:@protocol(SafariDataImportUIHandler)]);
    ui_handler_ = static_cast<id<SafariDataImportUIHandler>>(handler_);
  }

  id mock_scene_handler_;
  std::unique_ptr<testing::StrictMock<MockPromosManager>> mock_promos_manager_;
  SafariDataImportReminderPromoDisplayHandler* handler_;
  id<SafariDataImportUIHandler> ui_handler_;
};

// Tests that `-safariDataImportDidDismiss` reports the dismissal to the Promos
// Manager when `SafariImportRemindMeLater` is the current promo.
TEST_F(SafariDataImportReminderPromoDisplayHandlerTest,
       DismissReportsToPromosManagerWhenReminderPromoIsCurrent) {
  EXPECT_CALL(*mock_promos_manager_, CurrentPromo())
      .WillOnce(
          testing::Return(promos_manager::Promo::SafariImportRemindMeLater));
  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed());

  [ui_handler_ safariDataImportDidDismiss];
}

// Tests that `-safariDataImportDidDismiss` does not report a dismissal when
// another promo is currently displayed.
TEST_F(SafariDataImportReminderPromoDisplayHandlerTest,
       DismissDoesNothingWhenAnotherPromoIsCurrent) {
  EXPECT_CALL(*mock_promos_manager_, CurrentPromo())
      .WillOnce(testing::Return(promos_manager::Promo::WhatsNew));
  EXPECT_CALL(*mock_promos_manager_, PromoWasDismissed()).Times(0);

  [ui_handler_ safariDataImportDidDismiss];
}

// Tests that `-safariDataImportDidDismiss` safely does nothing if the Promos
// Manager has already been destroyed.
TEST_F(SafariDataImportReminderPromoDisplayHandlerTest,
       DismissDoesNothingAfterPromosManagerDestroyed) {
  mock_promos_manager_.reset();

  [ui_handler_ safariDataImportDidDismiss];
}

}  // namespace
