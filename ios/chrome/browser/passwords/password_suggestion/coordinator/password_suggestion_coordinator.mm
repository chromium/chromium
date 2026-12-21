// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/passwords/password_suggestion/coordinator/password_suggestion_coordinator.h"

#import "base/check.h"
#import "base/memory/weak_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/metrics/user_metrics.h"
#import "base/notreached.h"
#import "base/strings/strcat.h"
#import "base/strings/sys_string_conversions.h"
#import "components/autofill/core/common/password_generation_util.h"
#import "components/password_manager/ios/constants.h"
#import "components/password_manager/ios/password_manager_java_script_feature.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/autofill/model/bottom_sheet/autofill_bottom_sheet_tab_helper.h"
#import "ios/chrome/browser/autofill/model/form_input_accessory_view_handler.h"
#import "ios/chrome/browser/passwords/password_suggestion/ui/password_suggestion_view_controller.h"
#import "ios/chrome/browser/shared/model/browser/browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/shared/public/commands/command_dispatcher.h"
#import "ios/chrome/browser/shared/public/commands/password_suggestion_commands.h"
#import "ios/chrome/browser/signin/model/authentication_service.h"
#import "ios/chrome/browser/signin/model/authentication_service_factory.h"
#import "ios/chrome/common/ui/confirmation_alert/confirmation_alert_action_handler.h"
#import "ios/chrome/common/ui/util/ui_util.h"
#import "ios/web/public/js_messaging/web_frame.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"
#import "ios/web/public/web_state.h"
#import "ui/base/device_form_factor.h"

namespace {
constexpr CGFloat preferredCornerRadius = 20;
constexpr char kUmaActionPrefix[] =
    "IOS.PasswordManager.PasswordGenerationSheet";
}  // namespace

@interface PasswordSuggestionCoordinator () <
    ConfirmationAlertActionHandler,
    UIAdaptivePresentationControllerDelegate>

// Main view controller for this coordinator.
@property(nonatomic, strong) PasswordSuggestionViewController* viewController;

// The suggested strong password.
@property(nonatomic, copy) NSString* passwordSuggestion;

// The suggest password decision handler.
@property(nonatomic, copy) void (^decisionHandler)(BOOL accept);

@end

@implementation PasswordSuggestionCoordinator {
  // YES when the bottom sheet is proactive where it is triggered upon focus.
  BOOL _proactive;

  // Frame from which the bottom sheet for password genration was triggered.
  base::WeakPtr<web::WebFrame> _frame;

  // Registration for size-class trait changes on `baseViewController`.
  id<UITraitChangeRegistration> _traitChangeRegistration;

  // True if `-stop` was called. Async UIKit callbacks can outlive `-stop` and
  // the Browser, so they must bail out instead of accessing `self.browser`.
  BOOL _stopped;
}

- (instancetype)initWithBaseViewController:(UIViewController*)baseViewController
                                   browser:(Browser*)browser
                        passwordSuggestion:(NSString*)passwordSuggestion
                                     frame:(base::WeakPtr<web::WebFrame>)frame
                           decisionHandler:
                               (void (^)(BOOL accept))decisionHandler
                                 proactive:(BOOL)proactive {
  self = [super initWithBaseViewController:baseViewController browser:browser];

  if (self) {
    _passwordSuggestion = passwordSuggestion;
    _frame = frame;
    _decisionHandler = decisionHandler;
    _proactive = proactive;
  }

  return self;
}

