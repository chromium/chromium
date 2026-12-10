// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/browser_content/ui_bundled/browser_content_mediator.h"

#import "base/memory/raw_ptr.h"
#import "base/test/ios/wait_util.h"
#import "ios/chrome/browser/browser_content/ui_bundled/browser_content_consumer.h"
#import "ios/chrome/browser/overlays/model/public/overlay_presenter.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request.h"
#import "ios/chrome/browser/overlays/model/public/overlay_request_queue.h"
#import "ios/chrome/browser/overlays/model/public/web_content_area/http_auth_overlay.h"
#import "ios/chrome/browser/overlays/model/test/fake_overlay_presentation_context.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_opener.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

using base::test::ios::kWaitForUIElementTimeout;
using base::test::ios::WaitUntilConditionOrTimeout;

// BrowserContentConsumer for use in tests.
@interface FakeBrowserContentConsumer : NSObject <BrowserContentConsumer>
@property(nonatomic, strong) UIView* contentView;
@property(nonatomic, strong) UIViewController* contentViewController;
@property(nonatomic, strong)
    UIViewController* webContentsOverlayContainerViewController;
@property(nonatomic, assign, getter=isContentBlocked) BOOL contentBlocked;
@end

@implementation FakeBrowserContentConsumer
@end

// Test fixture for BrowserContentMediator.
class BrowserContentMediatorTest : public PlatformTest {
 public:
  BrowserContentMediatorTest() {
    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    overlay_presenter_ = OverlayPresenter::FromBrowser(
        browser_.get(), OverlayModality::kWebContentArea);
    mediator_ = [[BrowserContentMediator alloc]
                  initWithWebStateList:browser_->GetWebStateList()
        webContentAreaOverlayPresenter:overlay_presenter_];
    consumer_ = [[FakeBrowserContentConsumer alloc] init];
    mediator_.consumer = consumer_;
    overlay_presenter_->SetPresentationContext(&presentation_context_);
  }
  ~BrowserContentMediatorTest() override {
    overlay_presenter_->SetPresentationContext(nullptr);
    [mediator_ disconnect];
  }

 protected:
  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  FakeOverlayPresentationContext presentation_context_;
  raw_ptr<OverlayPresenter> overlay_presenter_ = nullptr;
  BrowserContentMediator* mediator_ = nil;
  FakeBrowserContentConsumer* consumer_ = nil;
};

// Tests that the content area is blocked when an HTTP authentication dialog's
// origin does not match the last committed URL, and unblocked when dismissed.
TEST_F(BrowserContentMediatorTest, BlockContentForHTTPAuthDialog) {
  ASSERT_FALSE(consumer_.contentBlocked);

  auto passed_web_state = std::make_unique<web::FakeWebState>();
  web::FakeWebState* web_state = passed_web_state.get();
  browser_->GetWebStateList()->InsertWebState(
      std::move(passed_web_state),
      WebStateList::InsertionParams::Automatic().Activate());
  OverlayRequestQueue* queue = OverlayRequestQueue::FromWebState(
      web_state, OverlayModality::kWebContentArea);

  const struct {
    const char* committed_url;
    const char* auth_url;
    bool expect_blocked;
  } kTestCases[] = {
      {"https://example.test/page", "https://example.test:443/", false},
      {"http://www.committed.test", "http://www.http_auth.test", true},
      {"https://example.test/page", "http://example.test/", true},
      {"https://example.test/page", "https://example.test:8443/", true},
      {"", "", true},
      {"about:blank", "about:blank", true},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(testing::Message() << "committed=" << test_case.committed_url
                                    << " auth=" << test_case.auth_url);
    web_state->SetCurrentURL(GURL(test_case.committed_url));
    queue->AddRequest(
        OverlayRequest::CreateWithConfig<HTTPAuthOverlayRequestConfig>(
            GURL(test_case.auth_url), /*message=*/"", /*default_username=*/""));
    ASSERT_TRUE(overlay_presenter_->IsShowingOverlayUI());
    EXPECT_EQ(test_case.expect_blocked, consumer_.contentBlocked);

    queue->CancelAllRequests();
    EXPECT_FALSE(consumer_.contentBlocked);
  }
}
