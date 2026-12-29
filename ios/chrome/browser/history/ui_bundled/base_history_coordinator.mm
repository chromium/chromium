// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "base/check.h"
#import "base/check_op.h"
#import "base/ios/ios_util.h"
#import "components/history/core/browser/browsing_history_service.h"
#import "components/sync/service/sync_service.h"
#import "components/sync_device_info/device_info_sync_service.h"
#import "ios/chrome/browser/favicon/model/ios_chrome_favicon_loader_factory.h"
#import "ios/chrome/browser/history/model/history_service_factory.h"
#import "ios/chrome/browser/history/model/web_history_service_factory.h"
#import "ios/chrome/browser/history/ui_bundled/base_history_coordinator+subclassing.h"
#import "ios/chrome/browser/history/ui_bundled/base_history_view_controller.h"
#import "ios/chrome/browser/history/ui_bundled/history_coordinator_delegate.h"
#import "ios/chrome/browser/history/ui_bundled/history_mediator.h"
#import "ios/chrome/browser/history/ui_bundled/ios_browsing_history_driver.h"
#import "ios/chrome/browser/history/ui_bundled/ios_browsing_history_driver_delegate_bridge.h"
#import "ios/chrome/browser/menu/ui_bundled/browser_action_factory.h"
#import "ios/chrome/browser/net/model/crurl.h"
#import "ios/chrome/browser/policy/model/policy_util.h"
#import "ios/chrome/browser/shared/coordinator/alert/action_sheet_coordinator.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/browser/browser_observer_bridge.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service_factory.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_coordinator.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_coordinator_delegate.h"
#import "ios/chrome/browser/sharing/ui_bundled/sharing_params.h"
#import "ios/chrome/browser/sync/model/device_info_sync_service_factory.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "url/gurl.h"

@interface BaseHistoryCoordinator () <SharingCoordinatorDelegate> {
  // Provides delegate bridge instance for `_browsingHistoryDriver`.
  std::unique_ptr<IOSBrowsingHistoryDriverDelegateBridge>
      _browsingHistoryDriverDelegate;
  // Provides dependencies and funnels callbacks from BrowsingHistoryService.
  std::unique_ptr<IOSBrowsingHistoryDriver> _browsingHistoryDriver;
  // Abstraction to communicate with HistoryService and WebHistoryService.
  std::unique_ptr<history::BrowsingHistoryService> _browsingHistoryService;
  // Observe BrowserObserver to prevent any access to Browser before its
  // destroyed.
  std::unique_ptr<BrowserObserverBridge> _browserObserver;
  // Mediator being managed by this Coordinator.
  HistoryMediator* _mediator;
  // Coordinator in charge of handling sharing use cases.
  SharingCoordinator* _sharingCoordinator;
}
@end

@implementation BaseHistoryCoordinator

- (void)start {
  // Initialize and configure BaseHistoryViewController.
  self.viewController.browser = self.browser;
  self.viewController.loadStrategy = self.loadStrategy;

  self.viewController.menuProvider = self;

  DCHECK(!_browserObserver);
  _browserObserver =
      std::make_unique<BrowserObserverBridge>(self.browser, self);

  ProfileIOS* profile = self.profile;

  // Initialize and configure HistoryServices.
  _browsingHistoryDriverDelegate =
      std::make_unique<IOSBrowsingHistoryDriverDelegateBridge>(
          self.viewController);
  _browsingHistoryDriver = std::make_unique<IOSBrowsingHistoryDriver>(
      profile->GetPrefs(), _browsingHistoryDriverDelegate.get());
  auto* device_info_service =
      DeviceInfoSyncServiceFactory::GetForProfile(profile);
  _browsingHistoryService = std::make_unique<history::BrowsingHistoryService>(
      _browsingHistoryDriver.get(),
      ios::HistoryServiceFactory::GetForProfile(profile),
      ios::WebHistoryServiceFactory::GetForProfile(profile),
      SyncServiceFactory::GetForProfile(profile),
      device_info_service ? device_info_service->GetDeviceInfoTracker()
                          : nullptr,
      /*critical_action_provider=*/nullptr);
  self.viewController.historyService = _browsingHistoryService.get();

  // Initialize and set HistoryMediator.
  _mediator = [[HistoryMediator alloc]
       initWithFaviconLoader:IOSChromeFaviconLoaderFactory::GetForProfile(
                                 profile)
                 prefService:profile->GetPrefs()
      browsingHistoryService:_browsingHistoryService.get()
           pasteboardService:PasteboardServiceFactory::GetForProfile(profile)];
  _mediator.consumer = self.viewController;
  self.viewController.imageDataSource = _mediator;
  self.viewController.mutator = _mediator;

  self.viewController.presentationDelegate = self.presentationDelegate;
}

- (void)stop {
  // `stop` is called as part of the UI teardown, which means that the browser
  // objects may be deleted before the dismiss animation is complete.
  // Disconnect the viewController before dismissing it to avoid
  // it accessing stalled objects.
  [self.viewController detachFromBrowser];
  [self dismissWithCompletion:nil];

  // Clear C++ objects as they may reference objects that will become
  // unavailable.
  [_mediator disconnect];
  _mediator = nil;
  _browsingHistoryDriver = nullptr;
  _browsingHistoryService = nullptr;
  _browsingHistoryDriverDelegate = nullptr;
}

- (void)dealloc {
  self.viewController.historyService = nullptr;
}

- (BaseHistoryViewController*)viewController {
  NOTREACHED() << "This should be implemented in subclasses.";
}

- (MenuScenarioHistogram)scenario {
  NOTREACHED() << "This should be implemented in subclasses.";
}