- (void)start {
  self.viewController = [[PasswordSuggestionViewController alloc]
      initWithPasswordSuggestion:self.passwordSuggestion
                       userEmail:[self userEmail]
                       proactive:_proactive];
  self.viewController.presentationController.delegate = self;
  self.viewController.actionHandler = self;

  NSNotificationCenter* defaultCenter = [NSNotificationCenter defaultCenter];
  [defaultCenter addObserver:self
                    selector:@selector(applicationDidEnterBackground:)
                        name:UIApplicationDidEnterBackgroundNotification
                      object:nil];

  self.viewController.modalPresentationStyle = UIModalPresentationPageSheet;
  UISheetPresentationController* presentationController =
      self.viewController.sheetPresentationController;
  presentationController.detents = [self detents];
  presentationController.prefersEdgeAttachedInCompactHeight =
      [self isEdgeAttachedInCompactHeight];

  presentationController.preferredCornerRadius = preferredCornerRadius;

  __weak __typeof(self) weakSelf = self;
  _traitChangeRegistration = [self.baseViewController
      registerForTraitChanges:
          @[ UITraitHorizontalSizeClass.class, UITraitVerticalSizeClass.class ]
                  withHandler:^(id<UITraitEnvironment> traitEnvironment,
                                UITraitCollection* previousCollection) {
                    if (IsRegularXRegularSizeClass(traitEnvironment) !=
                        IsRegularXRegularSizeClass(previousCollection)) {
                      [weakSelf updateSheetDetents];
                    }
                  }];

  // Immediately dismiss the keyboard (only on tablet) because the
  // PasswordSuggestion view controller is incorrectly being displayed behind
  // the keyboard. This issue does not happen on mobile devices.
  // For more information, please see: https://www.crbug.com/1307759.
  if (ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET) {
    [self recordAction:"CloseKeyboard"];
    [self closeKeyboard];
  }

  [self.baseViewController presentViewController:self.viewController
                                        animated:YES
                                      completion:nil];

  // Dismiss right away if the presentation failed to avoid having a zombie
  // coordinator. This is the best proxy we have to know whether the view
  // controller for the bottom sheet could really be presented as the completion
  // block is only called when presentation really happens, and we can't get any
  // error message or signal. Based on what we could test, we know that
  // `presentingViewController` is only set if the view controller can be
  // presented, where it is left to nil if the presentation is rejected for
  // various reasons (having another view controller already presented is one of
  // them). One should not think they can know all the reasons why the
  // presentation fails.
  //
  // This check is performed after presentation is attempted because
  // `closePasswordSuggestion` will stop the coordinator, so the coordinator
  // must be in a state where it can be safely stopped.
  if (!self.viewController.presentingViewController) {
    [self closePasswordSuggestion];
    return;
  }

  [self recordAction:"Present"];
}

- (void)stop {
  _stopped = YES;
  [[NSNotificationCenter defaultCenter]
      removeObserver:self
                name:UIApplicationDidEnterBackgroundNotification
              object:nil];
  if (_traitChangeRegistration) {
    [self.baseViewController
        unregisterForTraitChanges:_traitChangeRegistration];
    _traitChangeRegistration = nil;
  }
  // Dismiss the view controller if -stop is called directly without
  // going through -dismissWithRefocus:.
  [self.viewController.presentingViewController
      dismissViewControllerAnimated:YES
                         completion:nil];
  self.viewController = nil;
}

#pragma mark - ConfirmationAlertActionHandler

- (void)confirmationAlertSecondaryAction {
  if (_stopped) {
    return;
  }
  [self recordAction:"DismissWithButton"];
  [self dismissWithRefocus:YES];
}

- (void)confirmationAlertPrimaryAction {
  if (_stopped) {
    return;
  }
  [self recordAction:"Accept"];
  [self handleDecision:YES];
  [self closePasswordSuggestion];
}

#pragma mark - UIAdaptivePresentationControllerDelegate

- (void)presentationControllerDidDismiss:
    (UIPresentationController*)presentationController {
  if (_stopped) {
    return;
  }
  [self recordAction:"DismissWithSwipe"];
  [self dismissWithRefocus:YES];
}

#pragma mark - Notification callback

- (void)applicationDidEnterBackground:(NSNotification*)notification {
  if (_stopped) {
    return;
  }
  [self recordAction:"DismissWithBackground"];
  [self dismissWithRefocus:NO];
}

#pragma mark - Private methods

