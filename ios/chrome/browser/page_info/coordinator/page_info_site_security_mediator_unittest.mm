// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/page_info/coordinator/page_info_site_security_mediator.h"

#import <vector>

#import "base/apple/foundation_util.h"
#import "base/memory/raw_ptr.h"
#import "base/strings/sys_string_conversions.h"
#import "components/strings/grit/components_branded_strings.h"
#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/page_info/ui/page_info_navigation_item_title_view.h"
#import "ios/chrome/browser/page_info/ui/page_info_site_security_description.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"
#import "ui/base/l10n/l10n_util.h"
#import "url/gurl.h"

class PageInfoSiteSecurityMediatorTest : public PlatformTest {
 protected:
  PageInfoSiteSecurityMediatorTest() = default;

  void SetUp() override {
    PlatformTest::SetUp();
    fake_web_state_ = std::make_unique<web::FakeWebState>();
    auto fake_navigation_manager =
        std::make_unique<web::FakeNavigationManager>();
    fake_navigation_manager_ = fake_navigation_manager.get();
    fake_web_state_->SetNavigationManager(std::move(fake_navigation_manager));
  }

  // Commits a navigation item for `url`, which is also the visible item.
  void SetCommittedURL(const GURL& url) {
    auto item = web::NavigationItem::Create();
    item->SetVirtualURL(url);
    fake_navigation_manager_->SetLastCommittedItem(item.get());
    fake_navigation_manager_->SetVisibleItem(item.get());
    items_.push_back(std::move(item));
  }

  // Adds a pending navigation item for `url`, which becomes the visible item
  // without being committed.
  void SetPendingURL(const GURL& url) {
    auto item = web::NavigationItem::Create();
    item->SetVirtualURL(url);
    fake_navigation_manager_->SetVisibleItem(item.get());
    items_.push_back(std::move(item));
  }

  web::FakeWebState* web_state() { return fake_web_state_.get(); }

 private:
  std::unique_ptr<web::FakeWebState> fake_web_state_;
  raw_ptr<web::FakeNavigationManager> fake_navigation_manager_;
  std::vector<std::unique_ptr<web::NavigationItem>> items_;
};

// Tests configuration for an internal Chrome page.
TEST_F(PageInfoSiteSecurityMediatorTest, TestChromePageConfiguration) {
  SetCommittedURL(GURL("chrome://version"));

  PageInfoSiteSecurityDescription* config =
      [PageInfoSiteSecurityMediator configurationForWebState:web_state()];

  EXPECT_TRUE(config.isEmpty);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_PAGE_INFO_CHROME_PAGE_LABEL),
              config.siteURL);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_IOS_PAGE_INFO_CHROME_PAGE_LABEL),
              config.siteDomain);
  EXPECT_NSEQ(l10n_util::GetNSString(IDS_PAGE_INFO_INTERNAL_PAGE),
              config.message);
}

// Tests configuration for a standard web page.
TEST_F(PageInfoSiteSecurityMediatorTest, TestWebPageConfiguration) {
  SetCommittedURL(GURL("https://example.com/path"));

  PageInfoSiteSecurityDescription* config =
      [PageInfoSiteSecurityMediator configurationForWebState:web_state()];

  EXPECT_FALSE(config.isEmpty);
  EXPECT_NSEQ(@"example.com", config.siteURL);
  EXPECT_NSEQ(@"example.com", config.siteDomain);
}

// Tests configuration for an Internationalized Domain Name (IDN) web page.
TEST_F(PageInfoSiteSecurityMediatorTest, TestIDNWebPageConfiguration) {
  SetCommittedURL(GURL("https://xn--e1afmkfd.xn--p1ai/"));

  PageInfoSiteSecurityDescription* config =
      [PageInfoSiteSecurityMediator configurationForWebState:web_state()];

  EXPECT_FALSE(config.isEmpty);
  EXPECT_NSEQ(@"пример.рф", config.siteURL);
  EXPECT_NSEQ(@"пример.рф", config.siteDomain);
}

