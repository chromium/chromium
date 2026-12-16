// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_presenter.h"

#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_util.h"
#import "ios/chrome/browser/omnibox/ui/popup/omnibox_popup_view_controller.h"
#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/common/ui/util/ui_util.h"

@interface OmniboxPopupPresenter ()
/// Constraint for the bottom anchor of the popup when form factor is phone.
@property(nonatomic, strong) NSLayoutConstraint* bottomConstraintPhone;
/// Constraint for the bottom anchor of the popup when form factor is regular
/// horizontal size class and composebox is being shown.
@property(nonatomic, strong)
    NSLayoutConstraint* bottomConstraintComposeboxRegular;
/// Constraint for the height anchor of the popup when form factor is tablet.
@property(nonatomic, strong) NSLayoutConstraint* heightConstraintTablet;

@property(nonatomic, weak) id<OmniboxPopupPresenterDelegate> delegate;
@property(nonatomic, weak) OmniboxPopupViewController* viewController;
/// The container view for the popup.
@property(nonatomic, strong) UIView* popupContainerView;
/// Top constraint between the popup container and the view containing it.
@property(nonatomic, strong) NSLayoutConstraint* popupContainerTopConstraint;

@end

@implementation OmniboxPopupPresenter {
  /// The preffered omnibox position of the user.
  /// Due to various constraints of the system this will no guarantee the actual
  /// position.
  ToolbarType _preferredOmniboxPosition;
  // The context in which the omnibox is presented.
  OmniboxPresentationContext _presentationContext;
}

- (instancetype)
    initWithPopupPresenterDelegate:(id<OmniboxPopupPresenterDelegate>)delegate
               popupViewController:(OmniboxPopupViewController*)viewController
                         incognito:(BOOL)incognito
               presentationContext:
                   (OmniboxPresentationContext)presentationContext {
  self = [super init];
  if (self) {
    _delegate = delegate;
    _viewController = viewController;
    _presentationContext = presentationContext;

    UIView* containerView = [[UIView alloc] init];
    [containerView addSubview:viewController.view];
    _popupContainerView = containerView;

    UIUserInterfaceStyle userInterfaceStyle =
        incognito ? UIUserInterfaceStyleDark : UIUserInterfaceStyleUnspecified;
    // Both the container view and the popup view controller need
    // overrideUserInterfaceStyle set because the overall popup background
    // comes from the container, but overrideUserInterfaceStyle won't
    // propagate from a view to any subviews in a different view controller.
    _popupContainerView.overrideUserInterfaceStyle = userInterfaceStyle;
    viewController.overrideUserInterfaceStyle = userInterfaceStyle;

    if ([self.delegate
            respondsToSelector:@selector(popupDidInitializePresenter:)]) {
      [self.delegate popupDidInitializePresenter:self];
    }
    if (ShouldApplyOmniboxPopoutLayout(_popupContainerView.traitCollection)) {
      _popupContainerView.backgroundColor =
          [UIColor colorNamed:kPrimaryBackgroundColor];
    } else {
      _popupContainerView.backgroundColor =
          [self.delegate popupBackgroundColorForPresenter:self];
    }

    _popupContainerView.translatesAutoresizingMaskIntoConstraints = NO;
    viewController.view.translatesAutoresizingMaskIntoConstraints = NO;

    if (ShouldApplyOmniboxPopoutLayout(_popupContainerView.traitCollection)) {
      self.viewController.view.layer.masksToBounds = YES;
    }
    AddSameConstraints(viewController.view, _popupContainerView);
  }
  return self;
}

- (void)updatePopup {
  BOOL popupHasContent = self.viewController.hasContent;
  BOOL popupIsOnscreen = self.popupContainerView.superview != nil;
  if (!popupHasContent && popupIsOnscreen) {
    // If intrinsic size is 0 and popup is onscreen, we want to remove the
    // popup view.
    if (!ShouldApplyOmniboxPopoutLayout(
            self.popupContainerView.traitCollection)) {
      self.bottomConstraintPhone.active = NO;
    }

    [self.viewController willMoveToParentViewController:nil];
    [self.popupContainerView removeFromSuperview];
    [self.viewController removeFromParentViewController];

    self.open = NO;
    [self.delegate popupDidCloseForPresenter:self];
  } else if (popupHasContent && !popupIsOnscreen) {
    // If intrinsic size is nonzero and popup is offscreen, we want to add it.
    UIViewController* parentVC =
        [self.delegate popupParentViewControllerForPresenter:self];
    [parentVC addChildViewController:self.viewController];
    [[self.delegate popupParentViewForPresenter:self]
        addSubview:self.popupContainerView];
    [self.viewController didMoveToParentViewController:parentVC];

    [self initialLayout];

    [self updatePopupConstraints];

    self.open = YES;
    [self.delegate popupDidOpenForPresenter:self];
  }
}

/// With popout omnibox, the popup might be in either of two states:
/// a) regular x regular state, where the popup matches OB width
/// b) compact state, where popup takes whole screen width
/// Therefore, on trait collection change, re-add the popup and recreate the
/// constraints to make sure the correct ones are used.
- (void)updatePopupAfterTraitCollectionChange {
  if (!self.isOpen) {
    return;
  }
  // Re-add the popup container to break any existing constraints.
  [self.popupContainerView removeFromSuperview];
  [[self.delegate popupParentViewForPresenter:self]
      addSubview:self.popupContainerView];

  // Re-add necessary constraints.
  [self initialLayout];
  [self updatePopupConstraints];
}

