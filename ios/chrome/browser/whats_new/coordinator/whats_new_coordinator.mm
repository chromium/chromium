// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/whats_new/coordinator/whats_new_coordinator.h"

#import "base/apple/foundation_util.h"
#import "base/check_op.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/time/time.h"
#import "components/feature_engagement/public/event_constants.h"
#import "components/feature_engagement/public/tracker.h"
#import "ios/chrome/browser/feature_engagement/model/tracker_factory.h"
#import "ios/chrome/browser/promos_manager/model/promos_manager_factory.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/help_commands.h"
#import "ios/chrome/browser/shared/public/commands/lens_commands.h"
#import "ios/chrome/browser/shared/public/commands/scene_commands.h"
#import "ios/chrome/browser/shared/public/commands/settings_commands.h"
#import "ios/chrome/browser/shared/public/commands/whats_new_commands.h"
#import "ios/chrome/browser/shared/ui/table_view/table_view_navigation_controller.h"
#import "ios/chrome/browser/url_loading/model/url_loading_browser_agent.h"
#import "ios/chrome/browser/whats_new/coordinator/whats_new_detail_coordinator.h"
#import "ios/chrome/browser/whats_new/coordinator/whats_new_mediator.h"
#import "ios/chrome/browser/whats_new/public/constants.h"
#import "ios/chrome/browser/whats_new/ui/whats_new_table_view_controller.h"
#import "ios/chrome/browser/whats_new/ui/whats_new_table_view_delegate.h"

@interface WhatsNewCoordinator () <UIAdaptivePresentationControllerDelegate,
                                   UINavigationControllerDelegate,
                                   WhatsNewTableViewDelegate>

// The mediator to display What's New data.
@property(nonatomic, strong) WhatsNewMediator* mediator;
// The navigation controller displaying WhatsNewTableViewController.
@property(nonatomic, strong) UINavigationController* navigationController;
// The view controller used to display the What's New features and chrome tips.
@property(nonatomic, strong) WhatsNewTableViewController* tableViewController;
// The coordinator used for What's New feature.
@property(nonatomic, strong)
    WhatsNewDetailCoordinator* whatsNewDetailCoordinator;
// The starting time of What's New.
@property(nonatomic, assign) base::TimeTicks whatsNewStartTime;
// Scene commands handler.
@property(nonatomic, readonly) id<SceneCommands> sceneHandler;
// Dispatcher for handling Lens promo actions.
@property(nonatomic, readonly) id<LensCommands> lensHandler;
// Whats New commands handler.
@property(nonatomic, readonly) id<WhatsNewCommands> whatsNewHandler;
// Settings command handler.
@property(nonatomic, readonly) id<SettingsCommands> settingsHandler;
// Number of clicked items in What's New
@property(nonatomic, assign) int clicksOnWhatsNewItemsCount;

@end

@implementation WhatsNewCoordinator

#pragma mark - ChromeCoordinator

- (void)start {
  ProfileIOS* profile = self.profile;
  feature_engagement::Tracker* tracker =
      feature_engagement::TrackerFactory::GetForProfile(profile);
  DCHECK(tracker);
  tracker->NotifyEvent(feature_engagement::events::kViewedWhatsNew);

  self.clicksOnWhatsNewItemsCount = 0;
  base::RecordAction(base::UserMetricsAction("WhatsNew.Started"));
  WhatsNewMediator* mediator = [[WhatsNewMediator alloc] init];
  self.mediator = mediator;
  mediator.urlLoadingAgent = UrlLoadingBrowserAgent::FromBrowser(self.browser);
  if (self.displayedAsPromo) {
    mediator.promosManager = PromosManagerFactory::GetForProfile(profile);
  }
  self.tableViewController = [[WhatsNewTableViewController alloc] init];
  self.tableViewController.navigationItem.rightBarButtonItem =
      [self dismissButton];

  self.tableViewController.delegate = self;
  self.tableViewController.actionHandler = mediator;
  mediator.consumer = self.tableViewController;
  mediator.sceneHandler = self.sceneHandler;
  mediator.whatsNewHandler = self.whatsNewHandler;
  mediator.lensHandler = self.lensHandler;
  mediator.settingsHandler = self.settingsHandler;

  [self.tableViewController reloadData];

  self.navigationController = [[UINavigationController alloc]
      initWithRootViewController:self.tableViewController];
  [self.navigationController
      setModalPresentationStyle:UIModalPresentationFormSheet];
  self.navigationController.delegate = self;
  self.navigationController.presentationController.delegate = self;
  self.navigationController.navigationBar.prefersLargeTitles = YES;

  [self.baseViewController presentViewController:self.navigationController
                                        animated:YES
                                      completion:nil];
  self.whatsNewStartTime = base::TimeTicks::Now();

  [super start];
}