- (void)dismissWithRefocus:(BOOL)refocus {
  if (_stopped) {
    return;
  }
  [self handleDecision:NO];
  [self incrementDismissCount];

  UIViewController* presentingViewController =
      self.viewController.presentingViewController;

  // Dismiss the bottom sheet view controller first before refocusing.
  // Note: When tapping "Use Keyboard", this dismissal executes prior to -stop.
  // UIKit does not allow WKWebView to become the first responder or present
  // the software keyboard while a modal view controller is actively presented
  // on top of it.
  __weak PasswordSuggestionCoordinator* weakSelf = self;
  void (^completionBlock)(void) = ^{
    [weakSelf finishDismissalWithRefocus:refocus];
  };

  if (presentingViewController) {
    [presentingViewController dismissViewControllerAnimated:YES
                                                 completion:completionBlock];
  } else {
    completionBlock();
  }
}

- (void)finishDismissalWithRefocus:(BOOL)refocus {
  // Bail out if the dismissal animation completed after `-stop`, as the Browser
  // may already be destroyed.
  if (_stopped) {
    return;
  }
  if (refocus) {
    [self refocusIfNeeded];
  }
  [self closePasswordSuggestion];
}

- (void)recordAction:(std::string_view)name {
  std::string_view sheetTypeFragment = _proactive ? ".Proactive." : ".";
  base::RecordAction(base::UserMetricsAction(base::StrCat({
                                                              kUmaActionPrefix,
                                                              sheetTypeFragment,
                                                              name,
                                                          })
                                                 .c_str()));
}

// Returns the user email.
- (NSString*)userEmail {
  AuthenticationService* authService =
      AuthenticationServiceFactory::GetForProfile(self.profile);
  id<SystemIdentity> authenticatedIdentity = authService->GetPrimaryIdentity();

  return authenticatedIdentity.userEmail;
}

- (void)handleDecision:(BOOL)accept {
  if (accept) {
    [self resetPasswordGenerationBottomSheetDismissCount];
  }
  if (self.decisionHandler) {
    self.decisionHandler(accept);
  }
}

// Closes the keyboard.
- (void)closeKeyboard {
  web::WebState* webState = [self activeWebState];
  if (!webState) {
    return;
  }

  password_manager::PasswordManagerJavaScriptFeature* feature =
      password_manager::PasswordManagerJavaScriptFeature::GetInstance();
  web::WebFrame* mainFrame =
      feature->GetWebFramesManager(webState)->GetMainWebFrame();
  if (!mainFrame) {
    return;
  }

  FormInputAccessoryViewHandler* handler =
      [[FormInputAccessoryViewHandler alloc] init];
  handler.webState = webState;
  NSString* mainFrameID = base::SysUTF8ToNSString(mainFrame->GetFrameId());
  [handler setLastFocusFormActivityWebFrameID:mainFrameID];
  [handler closeKeyboardWithoutButtonPress];
}

- (web::WebState*)activeWebState {
  if (_stopped) {
    return nullptr;
  }
  web::WebState* activeWebState =
      self.browser->GetWebStateList()->GetActiveWebState();
  if (!activeWebState) {
    return nullptr;
  }
  return activeWebState;
}

// Increments the password generation bottom sheet dismiss count
// preference.
- (void)incrementDismissCount {
  if (_stopped) {
    return;
  }
  PrefService* prefService = self.profile->GetPrefs();
  if (prefService) {
    const int newDismissCount =
        prefService->GetInteger(
            prefs::kIosPasswordGenerationBottomSheetDismissCount) +
        1;
    prefService->SetInteger(
        prefs::kIosPasswordGenerationBottomSheetDismissCount, newDismissCount);
    if (newDismissCount == AutofillBottomSheetTabHelper::
                               kPasswordGenerationBottomSheetMaxDismissCount) {
      base::UmaHistogramEnumeration(
          "PasswordGeneration.BottomSheetStateTransitionPasswordGeneration.iOS."
          "ProactiveBottomSheetStateTransition",
          PasswordGenerationBottomSheetStateTransitionType::kSilenced);
    }
  }
}