- (void)updatePopupConstraints {
  BOOL showRegularLayout =
      ShouldApplyOmniboxPopoutLayout(self.popupContainerView.traitCollection);
  if (_presentationContext == OmniboxPresentationContext::kComposebox) {
    self.bottomConstraintComposeboxRegular.active = showRegularLayout;
    self.bottomConstraintPhone.active = !showRegularLayout;
  } else {
    if (showRegularLayout) {
      self.bottomConstraintPhone.active = !showRegularLayout;
      self.heightConstraintTablet.active = showRegularLayout;
    } else {
      self.bottomConstraintPhone.active = YES;
    }
  }
}

// Sets the additional vertical content inset for the suggestion list.
- (void)setAdditionalVerticalContentInset:
    (UIEdgeInsets)additionalVerticalContentInset {
  [_viewController
      setAdditionalVerticalContentInset:additionalVerticalContentInset];
}

#pragma mark - ToolbarOmniboxConsumer

- (void)setPreferredOmniboxPosition:(ToolbarType)preferredOmniboxPosition {
  _preferredOmniboxPosition = preferredOmniboxPosition;
}

- (void)setIsNTP:(BOOL)isNTP {
  // NO-OP.
}

- (void)steadyStateOmniboxMovedToToolbar:(ToolbarType)toolbarType {
  // NO-OP.
}

- (void)setBottomOmniboxOffsetForPopup:(CGFloat)bottomOmniboxOffset {
  // NO-OP.
}

#pragma mark - Private

/// Layouts the popup when it is just added to the view hierarchy.
- (void)initialLayout {
  [self updatePopupLayer];
  [self updateConstraints];
}

// Updates the popup's view layer.
- (void)updatePopupLayer {
  BOOL showRegularLayout =
      ShouldApplyOmniboxPopoutLayout(self.popupContainerView.traitCollection);

  _popupContainerView.layer.masksToBounds = !showRegularLayout;
  _popupContainerView.layer.cornerRadius = showRegularLayout ? 16 : 0;
  self.viewController.view.layer.cornerRadius = showRegularLayout ? 16 : 0;

  if (showRegularLayout) {
    _popupContainerView.layer.shadowColor = UIColor.blackColor.CGColor;
    _popupContainerView.layer.shadowRadius = 60;
    _popupContainerView.layer.shadowOffset = CGSizeMake(0, 10);
    _popupContainerView.layer.shadowOpacity = 0.2;
    _popupContainerView.backgroundColor =
        [UIColor colorNamed:kPrimaryBackgroundColor];
  } else {
    _popupContainerView.layer.shadowColor = nil;
    _popupContainerView.layer.shadowRadius = 0;
    _popupContainerView.layer.shadowOffset = CGSizeZero;
    _popupContainerView.layer.shadowOpacity = 0;
    _popupContainerView.backgroundColor =
        [self.delegate popupBackgroundColorForPresenter:self];
  }
}

// Updates and activates the constraints based on the popup's current view state
- (void)updateConstraints {
  UIView* popup = self.popupContainerView;

  // Creates the constraints if the view is newly added to the view hierarchy.
  self.heightConstraintTablet = [popup.heightAnchor
      constraintLessThanOrEqualToAnchor:popup.superview.heightAnchor
                             multiplier:1];

  if (_presentationContext == OmniboxPresentationContext::kComposebox) {
    // Constraints the popup bottom to its container superview so composebox for
    // large size class is a completely containerized popup. Otherwise, the
    // iphone fullscreen layout will be used.
    self.bottomConstraintComposeboxRegular.active = NO;
    self.bottomConstraintComposeboxRegular =
        [popup.superview.safeAreaLayoutGuide.bottomAnchor
            constraintEqualToAnchor:popup.bottomAnchor];
    self.bottomConstraintPhone.active = NO;
    self.bottomConstraintPhone = [popup.bottomAnchor
        constraintEqualToAnchor:popup.superview.bottomAnchor];
  } else {
    // Bottom constraints.
    self.bottomConstraintPhone = [popup.bottomAnchor
        constraintEqualToAnchor:popup.superview.bottomAnchor];
  }

  // Top constraints.
  _popupContainerTopConstraint.active = NO;
  if (IsLandscape(popup.window)) {
    _popupContainerTopConstraint = [popup.topAnchor
        constraintEqualToAnchor:[self.delegate popupParentViewForPresenter:self]
                                    .topAnchor];
  } else {
    _popupContainerTopConstraint = [popup.topAnchor
        constraintEqualToAnchor:[self.delegate popupParentViewForPresenter:self]
                                    .safeAreaLayoutGuide.topAnchor];
  }

  [NSLayoutConstraint activateConstraints:@[
    _popupContainerTopConstraint,
    [popup.leadingAnchor constraintEqualToAnchor:popup.superview.leadingAnchor],
    [popup.trailingAnchor
        constraintEqualToAnchor:popup.superview.trailingAnchor],
  ]];
}

- (BOOL)useBottomOmniboxInPopup {
  return _presentationContext == OmniboxPresentationContext::kComposebox &&
         _preferredOmniboxPosition == ToolbarType::kSecondary;
}

@end
