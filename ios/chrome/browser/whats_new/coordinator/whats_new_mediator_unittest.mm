// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/whats_new/coordinator/whats_new_mediator.h"

#import <memory>

#import "ios/chrome/browser/promos_manager/model/constants.h"
#import "ios/chrome/browser/promos_manager/model/mock_promos_manager.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/public/commands/whats_new_commands.h"
#import "ios/chrome/browser/url_loading/model/fake_url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/url_loading/model/url_loading_notifier_browser_agent.h"
#import "ios/chrome/browser/whats_new/ui/data_source/whats_new_item.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"
#import "url/gurl.h"

namespace {

// Test fixture for `WhatsNewMediator`.
class WhatsNewMediatorTest : public PlatformTest {
 protected:
  void TearDown() override {
    [mediator_ disconnect];
    mediator_ = nil;
    PlatformTest::TearDown();
  }

  testing::StrictMock<MockPromosManager> promos_manager_;
  WhatsNewMediator* mediator_ = [[WhatsNewMediator alloc] init];
};

// Tests that disconnecting the mediator reports the dismissal of What's New to
// the Promos Manager, only once, when What's New is displayed as a promo.
TEST_F(WhatsNewMediatorTest, DisconnectReportsDismissalWhenDisplayedAsPromo) {
  mediator_.promosManager = &promos_manager_;

  EXPECT_CALL(promos_manager_, CurrentPromo())
      .WillOnce(testing::Return(promos_manager::Promo::WhatsNew));
  EXPECT_CALL(promos_manager_, PromoWasDismissed()).Times(1);
  [mediator_ disconnect];
  [mediator_ disconnect];

  EXPECT_FALSE(mediator_.promosManager);
}

// Tests that disconnecting the mediator does not report a dismissal when
// another promo is currently displayed.
TEST_F(WhatsNewMediatorTest,
       DisconnectDoesNotReportDismissalWhenAnotherPromoIsCurrent) {
  mediator_.promosManager = &promos_manager_;

  EXPECT_CALL(promos_manager_, CurrentPromo())
      .WillOnce(testing::Return(promos_manager::Promo::DefaultBrowser));
  EXPECT_CALL(promos_manager_, PromoWasDismissed()).Times(0);
  [mediator_ disconnect];

  EXPECT_FALSE(mediator_.promosManager);
}

// Tests that tapping a `kNewTab` primary action still loads the new tab URL
// when `-dismissWhatsNew` synchronously disconnects the mediator and clears
// `urlLoadingAgent`.
TEST_F(WhatsNewMediatorTest,
       DidTapNewTabPrimaryActionLoadsNewTabAfterDismissDisconnectsMediator) {
  web::WebTaskEnvironment task_environment;
  std::unique_ptr<TestProfileIOS> profile = TestProfileIOS::Builder().Build();
  TestBrowser browser(profile.get());
  UrlLoadingNotifierBrowserAgent::CreateForBrowser(&browser);
  FakeUrlLoadingBrowserAgent::InjectForBrowser(&browser);
  FakeUrlLoadingBrowserAgent* fake_url_loader =
      FakeUrlLoadingBrowserAgent::FromUrlLoadingBrowserAgent(
          UrlLoadingBrowserAgent::FromBrowser(&browser));

  id mock_whats_new_handler = OCMProtocolMock(@protocol(WhatsNewCommands));
  WhatsNewMediator* mediator = mediator_;
  OCMExpect([mock_whats_new_handler dismissWhatsNew])
      .andDo(^(NSInvocation* invocation) {
        [mediator disconnect];
      });

  mediator_.urlLoadingAgent = fake_url_loader;
  mediator_.whatsNewHandler = mock_whats_new_handler;

  [mediator_ didTapActionButton:WhatsNewType::kSearchTabs
                  primaryAction:WhatsNewPrimaryAction::kNewTab
             baseViewController:nil];

  EXPECT_OCMOCK_VERIFY(mock_whats_new_handler);
  EXPECT_EQ(1, fake_url_loader->load_new_tab_call_count);
  EXPECT_EQ(GURL(kChromeUINewTabURL),
            fake_url_loader->last_params.web_params.url);
  EXPECT_FALSE(mediator_.urlLoadingAgent);
}

}  // namespace