// Resets the proactive password generation bottom sheet dismiss count to 0 when
// a generated password suggestion is accepted.
- (void)resetPasswordGenerationBottomSheetDismissCount {
  web::WebState* webState = [self activeWebState];
  if (!webState) {
    return;
  }
  ProfileIOS* profile =
      ProfileIOS::FromBrowserState(webState->GetBrowserState());
  if (!profile) {
    return;
  }
  PrefService* prefService = profile->GetPrefs();
  if (prefService) {
    const int currentDismissCount = prefService->GetInteger(
        prefs::kIosPasswordGenerationBottomSheetDismissCount);
    if (currentDismissCount ==
        AutofillBottomSheetTabHelper::
            kPasswordGenerationBottomSheetMaxDismissCount) {
      base::UmaHistogramEnumeration(
          "PasswordGeneration.iOS.ProactiveBottomSheetStateTransition",
          PasswordGenerationBottomSheetStateTransitionType::kUnsilenced);
    }
    prefService->SetInteger(
        prefs::kIosPasswordGenerationBottomSheetDismissCount, 0);
  }
}

// Returns the minimum detent height such that the entire content can be
// shown, constrained between the medium and large detent heights. If
// the content does not fit entirely in the largest height, the content
// is scrollable.
- (UISheetPresentationControllerDetent*)preferredHeightDetent {
  // Capture `self` weakly so UIKit's retained detents don't keep the
  // coordinator alive after `-stop`.
  __weak __typeof(self) weakSelf = self;
  auto resolver = ^CGFloat(
      id<UISheetPresentationControllerDetentResolutionContext> context) {
    CGFloat height = [weakSelf.viewController preferredHeightForContent];
    CGFloat largeDetentHeight =
        [[UISheetPresentationControllerDetent largeDetent]
            resolvedValueInContext:context];
    height = MIN(height, largeDetentHeight);
    CGFloat mediumDetentHeight =
        [[UISheetPresentationControllerDetent mediumDetent]
            resolvedValueInContext:context];
    return MAX(height, mediumDetentHeight);
  };
  return [UISheetPresentationControllerDetent
      customDetentWithIdentifier:@"preferred_height"
                        resolver:resolver];
}

// Returns the sheet presentation controller detents for the current size class.
- (NSArray<UISheetPresentationControllerDetent*>*)detents {
  // Custom sized detents for modals are available from iOS 16.
  if (IsRegularXRegularSizeClass(self.baseViewController)) {
    // As of iOS 18, the modal in regular-x-regular layouts no longer appears
    // near the bottom edge and should not be expandable (i.e. large detent
    // should not be an option).
    return @[ [self preferredHeightDetent] ];
  }
  // Having the large detent as an option makes the modal expandable to
  // the maximum size.
  return @[
    [self preferredHeightDetent],
    [UISheetPresentationControllerDetent largeDetent]
  ];
}

// Updates the sheet presentation controller's detents for the current size
// class.
- (void)updateSheetDetents {
  self.viewController.sheetPresentationController.detents = [self detents];
}

- (BOOL)isEdgeAttachedInCompactHeight {
  // This specifically affects the iPad mini format, so the bottom
  // sheet does not attach to the bottom edge like it does on iPhone.
  return ui::GetDeviceFormFactor() != ui::DEVICE_FORM_FACTOR_TABLET;
}

// Refocuses the field that was blurred to show the password generation
// bottom sheet, if deemed needed.
- (void)refocusIfNeeded {
  web::WebState* webState = [self activeWebState];
  if (!webState) {
    return;
  }

  if (AutofillBottomSheetTabHelper* tabHelper =
          AutofillBottomSheetTabHelper::FromWebState(webState)) {
    [self recordAction:"Refocus"];
    std::string frameId = _frame ? _frame->GetFrameId() : "";
    tabHelper->RefocusElementIfNeeded(frameId);
  }
}

// Closes the password suggestion.
- (void)closePasswordSuggestion {
  if (_stopped) {
    return;
  }
  id<PasswordSuggestionCommands> handler = HandlerForProtocol(
      self.browser->GetCommandDispatcher(), PasswordSuggestionCommands);
  [handler closePasswordSuggestion];
}

@end
