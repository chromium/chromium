// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/ui/cocoa/share_menu_controller.h"

#import "base/path_service.h"
#include "base/strings/sys_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#import "chrome/browser/ui/cocoa/test/cocoa_test_helper.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/test/browser_test.h"
#include "net/base/apple/url_conversions.h"
#include "testing/gtest_mac.h"
#include "ui/base/l10n/l10n_util_mac.h"
#include "ui/base/page_transition_types.h"
#include "ui/events/test/cocoa_test_event_utils.h"

// Mock sharing service for sensing shared items.
@interface MockSharingService : NSSharingService
@property(nonatomic, strong) id sharedItem;
@end

@implementation MockSharingService

// The real one is backed by SHKSharingService parameters which
// don't appear to be present when inheriting from vanilla
// |NSSharingService|.
@synthesize subject;
@synthesize sharedItem = _sharedItem;

- (NSString*)menuItemTitle {
  return @"Test";
}

- (void)performWithItems:(NSArray*)items {
  self.sharedItem = items.firstObject;
}

@end

namespace {
MockSharingService* MakeMockSharingService() {
  return [[MockSharingService alloc]
       initWithTitle:@"Mock service"
               image:[NSImage imageNamed:NSImageNameAddTemplate]
      alternateImage:nil
             handler:^{
             }];
}
}  // namespace

@interface ShareMenuController (ExposedForTesting)
- (NSMenuItem*)menuItemForService:(NSSharingService*)service;
@end

class ShareMenuControllerTest : public InProcessBrowserTest {
 public:
  ShareMenuControllerTest() = default;

  void SetUpOnMainThread() override {
    base::FilePath test_data_dir;
    base::PathService::Get(chrome::DIR_TEST_DATA, &test_data_dir);
    embedded_test_server()->ServeFilesFromDirectory(test_data_dir);
    ASSERT_TRUE(embedded_test_server()->Start());

    url_ = embedded_test_server()->GetURL("/title2.html");
    ASSERT_TRUE(AddTabAtIndex(0, url_, ui::PAGE_TRANSITION_TYPED));
    controller_ = [[ShareMenuController alloc] init];
  }

 protected:
  // Create a menu item for `service` and trigger it using the target/action of
  // real menu items created by `controller_`.
  void PerformShare(NSSharingService* service) {
    NSMenuItem* menu_item = [controller_ menuItemForService:service];
    [NSApp sendAction:menu_item.action to:menu_item.target from:menu_item];
  }

  // Create the static "Email Link" menu item without invoking ShareKit.
  NSMenuItem* CreateEmailMenuItem() {
    NSMenu* menu = [[NSMenu alloc] initWithTitle:@"Share"];
    NSEvent* event = cocoa_test_event_utils::KeyEventWithKeyCode(
        'i', 'i', NSEventTypeKeyDown,
        NSEventModifierFlagCommand | NSEventModifierFlagShift);
    id ignored_target;
    SEL ignored_action;
    [controller_ menuHasKeyEquivalent:menu
                             forEvent:event
                               target:&ignored_target
                               action:&ignored_action];
    EXPECT_EQ(menu.numberOfItems, 1);
    return [menu itemAtIndex:0];
  }

  GURL url_;
  ShareMenuController* __strong controller_;
};

// TODO(crbug.com/439676515): Renable this test once the flakiness is addressed.
IN_PROC_BROWSER_TEST_F(ShareMenuControllerTest, DISABLED_PopulatesMenu) {
  NSMenu* menu = [[NSMenu alloc] initWithTitle:@"Share"];
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
  // See the comment in -[ShareMenuController menuNeedsUpdate:] for more info on
  // this usage of deprecated API.
  NSArray* sharing_services_for_url = [NSSharingService
      sharingServicesForItems:@[ [NSURL URLWithString:@"http://example.com"] ]];
#pragma clang diagnostic pop
  EXPECT_GT(sharing_services_for_url.count, 0U);

  [controller_ menuNeedsUpdate:menu];

  // -1 for reading list, +1 for "More..." if it's showing.
  // This cancels out, so only decrement if the "More..." item
  // isn't showing.
  NSInteger expected_count = sharing_services_for_url.count;
  EXPECT_EQ(menu.numberOfItems, expected_count);

  NSSharingService* reading_list_service = [NSSharingService
      sharingServiceNamed:NSSharingServiceNameAddToSafariReadingList];
  NSSharingService* email_service =
      [NSSharingService sharingServiceNamed:NSSharingServiceNameComposeEmail];

  // The email menu item doesn't use the share system.
  NSUInteger i = 1;
  // Ensure there's a menu item for each service besides reading list.
  for (NSSharingService* service in sharing_services_for_url) {
    if ([service isEqual:reading_list_service]) {
      continue;
    }
    if ([service isEqual:email_service]) {
      continue;
    }
    NSMenuItem* menu_item = [menu itemAtIndex:i];
    EXPECT_NSEQ(menu_item.representedObject, service);
    EXPECT_EQ(menu_item.target, static_cast<id>(controller_));
    ++i;
  }

  // Ensure the menu is cleared between updates.
  [controller_ menuNeedsUpdate:menu];
  EXPECT_EQ(menu.numberOfItems, expected_count);
}

