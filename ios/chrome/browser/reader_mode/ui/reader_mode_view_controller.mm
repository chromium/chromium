// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/reader_mode/ui/reader_mode_view_controller.h"

#import "components/web_distiller/core/mojom/distilled_page_prefs.mojom.h"
#import "ios/chrome/browser/keyboard/ui_bundled/UIKeyCommand+Chrome.h"
#import "ios/chrome/browser/overscroll_actions/ui_bundled/overscroll_actions_controller.h"
#import "ios/chrome/browser/reader_mode/ui/constants.h"
#import "ios/chrome/browser/reader_mode/ui/reader_mode_mutator.h"
#import "ios/chrome/browser/shared/public/commands/reader_mode_commands.h"
#import "ios/chrome/common/ui/animations/radial_wipe_animation.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"

namespace {

// Start point (top center in unit coordinate space) for the radial wipe
// reveal/dismiss animation.
constexpr CGPoint kRadialWipeStartPoint = {0.5, 0.0};

}  // namespace

@interface ReaderModeViewController ()

@end

@implementation ReaderModeViewController {
  UIView* _contentView;
  RadialWipeAnimation* _radialWipeAnimation;
  OverscrollActionsController* _overscrollActionsController;
}

#pragma mark - UIViewController

- (void)viewDidLoad {
  [super viewDidLoad];
  self.view.translatesAutoresizingMaskIntoConstraints = NO;
  self.view.accessibilityIdentifier = kReaderModeViewAccessibilityIdentifier;

  __weak __typeof(self) weakSelf = self;
  id handler = ^(id<UITraitEnvironment> traitEnvironment,
                 UITraitCollection* previousCollection) {
    [weakSelf updateTheme];
  };
  [self registerForTraitChanges:@[ UITraitUserInterfaceStyle.class ]
                    withHandler:handler];
}

- (void)viewWillAppear:(BOOL)animated {
  [super viewWillAppear:animated];
  [self updateTheme];
}

#pragma mark - Public

- (void)animateIn {
  if (!_contentView) {
    [self.delegate readerModeViewControllerAnimationDidComplete:self];
    return;
  }
  [self.view setNeedsLayout];
  [self.view layoutIfNeeded];
  [self startRadialWipeAnimationWithType:RadialWipeAnimationType::kRevealTarget
                              completion:nil];
}

- (void)animateOutWithCompletion:(ProceduralBlock)completion {
  [self invalidateOverscrollActions];
  if (!_contentView) {
    if (completion) {
      completion();
    }
    return;
  }
  [self startRadialWipeAnimationWithType:RadialWipeAnimationType::kHideTarget
                              completion:completion];
}

- (void)invalidateOverscrollActions {
  [_overscrollActionsController invalidate];
  _overscrollActionsController = nil;
}

#pragma mark - ReaderModeConsumer

- (void)removeContentView {
  if (_contentView) {
    [self invalidateOverscrollActions];
    _contentView.hidden = YES;
    [_contentView removeFromSuperview];
  }
}

- (void)setContentView:(UIView*)contentView
          webViewProxy:(id<CRWWebViewProxy>)webViewProxy
       overscrollStyle:(OverscrollStyle)overscrollStyle {
  CHECK(contentView);
  // Removes the current content view if necessary.
  [self removeContentView];
  // Adds the new content view.
  _contentView = contentView;
  _contentView.translatesAutoresizingMaskIntoConstraints = NO;
  [self.view addSubview:_contentView];
  _contentView.hidden = NO;
  AddSameConstraints(self.view, _contentView);
  _overscrollActionsController =
      [[OverscrollActionsController alloc] initWithWebViewProxy:webViewProxy];
  _overscrollActionsController.delegate = self.overscrollDelegate;
  [_overscrollActionsController setStyle:overscrollStyle];
}

#pragma mark - Private

- (void)updateTheme {
  if (self.traitCollection.userInterfaceStyle == UIUserInterfaceStyleDark) {
    [self.mutator setDefaultTheme:web_distiller::mojom::Theme::kDark];
  } else {
    [self.mutator setDefaultTheme:web_distiller::mojom::Theme::kLight];
  }
}

// Restores user interaction in `self.view`, frees `_radialWipeAnimation`, and
// notifies the delegate or `completion` handler.
- (void)radialWipeAnimationDidComplete:(RadialWipeAnimation*)animation
                            completion:(ProceduralBlock)completion {
  if (!animation || animation != _radialWipeAnimation) {
    return;
  }
  self.view.userInteractionEnabled = YES;
  RadialWipeAnimationType animationType = _radialWipeAnimation.type;
  _radialWipeAnimation = nil;
  if (animationType == RadialWipeAnimationType::kRevealTarget) {
    [self.delegate readerModeViewControllerAnimationDidComplete:self];
    [self becomeFirstResponder];
  }
  if (completion) {
    completion();
  }
}

// Configures and launches a radial wipe animation with `type` and invokes
// `completion` once finished.
- (void)startRadialWipeAnimationWithType:(RadialWipeAnimationType)type
                              completion:(ProceduralBlock)completion {
  RadialWipeAnimation* animation =
      [[RadialWipeAnimation alloc] initWithWindow:self.view
                                      targetViews:@[ _contentView ]];
  animation.type = type;
  animation.startPoint = kRadialWipeStartPoint;
  _radialWipeAnimation = animation;
  self.view.userInteractionEnabled = NO;
  __weak __typeof(self) weakSelf = self;
  __weak RadialWipeAnimation* weakAnimation = animation;
  [animation animateWithCompletion:^{
    [weakSelf radialWipeAnimationDidComplete:weakAnimation
                                  completion:completion];
  }];
}

#pragma mark - UIResponder

// To always be able to register key commands via -keyCommands, the VC must be
// able to become first responder.
- (BOOL)canBecomeFirstResponder {
  return YES;
}

- (NSArray*)keyCommands {
  return @[ UIKeyCommand.cr_close ];
}

#pragma mark - KeyCommandActions

- (void)keyCommand_close {
  [self.readerModeHandler hideReaderMode];
}

@end
