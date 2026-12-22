// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/download/coordinator/vcard_coordinator.h"

#import <ContactsUI/ContactsUI.h>

#import "base/check.h"
#import "base/memory/weak_ptr.h"
#import "ios/chrome/browser/download/coordinator/vcard_mediator.h"
#import "ios/chrome/browser/download/coordinator/vcard_mediator_delegate.h"
#import "ios/chrome/browser/download/model/vcard_tab_helper.h"
#import "ios/chrome/browser/download/model/vcard_tab_helper_delegate.h"
#import "ios/chrome/browser/download/ui/download_manager_constants.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/tabs/model/tabs_dependency_installer_bridge.h"
#import "ios/web/public/web_state.h"

@interface VcardCoordinator () <TabsDependencyInstalling,
                                UIAdaptivePresentationControllerDelegate,
                                VcardMediatorDelegate,
                                VcardTabHelperDelegate>

// Completes deferred dismissal if `navigationController` was invalidated
// mid-presentation.
- (void)didFinishPresentingNavigationController:
    (UINavigationController*)navigationController;

@end

namespace {

// Completes presentation or dismisses `navigation_view_controller` if
// `coordinator` was deallocated mid-presentation.
void DidFinishPresentingVcard(
    UINavigationController* navigation_view_controller,
    VcardCoordinator* coordinator) {
  if (!navigation_view_controller) {
    return;
  }
  if (!coordinator) {
    [navigation_view_controller.presentingViewController
        dismissViewControllerAnimated:NO
                           completion:nil];
    return;
  }
  [coordinator
      didFinishPresentingNavigationController:navigation_view_controller];
}

}  // namespace

@implementation VcardCoordinator {
  // Bridge which observes WebStateList and alerts this coordinator when this
  // needs to register with a new WebState.
  TabsDependencyInstallerBridge _dependencyInstallerBridge;
  // Mediator that monitors the active WebState and dismisses vCard on
  // navigation.
  VcardMediator* _mediator;
  // NavigationController that contains a viewController used to display a
  // contact.
  UINavigationController* _navigationViewController;
  // The WebState for which `_navigationViewController` is currently presented.
  base::WeakPtr<web::WebState> _presentedWebState;
}

- (instancetype)initWithBaseViewController:(UIViewController*)baseViewController
                                   browser:(Browser*)browser {
  if ((self = [super initWithBaseViewController:baseViewController
                                        browser:browser])) {
    _dependencyInstallerBridge.StartObserving(self, browser);
    _mediator =
        [[VcardMediator alloc] initWithWebStateList:browser->GetWebStateList()];
    _mediator.delegate = self;
  }
  return self;
}

- (void)stop {
  // Stop observing the WebStateList before destroying the bridge object.
  _dependencyInstallerBridge.StopObserving();

  [_mediator disconnect];
  _mediator = nil;

  [self dismissPresentedViewControllerAnimated:NO];
}

#pragma mark - TabsDependencyInstalling methods

- (void)webStateInserted:(web::WebState*)webState {
  VcardTabHelper* tabHelper = VcardTabHelper::FromWebState(webState);
  if (tabHelper) {
    tabHelper->set_delegate(self);
  }
}

- (void)webStateRemoved:(web::WebState*)webState {
  VcardTabHelper* tabHelper = VcardTabHelper::FromWebState(webState);
  if (tabHelper) {
    tabHelper->set_delegate(nil);
  }
}

- (void)webStateDeleted:(web::WebState*)webState {
  // Nothing to do.
}

- (void)newWebStateActivated:(web::WebState*)newActive
           oldActiveWebState:(web::WebState*)oldActive {
  // Nothing to do.
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  if (presentationController.presentedViewController ==
      _navigationViewController) {
    _navigationViewController = nil;
    _presentedWebState.reset();
  }
}

#pragma mark - VcardMediatorDelegate

- (void)dismissVcardForWebState:(web::WebState*)webState {
  // Also dismiss if the presenting WebState was destroyed and invalidated its
  // WeakPtr, leaving the sheet orphaned.
  if (_navigationViewController &&
      (!_presentedWebState || _presentedWebState.get() == webState)) {
    [self dismissPresentedViewControllerAnimated:YES];
  }
}

#pragma mark - VcardTabHelperDelegate

- (void)openVcardContact:(CNContact*)contact
             forWebState:(web::WebState*)webState {
  CHECK(contact);
  CHECK(webState);
  // Clear stale tracking if UIKit or an ancestor view controller dismissed the
  // sheet programmatically without calling `presentationControllerDidDismiss:`,
  // or if a prior presentation was rejected.
  if (_navigationViewController && !_navigationViewController.beingPresented &&
      !_navigationViewController.presentingViewController) {
    _navigationViewController = nil;
    _presentedWebState.reset();
  }

  // Ignore overlapping presentations when a vCard sheet or another modal is
  // already presented, matching PassKitCoordinator and ARQuickLookCoordinator.
  if (!webState->IsVisible() ||
      webState != self.browser->GetWebStateList()->GetActiveWebState() ||
      _navigationViewController ||
      self.baseViewController.presentedViewController) {
    return;
  }

  [self presentContact:contact forWebState:webState];
}

#pragma mark - Private

// Dismisses `_navigationViewController`, deferring if it is still being
// presented.
- (void)dismissPresentedViewControllerAnimated:(BOOL)animated {
  UINavigationController* navigationViewController = _navigationViewController;
  _navigationViewController = nil;
  _presentedWebState.reset();

  if (!navigationViewController.beingPresented) {
    [navigationViewController.presentingViewController
        dismissViewControllerAnimated:animated
                           completion:nil];
  }
}

// Dismisses the `_navigationViewController`.
- (void)dismissButtonTapped {
  [self dismissPresentedViewControllerAnimated:YES];
}

- (void)didFinishPresentingNavigationController:
    (UINavigationController*)navigationController {
  if (navigationController != _navigationViewController) {
    [navigationController.presentingViewController
        dismissViewControllerAnimated:NO
                           completion:nil];
  }
}

// Presents `contact` for `webState`.
- (void)presentContact:(CNContact*)contact
           forWebState:(web::WebState*)webState {
  CNContactViewController* contactViewController =
      [CNContactViewController viewControllerForUnknownContact:contact];

  contactViewController.allowsEditing = YES;
  contactViewController.contactStore = [[CNContactStore alloc] init];

  UIBarButtonItem* dismissButton = [[UIBarButtonItem alloc]
      initWithBarButtonSystemItem:UIBarButtonSystemItemDone
                           target:self
                           action:@selector(dismissButtonTapped)];
  contactViewController.navigationItem.leftBarButtonItem = dismissButton;

  UINavigationController* navigationViewController =
      [[UINavigationController alloc]
          initWithRootViewController:contactViewController];
  navigationViewController.view.accessibilityIdentifier =
      kVcardSheetAccessibilityIdentifier;
  navigationViewController.presentationController.delegate = self;
  _navigationViewController = navigationViewController;
  _presentedWebState = webState->GetWeakPtr();

  __weak VcardCoordinator* weakSelf = self;
  __weak UINavigationController* weakNavigationViewController =
      navigationViewController;
  [self.baseViewController
      presentViewController:navigationViewController
                   animated:YES
                 completion:^{
                   DidFinishPresentingVcard(weakNavigationViewController,
                                            weakSelf);
                 }];
}

@end
