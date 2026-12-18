// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/toolbar/coordinator/content_background_color_mediator.h"

#import <memory>

#import "ios/chrome/browser/ntp/model/new_tab_page_tab_helper.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/browser/shared/model/web_state_list/test/fake_web_state_list_delegate.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/toolbar/ui/content_background_color_consumer.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace {

constexpr char kExampleURL[] = "https://example.com";

UIColor* RedColor() {
  return [UIColor colorWithRed:1 green:0 blue:0 alpha:1];
}

UIColor* GreenColor() {
  return [UIColor colorWithRed:0 green:1 blue:0 alpha:1];
}

UIColor* BlueColor() {
  return [UIColor colorWithRed:0 green:0 blue:1 alpha:1];
}

UIColor* CyanColor() {
  return [UIColor colorWithRed:0 green:1 blue:1 alpha:1];
}

UIColor* MagentaColor() {
  return [UIColor colorWithRed:1 green:0 blue:1 alpha:1];
}

}  // namespace

// Consumer recording the colors it receives.
@interface FakeContentBackgroundColorConsumer
    : NSObject <ContentBackgroundColorConsumer>
// The colors received, in order.
@property(nonatomic, readonly) NSMutableArray<UIColor*>* colors;
@end

@implementation FakeContentBackgroundColorConsumer

- (instancetype)init {
  self = [super init];
  if (self) {
    _colors = [NSMutableArray array];
  }
  return self;
}

- (void)setContentBackgroundColor:(UIColor*)color {
  ASSERT_TRUE(color);
  [self.colors addObject:color];
}

@end

// Fixture for testing `ContentBackgroundColorMediator`.
class ContentBackgroundColorMediatorTest : public PlatformTest {
 protected:
  ContentBackgroundColorMediatorTest()
      : web_state_list_(&web_state_list_delegate_) {
    consumer_ = [[FakeContentBackgroundColorConsumer alloc] init];
    mediator_ = [[ContentBackgroundColorMediator alloc]
        initWithWebStateList:&web_state_list_];
    mediator_.consumer = consumer_;
  }

  ~ContentBackgroundColorMediatorTest() override { [mediator_ disconnect]; }

  // Inserts and activates a web page with the under-page background `color`,
  // and returns it.
  web::FakeWebState* InsertWebPage(UIColor* color) {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetVisibleURL(GURL(kExampleURL));
    web_state->SetUnderPageBackgroundColor(color);
    return Insert(std::move(web_state));
  }

  // Inserts and activates an NTP, and returns it.
  web::FakeWebState* InsertNTP() {
    auto web_state = std::make_unique<web::FakeWebState>();
    web_state->SetVisibleURL(GURL(kChromeUINewTabURL));
    return Insert(std::move(web_state));
  }

  // Attaches a navigation manager and `NewTabPageTabHelper` (after the caller
  // sets the visible URL so `IsActive()` initializes accurately), then inserts
  // and activates `web_state` and returns it.
  web::FakeWebState* Insert(std::unique_ptr<web::FakeWebState> web_state) {
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    NewTabPageTabHelper::CreateForWebState(web_state.get());
    web::FakeWebState* result = web_state.get();
    web_state_list_.InsertWebState(
        std::move(web_state),
        WebStateList::InsertionParams::Automatic().Activate());
    return result;
  }

  // Simulates starting and finishing a navigation on `web_state` with separate
  // visible and navigation-context URLs.
  void Navigate(web::FakeWebState* web_state,
                const GURL& visible_url,
                const GURL& context_url) {
    web_state->SetVisibleURL(visible_url);
    web::FakeNavigationContext context;
    context.SetUrl(context_url);
    web_state->OnNavigationStarted(&context);
    web_state->OnNavigationFinished(&context);
  }

  FakeWebStateListDelegate web_state_list_delegate_;
  WebStateList web_state_list_;
  FakeContentBackgroundColorConsumer* consumer_;
  ContentBackgroundColorMediator* mediator_;
};

// Tests that the consumer gets the web page's under-page background color and
// its updates (deduplication is left to the consumer).
TEST_F(ContentBackgroundColorMediatorTest, PushesWebPageColor) {
  web::FakeWebState* web_state = InsertWebPage(RedColor());
  mediator_.active = YES;
  ASSERT_NSEQ(@[ RedColor() ], consumer_.colors);

  web_state->SetUnderPageBackgroundColor(BlueColor());
  EXPECT_NSEQ((@[ RedColor(), BlueColor() ]), consumer_.colors);
}

// Tests that the default background color is used when the page has no color,
// and when there's no WebState.
TEST_F(ContentBackgroundColorMediatorTest,
       FallsBackToDefaultColorWithoutPageColor) {
  UIColor* default_color = [UIColor colorNamed:kBackgroundColor];
  mediator_.active = YES;
  ASSERT_NSEQ(@[ default_color ], consumer_.colors);

  mediator_.active = NO;
  InsertWebPage(nil);
  mediator_.active = YES;
  EXPECT_NSEQ((@[ default_color, default_color ]), consumer_.colors);
}