IN_PROC_BROWSER_TEST_F(ShareMenuControllerTest, AddsMoreButton) {
  NSMenu* menu = [[NSMenu alloc] initWithTitle:@"Share"];
  [controller_ menuNeedsUpdate:menu];

  NSInteger number_of_items = menu.numberOfItems;
  EXPECT_GT(number_of_items, 0);
  NSMenuItem* last_item = [menu itemAtIndex:number_of_items - 1];
  EXPECT_NSEQ(last_item.title, l10n_util::GetNSString(IDS_SHARING_MORE_MAC));
}

IN_PROC_BROWSER_TEST_F(ShareMenuControllerTest, ActionPerformsShare) {
  MockSharingService* service = MakeMockSharingService();
  EXPECT_FALSE(service.sharedItem);

  PerformShare(service);

  EXPECT_NSEQ(service.sharedItem, net::NSURLWithGURL(url_));
  // Title of chrome/test/data/title2.html
  EXPECT_NSEQ(service.subject, @"Title Of Awesomeness");
  EXPECT_EQ(service.delegate,
            static_cast<id<NSSharingServiceDelegate>>(controller_));
}

IN_PROC_BROWSER_TEST_F(ShareMenuControllerTest, SharingDelegate) {
  NSURL* url = [NSURL URLWithString:@"http://google.com"];
  NSSharingService* service = [[NSSharingService alloc]
       initWithTitle:@"Mock service"
               image:[NSImage imageNamed:NSImageNameAddTemplate]
      alternateImage:nil
             handler:^{
               // Verify inside the block since everything is cleared after the
               // share.

               // Extra service since the service param on the delegate
               // methods is nonnull and circular references could get hairy.
               MockSharingService* mockService = MakeMockSharingService();

               NSWindow* browser_window = browser()
                                              ->GetWindow()
                                              ->GetNativeWindow()
                                              .GetNativeNSWindow();
               EXPECT_NSNE([controller_ sharingService:mockService
                               sourceFrameOnScreenForShareItem:url],
                           NSZeroRect);
               NSSharingContentScope scope = NSSharingContentScopeItem;
               EXPECT_NSEQ([controller_ sharingService:mockService
                               sourceWindowForShareItems:@[ url ]
                                     sharingContentScope:&scope],
                           browser_window);
               EXPECT_EQ(scope, NSSharingContentScopeFull);
               NSRect contentRect;
               EXPECT_TRUE([controller_ sharingService:mockService
                           transitionImageForShareItem:url
                                           contentRect:&contentRect]);
             }];

  PerformShare(service);
}

IN_PROC_BROWSER_TEST_F(ShareMenuControllerTest, Histograms) {
  base::HistogramTester tester;
  const std::string histogram_name = "Mac.FileMenuNativeShare";

  tester.ExpectTotalCount(histogram_name, 0);

  MockSharingService* service = MakeMockSharingService();

  [controller_ sharingService:service didShareItems:@[]];
  tester.ExpectBucketCount(histogram_name, true, 1);
  tester.ExpectTotalCount(histogram_name, 1);

  [controller_ sharingService:service didShareItems:@[]];
  tester.ExpectBucketCount(histogram_name, true, 2);
  tester.ExpectTotalCount(histogram_name, 2);

  [controller_ sharingService:service
          didFailToShareItems:@[]
                        error:[NSError errorWithDomain:@""
                                                  code:0
                                              userInfo:nil]];
  tester.ExpectTotalCount(histogram_name, 3);
  tester.ExpectBucketCount(histogram_name, false, 1);
}

