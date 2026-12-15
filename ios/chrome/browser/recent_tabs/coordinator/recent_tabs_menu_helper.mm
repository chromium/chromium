// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/recent_tabs/coordinator/recent_tabs_menu_helper.h"

#import <string>

#import "base/ios/ios_util.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/histogram_macros.h"
#import "ios/chrome/browser/menu/public/menu_histograms.h"
#import "ios/chrome/browser/menu/ui_bundled/browser_action_factory.h"
#import "ios/chrome/browser/menu/ui_bundled/tab_context_menu_delegate.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/recent_tabs/model/recently_closed_reopen_util.h"
#import "ios/chrome/browser/recent_tabs/ui/recent_tabs_menu_provider.h"
#import "ios/chrome/browser/recent_tabs/ui/recent_tabs_presentation_delegate.h"
#import "ios/chrome/browser/shared/coordinator/chrome_coordinator/chrome_coordinator.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/ui/table_view/cells/table_view_url_item.h"
#import "ios/chrome/browser/synced_sessions/model/distant_session.h"
#import "ios/chrome/browser/window_activities/model/window_activity_helpers.h"

@interface RecentTabsContextMenuHelper () <RecentTabsMenuProvider>

@property(nonatomic, assign) Browser* browser;

@property(nonatomic, weak) id<RecentTabsPresentationDelegate>
    recentTabsPresentationDelegate;

@property(nonatomic, weak) id<TabContextMenuDelegate> contextMenuDelegate;

@end

@implementation RecentTabsContextMenuHelper

- (instancetype)initWithBrowser:(Browser*)browser
    recentTabsPresentationDelegate:
        (id<RecentTabsPresentationDelegate>)recentTabsPresentationDelegate
            tabContextMenuDelegate:
                (id<TabContextMenuDelegate>)tabContextMenuDelegate {
  self = [super init];
  if (self) {
    _browser = browser;
    _recentTabsPresentationDelegate = recentTabsPresentationDelegate;
    _contextMenuDelegate = tabContextMenuDelegate;
  }
  return self;
}

#pragma mark - RecentTabsMenuProvider

- (UIContextMenuConfiguration*)
    contextMenuConfigurationForItem:(TableViewURLItem*)item
                           fromView:(UIView*)view
                           itemType:(RecentTabsMenuItemType)itemType {
  __weak __typeof(self) weakSelf = self;

  UIContextMenuActionProvider actionProvider =
      ^(NSArray<UIMenuElement*>* suggestedActions) {
        if (!weakSelf) {
          // Return an empty menu.
          return [UIMenu menuWithTitle:@"" children:@[]];
        }
        return [weakSelf contextMenuForItem:item
                                   fromView:view
                                   itemType:itemType];
      };

  return
      [UIContextMenuConfiguration configurationWithIdentifier:nil
                                              previewProvider:nil
                                               actionProvider:actionProvider];
}

- (UIContextMenuConfiguration*)
    contextMenuConfigurationForHeaderWithSectionIdentifier:
        (NSInteger)sectionIdentifier {
  __weak __typeof(self) weakSelf = self;

  UIContextMenuActionProvider actionProvider =
      ^(NSArray<UIMenuElement*>* suggestedActions) {
        if (!weakSelf) {
          // Return an empty menu.
          return [UIMenu menuWithTitle:@"" children:@[]];
        }

        RecentTabsContextMenuHelper* strongSelf = weakSelf;

        // Record that this context menu was shown to the user.
        RecordMenuShown(kMenuScenarioHistogramRecentTabsHeader);

        ActionFactory* actionFactory = [[ActionFactory alloc]
            initWithScenario:kMenuScenarioHistogramRecentTabsHeader];

        NSMutableArray<UIMenuElement*>* menuElements =
            [[NSMutableArray alloc] init];

        synced_sessions::DistantSession const* session =
            [weakSelf.contextMenuDelegate
                sessionForTableSectionWithIdentifier:sectionIdentifier];

        if (session && !session->tabs.empty()) {
          std::string sessionTag = session->tag;
          [menuElements addObject:[actionFactory actionToOpenAllTabsWithBlock:^{
                          [strongSelf.recentTabsPresentationDelegate
                              openAllTabsFromSession:sessionTag];
                        }]];
        }

        [menuElements
            addObject:[actionFactory actionToHideWithBlock:^{
              [strongSelf.contextMenuDelegate
                  removeSessionAtTableSectionWithIdentifier:sectionIdentifier];
            }]];

        return [UIMenu menuWithTitle:@"" children:menuElements];
      };

  return
      [UIContextMenuConfiguration configurationWithIdentifier:nil
                                              previewProvider:nil
                                               actionProvider:actionProvider];
}

#pragma mark - Private

// Builds the context menu for `item` of `itemType` from `view`.
- (UIMenu*)contextMenuForItem:(TableViewURLItem*)item
                     fromView:(UIView*)view
                     itemType:(RecentTabsMenuItemType)itemType {
  // Record that this context menu was shown to the user.
  RecordMenuShown(kMenuScenarioHistogramRecentTabsEntry);

  Browser* browser = self.browser;
  BrowserActionFactory* actionFactory = [[BrowserActionFactory alloc]
      initWithBrowser:browser
             scenario:kMenuScenarioHistogramRecentTabsEntry];

  NSMutableArray<UIMenuElement*>* menuElements = [[NSMutableArray alloc] init];

  GURL gurl;
  if (item.URL) {
    gurl = item.URL.gurl;
  }

  if (base::ios::IsMultipleScenesSupported()) {
    ProceduralBlock completion = nil;
    ProfileIOS* profile = browser->GetProfile();
    if (itemType == RecentTabsMenuItemType::kRecentlyClosedTab && profile &&
        !profile->IsOffTheRecord()) {
      base::WeakPtr<Browser> weakBrowser = browser->AsWeakPtr();
      completion = ^{
        Browser* strongBrowser = weakBrowser.get();
        ProfileIOS* strongProfile =
            strongBrowser ? strongBrowser->GetProfile() : nullptr;
        if (strongProfile) {
          RecordRecentlyClosedTabReopen(strongProfile->GetPrefs());
        }
      };
    }
    [menuElements
        addObject:
            [actionFactory
                actionToOpenInNewWindowWithURL:gurl
                                activityOrigin:WindowActivityRecentTabsOrigin
                                    completion:completion]];
  }

  CrURL* URL = [[CrURL alloc] initWithGURL:gurl];
  [menuElements addObject:[actionFactory actionToCopyURL:URL]];

  __weak __typeof(self) weakSelf = self;
  [menuElements addObject:[actionFactory actionToShareWithBlock:^{
                  [weakSelf.contextMenuDelegate
                       shareURL:gurl
                          title:item.title
                       scenario:SharingScenario::RecentTabsEntry
                       fromView:view
                      incognito:NO];
                }]];

  return [UIMenu menuWithTitle:@"" children:menuElements];
}

@end