// Tests that `siteDomain` omits "www." while `siteURL` preserves the full host.
TEST_F(PageInfoSiteSecurityMediatorTest, TestSiteDomainOmitsTrivialSubdomains) {
  SetCommittedURL(GURL("https://www.example.com/path"));
  PageInfoSiteSecurityDescription* config =
      [PageInfoSiteSecurityMediator configurationForWebState:web_state()];
  EXPECT_NSEQ(@"www.example.com", config.siteURL);
  EXPECT_NSEQ(@"example.com", config.siteDomain);

  SetCommittedURL(GURL("https://m.example.com/path"));
  config = [PageInfoSiteSecurityMediator configurationForWebState:web_state()];
  EXPECT_NSEQ(@"m.example.com", config.siteURL);
  EXPECT_NSEQ(@"m.example.com", config.siteDomain);
}

// Tests that the configuration describes the committed page, not a pending
// navigation.
TEST_F(PageInfoSiteSecurityMediatorTest, TestPendingNavigationIsIgnored) {
  SetCommittedURL(GURL("https://example.com/path"));
  SetPendingURL(GURL("https://other.test/path"));

  PageInfoSiteSecurityDescription* config =
      [PageInfoSiteSecurityMediator configurationForWebState:web_state()];
  EXPECT_NSEQ(@"example.com", config.siteURL);
}

// Tests that no configuration is returned before the first commit.
TEST_F(PageInfoSiteSecurityMediatorTest, TestReturnsNilWithoutCommittedItem) {
  SetPendingURL(GURL("https://example.com/path"));

  EXPECT_NSEQ(
      nil, [PageInfoSiteSecurityMediator configurationForWebState:web_state()]);
}

// Tests navigation item title view with both title and URL labels.
TEST_F(PageInfoSiteSecurityMediatorTest,
       TestNavigationItemTitleViewWithTitleAndURL) {
  NSString* title = l10n_util::GetNSString(IDS_IOS_PAGE_INFO_SITE_INFORMATION);
  NSString* siteURL =
      @"accounts.google.com.secure-signin-verification-portal.example.com";

  UIView* titleView = CreatePageInfoNavigationItemTitleView(title, siteURL);
  EXPECT_NE(nil, titleView);
  EXPECT_TRUE([titleView isKindOfClass:[UIStackView class]]);

  UIStackView* stackView = static_cast<UIStackView*>(titleView);
  EXPECT_EQ(2u, stackView.arrangedSubviews.count);

  UILabel* promptLabel = static_cast<UILabel*>(stackView.arrangedSubviews[0]);
  UILabel* titleLabel = static_cast<UILabel*>(stackView.arrangedSubviews[1]);

  EXPECT_NSEQ(siteURL, promptLabel.text);
  EXPECT_EQ(NSLineBreakByTruncatingHead, promptLabel.lineBreakMode);
  EXPECT_FALSE(promptLabel.adjustsFontSizeToFitWidth);

  EXPECT_NSEQ(title, titleLabel.text);
  EXPECT_EQ(NSLineBreakByTruncatingTail, titleLabel.lineBreakMode);
  EXPECT_TRUE(titleLabel.adjustsFontSizeToFitWidth);
  EXPECT_FLOAT_EQ(0.8f, titleLabel.minimumScaleFactor);
}

// Tests navigation item title view when title is empty.
TEST_F(PageInfoSiteSecurityMediatorTest,
       TestNavigationItemTitleViewWithEmptyTitle) {
  NSString* siteURL = @"example.com";

  UIView* titleView = CreatePageInfoNavigationItemTitleView(@"", siteURL);
  EXPECT_NE(nil, titleView);
  EXPECT_TRUE([titleView isKindOfClass:[UILabel class]]);

  UILabel* promptLabel = static_cast<UILabel*>(titleView);
  EXPECT_NSEQ(siteURL, promptLabel.text);
  EXPECT_EQ(NSLineBreakByTruncatingHead, promptLabel.lineBreakMode);
  EXPECT_FALSE(promptLabel.adjustsFontSizeToFitWidth);
}