- (void)dismissWithCompletion:(ProceduralBlock)completionHandler {
  [self stopSharingCoordinator];

  if (_browserObserver) {
    _browserObserver.reset();
  }

  [_mediator disconnect];
  _mediator = nil;
  _browsingHistoryDriver = nullptr;
  _browsingHistoryService = nullptr;
  _browsingHistoryDriverDelegate = nullptr;
}

#pragma mark - HistoryTableViewControllerDelegate

- (void)dismissViewController:(BaseHistoryViewController*)controller
               withCompletion:(ProceduralBlock)completionHandler {
  [self.delegate closeHistoryWithCompletion:completionHandler];
}

- (void)dismissViewController:(BaseHistoryViewController*)controller {
  [self.delegate closeHistory];
}

#pragma mark - HistoryMenuProvider

- (UIContextMenuConfiguration*)contextMenuConfigurationForItem:
                                   (HistoryEntryItem*)item
                                                      withView:(UIView*)view {
  __weak __typeof(self) weakSelf = self;

  UIContextMenuActionProvider actionProvider =
      ^(NSArray<UIMenuElement*>* suggestedActions) {
        return [weakSelf contextMenuForItem:item withView:view]
                   ?: [UIMenu menuWithTitle:@"" children:@[]];
      };

  return
      [UIContextMenuConfiguration configurationWithIdentifier:nil
                                              previewProvider:nil
                                               actionProvider:actionProvider];
}

#pragma mark - BrowserObserving

- (void)browserDestroyed:(Browser*)browser {
  DCHECK_EQ(browser, self.browser);
  self.viewController.browser = nil;
}

// Stops the coordinator and requests the presentation delegate to transition to
// the active regular tab.
- (void)onOpenedURLInNewTab {
  __weak __typeof(self) weakSelf = self;
  [self.delegate closeHistoryWithCompletion:^{
    [weakSelf.presentationDelegate showActiveRegularTabFromHistory];
  }];
}

// Stops the coordinator and requests the presentation delegate to transition to
// the active incognito tab.
- (void)onOpenedURLInNewIncognitoTab {
  __weak __typeof(self) weakSelf = self;
  [self.delegate closeHistoryWithCompletion:^{
    [weakSelf.presentationDelegate showActiveIncognitoTabFromHistory];
  }];
}

#pragma mark - SharingCoordinatorDelegate

- (void)sharingCoordinatorShouldStop:(SharingCoordinator*)coordinator {
  CHECK_EQ(_sharingCoordinator, coordinator);
  [self stopSharingCoordinator];
}

#pragma mark - Private

// Builds the context menu for `item` presented from `view`.
- (UIMenu*)contextMenuForItem:(HistoryEntryItem*)item withView:(UIView*)view {
  MenuScenarioHistogram scenario = self.scenario;
  // Record that this context menu was shown to the user.
  RecordMenuShown(scenario);

  BrowserActionFactory* actionFactory =
      [[BrowserActionFactory alloc] initWithBrowser:self.browser
                                           scenario:scenario];

  NSMutableArray<UIMenuElement*>* menuElements = [[NSMutableArray alloc] init];

  GURL itemURL = item.URL;
  __weak __typeof(self) weakSelf = self;
  [menuElements addObject:[actionFactory
                              actionToOpenInNewTabWithURL:itemURL
                                               completion:^{
                                                 [weakSelf onOpenedURLInNewTab];
                                               }]];

  UIAction* incognitoAction = [actionFactory
      actionToOpenInNewIncognitoTabWithURL:itemURL
                                completion:^{
                                  [weakSelf onOpenedURLInNewIncognitoTab];
                                }];
  if (IsIncognitoModeDisabled(self.profile->GetPrefs())) {
    // Disable the "Open in Incognito" option if the incognito mode is
    // disabled.
    incognitoAction.attributes = UIMenuElementAttributesDisabled;
  }
  [menuElements addObject:incognitoAction];

  if (base::ios::IsMultipleScenesSupported()) {
    [menuElements
        addObject:
            [actionFactory
                actionToOpenInNewWindowWithURL:itemURL
                                activityOrigin:WindowActivityHistoryOrigin]];
  }

  CrURL* URL = [[CrURL alloc] initWithGURL:itemURL];
  [menuElements addObject:[actionFactory actionToCopyURL:URL]];

  [menuElements addObject:[actionFactory actionToShareWithBlock:^{
                  [weakSelf shareURL:itemURL title:item.text fromView:view];
                }]];

  __weak id<HistoryEntryItemDelegate> historyItemDelegate = self.viewController;
  if ([historyItemDelegate isHistoryDeletionAllowed]) {
    [menuElements addObject:[actionFactory actionToDeleteWithBlock:^{
                    [historyItemDelegate historyEntryItemDidRequestDelete:item];
                  }]];
  }

  return [UIMenu menuWithTitle:@"" children:menuElements];
}

// Stops and releases `_sharingCoordinator`.
- (void)stopSharingCoordinator {
  _sharingCoordinator.delegate = nil;
  [_sharingCoordinator stop];
  _sharingCoordinator = nil;
}

// Triggers the URL sharing flow for the given `URL` and `title`, with the
// origin `view` representing the UI component for that URL.
- (void)shareURL:(const GURL&)URL
           title:(NSString*)title
        fromView:(UIView*)view {
  SharingParams* params =
      [[SharingParams alloc] initWithURL:URL
                                   title:title
                                scenario:SharingScenario::HistoryEntry];
  [self stopSharingCoordinator];
  _sharingCoordinator =
      [[SharingCoordinator alloc] initWithBaseViewController:self.viewController
                                                     browser:self.browser
                                                      params:params
                                                  sourceItem:view];
  _sharingCoordinator.delegate = self;
  [_sharingCoordinator start];
}

@end