IN_PROC_BROWSER_TEST_F(ShareMenuControllerTest, MenuHasKeyEquivalent) {
  // If this method isn't implemented, |menuNeedsUpdate:| is called any time
  // *any* hotkey is used
  ASSERT_TRUE([controller_ respondsToSelector:@selector
                           (menuHasKeyEquivalent:forEvent:target:action:)]);

  // Ensure that calling |menuHasKeyEquivalent:...| the first time populates the
  // menu. It should only populate the static "Email Link" item to avoid
  // blocking on sharing service lookup.
  NSMenu* menu = [[NSMenu alloc] initWithTitle:@"Share"];
  EXPECT_EQ(menu.numberOfItems, 0);
  NSEvent* event = cocoa_test_event_utils::KeyEventWithKeyCode(
      'i', 'i', NSEventTypeKeyDown,
      NSEventModifierFlagCommand | NSEventModifierFlagShift);
  id ignored_target;
  SEL ignored_action;
  EXPECT_FALSE([controller_ menuHasKeyEquivalent:menu
                                        forEvent:event
                                          target:&ignored_target
                                          action:&ignored_action]);
  EXPECT_EQ([menu numberOfItems], 1);
  EXPECT_EQ([[menu itemAtIndex:0] action], @selector(emailLink:));

  NSMenuItem* item = [menu itemAtIndex:0];
  // |menuHasKeyEquivalent:....| shouldn't populate the menu after the first
  // time.
  [controller_ menuHasKeyEquivalent:menu
                           forEvent:event
                             target:&ignored_target
                             action:&ignored_action];
  EXPECT_EQ(item, [menu itemAtIndex:0]);  // Pointer equality intended.
}

IN_PROC_BROWSER_TEST_F(ShareMenuControllerTest,
                       ActionsNoOpWhenActiveWindowClosesToNonShareableWindow) {
  // Navigate Window 1 to a non-shareable page (NTP).
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(),
                                           GURL(chrome::kChromeUINewTabURL)));

  NSMenuItem* email_item = CreateEmailMenuItem();
  MockSharingService* service = MakeMockSharingService();
  NSMenuItem* share_item = [controller_ menuItemForService:service];
  ASSERT_FALSE([controller_ validateMenuItem:email_item]);
  ASSERT_FALSE([controller_ validateMenuItem:share_item]);

  // Open Window 2 on a shareable URL so menu validation enables share items.
  BrowserWindowInterface* second_browser = CreateBrowser(GetProfile());
  ASSERT_TRUE(second_browser);
  ASSERT_TRUE(ui_test_utils::NavigateToURL(second_browser, url_));
  ASSERT_TRUE([controller_ validateMenuItem:email_item]);
  ASSERT_TRUE([controller_ validateMenuItem:share_item]);

  // Close Window 2 while the menu items are already enabled. Focus falls back
  // to Window 1 (NTP), where `CanShare()` is now false.
  CloseBrowserSynchronously(second_browser);
  ASSERT_FALSE([controller_ validateMenuItem:email_item]);
  ASSERT_FALSE([controller_ validateMenuItem:share_item]);

  // Invoking the stale menu items must safely no-op rather than crashing.
  [NSApp sendAction:email_item.action to:email_item.target from:email_item];
  [NSApp sendAction:share_item.action to:share_item.target from:share_item];
  EXPECT_FALSE(service.sharedItem);
}

IN_PROC_BROWSER_TEST_F(ShareMenuControllerTest,
                       ActionsNoOpWhenAllBrowsersClosed) {
  NSMenuItem* email_item = CreateEmailMenuItem();
  MockSharingService* service = MakeMockSharingService();
  NSMenuItem* share_item = [controller_ menuItemForService:service];
  ASSERT_TRUE([controller_ validateMenuItem:email_item]);
  ASSERT_TRUE([controller_ validateMenuItem:share_item]);

  CloseBrowserSynchronously(browser());
  ASSERT_FALSE([controller_ validateMenuItem:email_item]);
  ASSERT_FALSE([controller_ validateMenuItem:share_item]);

  [NSApp sendAction:email_item.action to:email_item.target from:email_item];
  [NSApp sendAction:share_item.action to:share_item.target from:share_item];
  EXPECT_FALSE(service.sharedItem);
}