// Tests navigation item title view when URL is empty.
TEST_F(PageInfoSiteSecurityMediatorTest,
       TestNavigationItemTitleViewWithEmptyURL) {
  NSString* title = l10n_util::GetNSString(IDS_IOS_PAGE_INFO_SITE_INFORMATION);

  UIView* titleView = CreatePageInfoNavigationItemTitleView(title, @"");
  EXPECT_NE(nil, titleView);
  EXPECT_TRUE([titleView isKindOfClass:[UILabel class]]);

  UILabel* titleLabel = static_cast<UILabel*>(titleView);
  EXPECT_NSEQ(title, titleLabel.text);
  EXPECT_EQ(NSLineBreakByTruncatingTail, titleLabel.lineBreakMode);
  EXPECT_TRUE(titleLabel.adjustsFontSizeToFitWidth);
}

// Tests navigation item title view when both title and URL are empty.
TEST_F(PageInfoSiteSecurityMediatorTest,
       TestNavigationItemTitleViewWithEmptyTitleAndURL) {
  UIView* titleView = CreatePageInfoNavigationItemTitleView(@"", @"");
  EXPECT_EQ(nil, titleView);
}

// Tests that the navigation item title view enforces LTR writing direction on
// the URL prompt label so hosts starting with RTL characters are not reordered.
TEST_F(PageInfoSiteSecurityMediatorTest,
       TestNavigationItemTitleViewEnforcesLTRWritingDirection) {
  NSString* title = l10n_util::GetNSString(IDS_IOS_PAGE_INFO_SITE_INFORMATION);
  NSString* site_url = @"ب.google.com.ب.sv.uy";

  UIView* title_view = CreatePageInfoNavigationItemTitleView(title, site_url);
  UIStackView* stack_view = base::apple::ObjCCast<UIStackView>(title_view);
  ASSERT_TRUE(stack_view);
  ASSERT_EQ(2u, stack_view.arrangedSubviews.count);

  UILabel* prompt_label =
      base::apple::ObjCCastStrict<UILabel>(stack_view.arrangedSubviews[0]);
  EXPECT_NSEQ(site_url, prompt_label.text);
  ASSERT_EQ(site_url.length, prompt_label.attributedText.length);

  NSParagraphStyle* paragraph_style =
      [prompt_label.attributedText attribute:NSParagraphStyleAttributeName
                                     atIndex:0
                              effectiveRange:nil];
  ASSERT_NE(nil, paragraph_style);
  EXPECT_EQ(NSWritingDirectionLeftToRight,
            paragraph_style.baseWritingDirection);
  EXPECT_EQ(NSLineBreakByTruncatingHead, paragraph_style.lineBreakMode);
  EXPECT_EQ(NSTextAlignmentCenter, paragraph_style.alignment);
}

// Tests that the navigation item title view preserves natural writing direction
// when the prompt is a localized non-URL label (such as on chrome:// pages).
TEST_F(PageInfoSiteSecurityMediatorTest,
       TestNavigationItemTitleViewUsesNaturalDirectionForNonURL) {
  NSString* title = l10n_util::GetNSString(IDS_IOS_PAGE_INFO_SITE_INFORMATION);
  NSString* label = l10n_util::GetNSString(IDS_IOS_PAGE_INFO_CHROME_PAGE_LABEL);

  UIView* title_view = CreatePageInfoNavigationItemTitleView(
      title, label, NSWritingDirectionNatural);
  UIStackView* stack_view = base::apple::ObjCCast<UIStackView>(title_view);
  ASSERT_TRUE(stack_view);
  ASSERT_EQ(2u, stack_view.arrangedSubviews.count);

  UILabel* prompt_label =
      base::apple::ObjCCastStrict<UILabel>(stack_view.arrangedSubviews[0]);
  EXPECT_NSEQ(label, prompt_label.text);
  ASSERT_EQ(label.length, prompt_label.attributedText.length);

  NSParagraphStyle* paragraph_style =
      [prompt_label.attributedText attribute:NSParagraphStyleAttributeName
                                     atIndex:0
                              effectiveRange:nil];
  ASSERT_NE(nil, paragraph_style);
  EXPECT_EQ(NSWritingDirectionNatural, paragraph_style.baseWritingDirection);
}