// Tests that the consumer gets the NTP's background color while the NTP shows,
// and its changes, whatever the background (default, palette, image) it comes
// from.
TEST_F(ContentBackgroundColorMediatorTest, PushesNTPColorWhileVisible) {
  UIColor* default_color = [UIColor colorNamed:kBackgroundColor];
  mediator_.NTPBackgroundColor = CyanColor();
  InsertNTP();
  mediator_.active = YES;
  ASSERT_NSEQ(@[ CyanColor() ], consumer_.colors);

  // E.g. the user picks a palette or a background image.
  mediator_.NTPBackgroundColor = MagentaColor();
  EXPECT_NSEQ((@[ CyanColor(), MagentaColor() ]), consumer_.colors);

  // Without a known NTP color, the default background color shows.
  mediator_.NTPBackgroundColor = nil;
  EXPECT_NSEQ((@[ CyanColor(), MagentaColor(), default_color ]),
              consumer_.colors);
}

// Tests that navigating from the NTP to a web page updates the color.
TEST_F(ContentBackgroundColorMediatorTest, UpdatesColorOnNavigationFromNTP) {
  mediator_.NTPBackgroundColor = CyanColor();
  web::FakeWebState* web_state = InsertNTP();
  mediator_.active = YES;
  ASSERT_NSEQ(@[ CyanColor() ], consumer_.colors);

  web_state->SetUnderPageBackgroundColor(RedColor());
  Navigate(web_state, GURL(kExampleURL), GURL(kExampleURL));
  EXPECT_NSEQ((@[ CyanColor(), CyanColor(), RedColor(), RedColor() ]),
              consumer_.colors);
}

// Tests that navigating back from a web page to the NTP shows the NTP's color,
// which only applies once the NTP's page loads, when the NTP tab helper marks
// the NTP visible.
TEST_F(ContentBackgroundColorMediatorTest,
       AppliesNTPColorAfterBackNavigationLoads) {
  mediator_.NTPBackgroundColor = CyanColor();
  web::FakeWebState* web_state = InsertWebPage(RedColor());
  mediator_.active = YES;
  ASSERT_NSEQ(@[ RedColor() ], consumer_.colors);

  Navigate(web_state, GURL(kChromeUINewTabURL), GURL(kChromeUIAboutNewTabURL));
  // The NTP isn't visible until its page loads.
  EXPECT_NSEQ((@[ RedColor(), RedColor(), RedColor() ]), consumer_.colors);

  web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  EXPECT_NSEQ((@[ RedColor(), RedColor(), RedColor(), CyanColor() ]),
              consumer_.colors);
}

// Tests that switching the active WebState updates the color.
TEST_F(ContentBackgroundColorMediatorTest, UpdatesColorOnActiveWebStateSwitch) {
  mediator_.NTPBackgroundColor = CyanColor();
  InsertWebPage(RedColor());
  InsertNTP();
  mediator_.active = YES;
  ASSERT_NSEQ(@[ CyanColor() ], consumer_.colors);

  web_state_list_.ActivateWebStateAt(0);
  EXPECT_NSEQ((@[ CyanColor(), RedColor() ]), consumer_.colors);
}

// Tests that an inactive mediator doesn't update the consumer, and pushes the
// current color when it becomes active again.
TEST_F(ContentBackgroundColorMediatorTest, InactiveDoesNothing) {
  web::FakeWebState* web_state = InsertWebPage(RedColor());
  EXPECT_EQ(0u, consumer_.colors.count);

  mediator_.active = YES;
  mediator_.active = NO;
  web_state->SetUnderPageBackgroundColor(BlueColor());
  InsertWebPage(GreenColor());
  mediator_.NTPBackgroundColor = CyanColor();
  EXPECT_NSEQ(@[ RedColor() ], consumer_.colors);

  mediator_.active = YES;
  EXPECT_NSEQ((@[ RedColor(), GreenColor() ]), consumer_.colors);
}

// Tests that attaching or replacing the consumer while active immediately
// pushes the current color.
TEST_F(ContentBackgroundColorMediatorTest, SetConsumerWhileActivePushesColor) {
  InsertWebPage(RedColor());
  mediator_.consumer = nil;
  mediator_.active = YES;
  ASSERT_EQ(0u, consumer_.colors.count);

  mediator_.consumer = consumer_;
  EXPECT_NSEQ(@[ RedColor() ], consumer_.colors);

  FakeContentBackgroundColorConsumer* second_consumer =
      [[FakeContentBackgroundColorConsumer alloc] init];
  mediator_.consumer = second_consumer;
  EXPECT_NSEQ(@[ RedColor() ], second_consumer.colors);
}