- (void)stop {
  [self.whatsNewDetailCoordinator stop];
  self.whatsNewDetailCoordinator = nil;

  // When What's New is displayed as a promo, the mediator reports its
  // dismissal to the Promos Manager when it is disconnected. This must happen
  // before the in-product help below is presented, as the Feature Engagement
  // Tracker does not allow it while the promo is displayed.
  [self.mediator disconnect];
  self.mediator = nil;
  [self.navigationController.presentingViewController
      dismissViewControllerAnimated:YES
                         completion:nil];
  self.tableViewController = nil;
  self.navigationController = nil;

  base::RecordAction(base::UserMetricsAction("WhatsNew.Dismissed"));
  UmaHistogramMediumTimes("IOS.WhatsNew.TimeSpent",
                          base::TimeTicks::Now() - self.whatsNewStartTime);
  base::UmaHistogramCounts10000("IOS.WhatsNew.ItemsClickedCount",
                                self.clicksOnWhatsNewItemsCount);

  if (self.displayedAsPromo) {
    [HandlerForProtocol(self.browser->GetCommandDispatcher(), HelpCommands)
        presentInProductHelpWithType:InProductHelpType::kWhatsNew];
  }

  [super stop];
}

#pragma mark - UINavigationControllerDelegate

- (void)navigationController:(UINavigationController*)navigationController
       didShowViewController:(UIViewController*)viewController
                    animated:(BOOL)animated {
  // No-op if the previous view controller is not the detail view.
  if (!self.whatsNewDetailCoordinator) {
    return;
  }

  // Stop the detail coordinator if the next view is the table view given that
  // the previous view was the detail view..
  if (viewController == self.tableViewController) {
    [self.whatsNewDetailCoordinator stop];
    self.whatsNewDetailCoordinator = nil;
  }
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  [self dismiss];
}

#pragma mark - WhatsNewTableViewDelegate

- (void)detailViewController:
            (WhatsNewTableViewController*)whatsNewTableviewController
    openDetailViewControllerForItem:(WhatsNewItem*)item {
  DCHECK_EQ(self.tableViewController, whatsNewTableviewController);

  ++self.clicksOnWhatsNewItemsCount;
  self.whatsNewDetailCoordinator = [[WhatsNewDetailCoordinator alloc]
      initWithBaseNavigationController:self.navigationController
                               browser:self.browser
                                  item:item
                         actionHandler:self.mediator
                       whatsNewHandler:self.whatsNewHandler];
  [self.whatsNewDetailCoordinator start];
}

#pragma mark Private

- (id<SceneCommands>)sceneHandler {
  id<SceneCommands> handler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), SceneCommands);
  DCHECK(handler);

  return handler;
}

- (id<WhatsNewCommands>)whatsNewHandler {
  id<WhatsNewCommands> handler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), WhatsNewCommands);
  DCHECK(handler);

  return handler;
}

- (id<LensCommands>)lensHandler {
  id<LensCommands> handler =
      HandlerForProtocol(self.browser->GetCommandDispatcher(), LensCommands);
  DCHECK(handler);

  return handler;
}

- (id<SettingsCommands>)settingsHandler {
  id<SettingsCommands> handler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), SettingsCommands);
  DCHECK(handler);

  return handler;
}

- (UIBarButtonItem*)dismissButton {
  UIBarButtonItem* button = [[UIBarButtonItem alloc]
      initWithBarButtonSystemItem:UIBarButtonSystemItemClose
                           target:self
                           action:@selector(dismiss)];
  [button
      setAccessibilityIdentifier:kWhatsNewTableViewNavigationDismissButtonId];
  return button;
}

- (void)dismiss {
  [self.whatsNewHandler dismissWhatsNew];
}

@end
