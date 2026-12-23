// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/ui/util/uikit_ui_util.h"

#import <Accelerate/Accelerate.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreImage/CoreImage.h>
#import <Foundation/Foundation.h>
#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>
#import <stddef.h>
#import <stdint.h>

#import <cmath>
#import <string_view>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/check_op.h"
#import "base/functional/bind.h"
#import "base/ios/ios_util.h"
#import "base/location.h"
#import "base/memory/scoped_refptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/not_fatal_until.h"
#import "base/notreached.h"
#import "base/numerics/math_constants.h"
#import "base/task/single_thread_task_runner.h"
#import "base/trace_event/trace_event.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/public/features/system_flags.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/shared/ui/util/rtl_geometry.h"
#import "ios/chrome/common/ui/util/dynamic_type_util.h"
#import "ios/chrome/common/ui/util/ui_util.h"
#import "ui/base/device_form_factor.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/l10n/l10n_util_mac.h"
#import "ui/base/resource/resource_bundle.h"
#import "ui/gfx/scoped_cg_context_save_gstate_mac.h"

namespace {

// Tolerance in points for fractional scale rounding when checking whether a
// keyboard frame spans the screen width and touches the bottom edge.
constexpr CGFloat kKeyboardFrameTolerance = 1.0;

// Minimum screen-space height in points for a software keyboard to be
// considered docked on iPad and Regular x Regular layouts (e.g. unfolded
// foldables). When the software keyboard is collapsed (e.g., with a hardware
// keyboard connected), UIKit still reports a full-width, bottom-anchored frame
// for the shortcut / input accessory bar (~79-150pt), whereas a docked
// keyboard on these layouts is >250pt tall.
constexpr CGFloat kMinDockedLargeKeyboardHeight = 200.0;

// Returns the first responder in the hierarchy of `view`, if any. Unlike
// `GetFirstResponderSubview()`, this also returns a view controller that is
// first responder, as a view controller's root view has it as next responder.
UIResponder* GetFirstResponderViewOrViewController(UIView* view) {
  if (view.isFirstResponder) {
    return view;
  }

  UIResponder* next_responder = view.nextResponder;
  if ([next_responder isKindOfClass:[UIViewController class]] &&
      next_responder.isFirstResponder) {
    return next_responder;
  }

  for (UIView* subview in view.subviews) {
    UIResponder* first_responder =
        GetFirstResponderViewOrViewController(subview);
    if (first_responder) {
      return first_responder;
    }
  }

  return nil;
}

// Maximum scale factor for greyscale images. Limiting output to 1x reduces the
// size of rendered backing stores (e.g., 64-bit half-float IOSurfaces created
// by UIKit for CIImage-backed UIImages).
constexpr CGFloat kMaxGreyImageScale = 1.0;

// Downscales `input_image` from `input_scale` (> `kMaxGreyImageScale`) to
// `kMaxGreyImageScale`. Normalizes non-zero origins, clamps before scaling to
// prevent transparent edge bleeding, and crops to an integral rect so `CICrop`
// does not introduce semi-transparent fractional-pixel borders.
CIImage* DownscaleCIImageToMaxGreyScale(CIImage* input_image,
                                        CGRect input_extent,
                                        CGFloat input_scale) {
  CHECK_GT(input_scale, kMaxGreyImageScale);
  const CGFloat inv_scale = kMaxGreyImageScale / input_scale;
  CGAffineTransform transform =
      CGAffineTransformMakeScale(inv_scale, inv_scale);
  if (!CGPointEqualToPoint(input_extent.origin, CGPointZero)) {
    transform = CGAffineTransformConcat(
        CGAffineTransformMakeTranslation(-input_extent.origin.x,
                                         -input_extent.origin.y),
        transform);
  }
  const CGRect scaled_extent = CGRectMake(
      0, 0,
      std::ceil((input_extent.size.width * kMaxGreyImageScale) / input_scale),
      std::ceil((input_extent.size.height * kMaxGreyImageScale) / input_scale));
  return [[[input_image imageByClampingToExtent]
      imageByApplyingTransform:transform] imageByCroppingToRect:scaled_extent];
}

// Creates a greyscale `UIImage` backed by a `CIColorControls` `CIImage` filter
// graph, downscaling retina inputs to `kMaxGreyImageScale`. Returns nil if the
// filter graph cannot be constructed.
UIImage* GreyImageWithCIFilter(UIImage* image) {
  CIImage* input_image = image.CIImage;
  if (!input_image) {
    CGImageRef cg_image = image.CGImage;
    if (cg_image) {
      input_image = [CIImage imageWithCGImage:cg_image];
    }
  }
  // Empty `UIImage` instances have neither a `CIImage` nor a `CGImage`.
  if (!input_image) {
    return nil;
  }

  const CGRect input_extent = input_image.extent;
  const CGFloat input_scale = image.scale;
  CGFloat output_scale = input_scale;
  if (input_scale > kMaxGreyImageScale && !CGRectIsInfinite(input_extent) &&
      !CGRectIsEmpty(input_extent)) {
    input_image =
        DownscaleCIImageToMaxGreyScale(input_image, input_extent, input_scale);
    output_scale = kMaxGreyImageScale;
  }

  CIFilter* filter = [CIFilter filterWithName:@"CIColorControls"];
  [filter setValue:input_image forKey:kCIInputImageKey];
  [filter setValue:@0.0 forKey:kCIInputSaturationKey];
  CIImage* output_image = filter.outputImage;
  // Fall back to software rendering if `CIColorControls` fails to produce an
  // output image.
  if (!output_image) {
    return nil;
  }

  return [UIImage imageWithCIImage:output_image
                             scale:output_scale
                       orientation:image.imageOrientation];
}

}  // namespace

void SetA11yLabelAndUiAutomationName(
    NSObject<UIAccessibilityIdentification>* element,
    int idsAccessibilityLabel,
    NSString* englishUiAutomationName) {
  [element setAccessibilityLabel:l10n_util::GetNSString(idsAccessibilityLabel)];
  [element setAccessibilityIdentifier:englishUiAutomationName];
}

UIFont* PreferredFontForTextStyle(UIFontTextStyle style,
                                  std::optional<UIFontWeight> weight,
                                  std::optional<CGFloat> max_size) {
  // Fallback to using the simpler method if no weight or max_size was given.
  if (!weight.has_value() && !max_size.has_value()) {
    return [UIFont preferredFontForTextStyle:style];
  }

  if (weight.has_value()) {
    return PreferredFontForTextStyleWithWeight(style, weight.value(), max_size);
  }

  // Return a version of the default font of `style` that can be adjusted
  // automatically by setting adjustsFontForContentSizeCategory, up to
  // `max_size`.
  UITraitCollection* default_traits =
      [UITraitCollection traitCollectionWithPreferredContentSizeCategory:
                             UIContentSizeCategoryLarge];
  UIFont* base_font = [UIFont preferredFontForTextStyle:style
                          compatibleWithTraitCollection:default_traits];
  return [[UIFontMetrics metricsForTextStyle:style]
      scaledFontForFont:base_font
       maximumPointSize:max_size.value()];
}

UIImage* CaptureViewWithOption(UIView* view,
                               CGFloat scale,
                               CaptureViewOption option) {
  UIGraphicsImageRendererFormat* format =
      [UIGraphicsImageRendererFormat preferredFormat];
  format.scale = scale;
  format.opaque = NO;
  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:view.bounds.size
                                             format:format];

  return [renderer imageWithActions:^(UIGraphicsImageRendererContext* context) {
    [view drawViewHierarchyInRect:view.bounds
               afterScreenUpdates:option == kClientSideRendering];
  }];
}

UIImage* CaptureView(UIView* view, CGFloat scale) {
  return CaptureViewWithOption(view, scale, kNoCaptureOption);
}

UIImage* GreyImage(UIImage* image) {
  TRACE_EVENT("ui", "GreyImage");
  DCHECK(image);

  if (IsGreyImageCIFilterEnabled()) {
    static constexpr std::string_view kGreyImageCIFilterSuccessHistogram =
        "IOS.Snapshots.GreyImageCIFilterSuccess";
    UIImage* grey_image = GreyImageWithCIFilter(image);
    base::UmaHistogramBoolean(kGreyImageCIFilterSuccessHistogram,
                              grey_image != nil);
    if (grey_image) {
      return grey_image;
    }
    // Falls back to the software implementation if the hardware filter approach
    // fails for any reason.
  }

  UIGraphicsImageRendererFormat* format =
      [UIGraphicsImageRendererFormat preferredFormat];
  // Grey images are non-retina to improve memory usage.
  format.scale = kMaxGreyImageScale;
  format.opaque = YES;
  CGRect greyImageRect = CGRectMake(0, 0, image.size.width, image.size.height);
  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:greyImageRect.size
                                             format:format];
  return [renderer imageWithActions:^(UIGraphicsImageRendererContext* context) {
    UIBezierPath* background = [UIBezierPath bezierPathWithRect:greyImageRect];
    [UIColor.blackColor set];
    [background fill];

    [image drawInRect:greyImageRect blendMode:kCGBlendModeLuminosity alpha:1.0];
  }];
}

UIImage* NativeReversibleImage(int imageID, BOOL reversible) {
  DCHECK(imageID);
  ui::ResourceBundle& rb = ui::ResourceBundle::GetSharedInstance();
  UIImage* image = rb.GetNativeImageNamed(imageID).ToUIImage();
  return (reversible && UseRTLLayout())
             ? [image imageFlippedForRightToLeftLayoutDirection]
             : image;
}

UIImage* NativeImage(int imageID) {
  return NativeReversibleImage(imageID, NO);
}

UIInterfaceOrientation GetInterfaceOrientation(UIWindow* window) {
  return window.windowScene.effectiveGeometry.interfaceOrientation;
}

UIActivityIndicatorView* GetMediumUIActivityIndicatorView() {
  return [[UIActivityIndicatorView alloc]
      initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleMedium];
}

UIActivityIndicatorView* GetLargeUIActivityIndicatorView() {
  return [[UIActivityIndicatorView alloc]
      initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleLarge];
}

CGFloat CurrentKeyboardHeight(NSValue* keyboardFrameValue) {
  return [keyboardFrameValue CGRectValue].size.height;
}

CGFloat VisibleKeyboardHeightFromNotification(NSNotification* notification,
                                              UIWindow* window) {
  UIScreen* screen = window.windowScene.screen;
  if (!screen) {
    return 0;
  }

  UIScreen* notification_screen =
      base::apple::ObjCCast<UIScreen>(notification.object);
  if (notification_screen && notification_screen != screen) {
    return 0;
  }

  CGRect keyboard_frame = [base::apple::ObjCCast<NSValue>(
      notification.userInfo[UIKeyboardFrameEndUserInfoKey]) CGRectValue];
  if (CGRectIsEmpty(keyboard_frame)) {
    return 0;
  }

  // Ignore floating or undocked keyboards (e.g., on iPad), which do not occupy
  // the bottom edge of the screen.
  CGRect screen_bounds = screen.coordinateSpace.bounds;
  if (CGRectGetWidth(keyboard_frame) <
          CGRectGetWidth(screen_bounds) - kKeyboardFrameTolerance ||
      CGRectGetMaxY(keyboard_frame) <
          CGRectGetMaxY(screen_bounds) - kKeyboardFrameTolerance) {
    return 0;
  }

  // Ignore input-accessory-only bars on iPad and Regular x Regular layouts when
  // the software keyboard is collapsed.
  const bool is_large_layout =
      window.traitCollection.userInterfaceIdiom == UIUserInterfaceIdiomPad ||
      IsRegularXRegularSizeClass(window.traitCollection);
  if (is_large_layout &&
      CGRectGetHeight(keyboard_frame) < kMinDockedLargeKeyboardHeight) {
    return 0;
  }

  CGRect keyboard_frame_in_window =
      [screen.coordinateSpace convertRect:keyboard_frame
                        toCoordinateSpace:window.coordinateSpace];

  return CGRectGetHeight(
      CGRectIntersection(keyboard_frame_in_window, window.bounds));
}

UIImage* ImageWithColor(UIColor* color) {
  CGRect rect = CGRectMake(0, 0, 1, 1);
  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:rect.size];
  return [renderer imageWithActions:^(UIGraphicsImageRendererContext* context) {
    [color setFill];
    [context fillRect:rect];
  }];
}

UIImage* CircularImageFromImage(UIImage* image, CGFloat width) {
  CGRect frame =
      CGRectMakeAlignedAndCenteredAt(width / 2.0, width / 2.0, width);

  UIGraphicsImageRendererFormat* format =
      [UIGraphicsImageRendererFormat preferredFormat];
  format.opaque = NO;

  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:frame.size format:format];
  return
      [renderer imageWithActions:^(UIGraphicsImageRendererContext* UIContext) {
        CGContextRef context = UIContext.CGContext;
        CGContextBeginPath(context);
        CGContextAddEllipseInRect(context, frame);
        CGContextClosePath(context);
        CGContextClip(context);

        CGFloat scaleX = frame.size.width / image.size.width;
        CGFloat scaleY = frame.size.height / image.size.height;
        CGFloat scale = std::max(scaleX, scaleY);
        CGContextScaleCTM(context, scale, scale);

        [image
            drawInRect:CGRectMake(0, 0, image.size.width, image.size.height)];
      }];
}

UIImage* ImageWithCornerRadius(UIImage* image, CGFloat cornerRadius) {
  CGRect rect = CGRectMake(0, 0, image.size.width, image.size.height);

  UIGraphicsImageRenderer* renderer =
      [[UIGraphicsImageRenderer alloc] initWithSize:rect.size];

  UIImage* roundedImage = [renderer
      imageWithActions:^(UIGraphicsImageRendererContext* rendererContext) {
        UIBezierPath* path =
            [UIBezierPath bezierPathWithRoundedRect:rect
                                       cornerRadius:cornerRadius];
        [path addClip];
        [image drawInRect:rect];
      }];
  return roundedImage;
}

bool IsPortrait(UIWindow* window) {
  UIInterfaceOrientation orient = GetInterfaceOrientation(window);
  return UIInterfaceOrientationIsPortrait(orient) ||
         orient == UIInterfaceOrientationUnknown;
}

bool IsLandscape(UIWindow* window) {
  return UIInterfaceOrientationIsLandscape(GetInterfaceOrientation(window));
}

bool IsWindowedMode(UIWindow* window) {
  if (!window) {
    return false;
  }
  UIWindowScene* scene = window.windowScene;
  if (!scene) {
    return false;
  }
  return !CGRectEqualToRect(window.bounds, scene.screen.bounds);
}

bool CanShowTabStrip(UITraitCollection* traitCollection) {
  return IsRegularXRegularSizeClass(traitCollection);
}

bool CanShowTabStrip(id<UITraitEnvironment> environment) {
  return CanShowTabStrip(environment.traitCollection);
}

bool IsIPhoneLandscape(id<UITraitEnvironment> environment) {
  return IsIPhoneLandscape(environment.traitCollection);
}

bool IsIPhoneLandscape(UITraitCollection* trait_collection) {
  return IsCompactHeight(trait_collection);
}

bool IsCompactWidth(id<UITraitEnvironment> environment) {
  return IsCompactWidth(environment.traitCollection);
}

bool IsCompactWidth(UITraitCollection* traitCollection) {
  return traitCollection.horizontalSizeClass == UIUserInterfaceSizeClassCompact;
}

bool IsCompactHeight(id<UITraitEnvironment> environment) {
  return IsCompactHeight(environment.traitCollection);
}

bool IsCompactHeight(UITraitCollection* traitCollection) {
  return traitCollection.verticalSizeClass == UIUserInterfaceSizeClassCompact;
}

bool ShouldShowCompactToolbar(id<UITraitEnvironment> environment) {
  return ShouldShowCompactToolbar(environment.traitCollection);
}

bool ShouldShowCompactToolbar(UITraitCollection* traitCollection) {
  return !IsRegularXRegularSizeClass(traitCollection);
}

bool IsSplitToolbarMode(id<UITraitEnvironment> environment) {
  return IsSplitToolbarMode(environment.traitCollection);
}

bool IsSplitToolbarMode(UITraitCollection* traitCollection) {
  return IsCompactWidth(traitCollection) && !IsCompactHeight(traitCollection);
}

UIView* GetFirstResponderSubview(UIView* view) {
  if ([view isFirstResponder]) {
    return view;
  }

  for (UIView* subview in [view subviews]) {
    UIView* firstResponder = GetFirstResponderSubview(subview);
    if (firstResponder) {
      return firstResponder;
    }
  }

  return nil;
}

UIView* GetFirstResponderView() {
  DCHECK(NSThread.isMainThread);
  return GetFirstResponderSubview(GetAnyKeyWindow());
}

UIResponder* GetFirstResponderInWindowScene(UIWindowScene* windowScene) {
  DCHECK(NSThread.isMainThread);
  if (!windowScene) {
    return nil;
  }

  // First checking the key window for this window scene.
  UIResponder* responder =
      GetFirstResponderViewOrViewController(windowScene.keyWindow);
  if (responder) {
    return responder;
  }

  for (UIWindow* window in windowScene.windows) {
    if (window.keyWindow) {
      continue;
    }
    responder = GetFirstResponderViewOrViewController(window);
    if (responder) {
      return responder;
    }
  }

  return nil;
}

// Trigger a haptic vibration for the user selecting an action. This is a no-op
// for devices that do not support it.
void TriggerHapticFeedbackForImpact(UIImpactFeedbackStyle impactStyle) {
  // Although Apple documentation claims that UIFeedbackGenerator and its
  // concrete subclasses are available on iOS 10+, they are not really
  // available on an app whose deployment target is iOS 10.0 (iOS 10.1+ are
  // okay) and Chrome will fail at dynamic link time and instantly crash.
  // NSClassFromString() checks if Objective-C run-time has the class before
  // using it.
  Class generatorClass = NSClassFromString(@"UIImpactFeedbackGenerator");
  if (generatorClass) {
    UIImpactFeedbackGenerator* generator =
        [[generatorClass alloc] initWithStyle:impactStyle];
    [generator impactOccurred];
  }
}

// Trigger a haptic vibration for the change in selection. This is a no-op for
// devices that do not support it.
void TriggerHapticFeedbackForSelectionChange() {
  // Although Apple documentation claims that UIFeedbackGenerator and its
  // concrete subclasses are available on iOS 10+, they are not really
  // available on an app whose deployment target is iOS 10.0 (iOS 10.1+ are
  // okay) and Chrome will fail at dynamic link time and instantly crash.
  // NSClassFromString() checks if Objective-C run-time has the class before
  // using it.
  Class generatorClass = NSClassFromString(@"UISelectionFeedbackGenerator");
  if (generatorClass) {
    UISelectionFeedbackGenerator* generator = [[generatorClass alloc] init];
    [generator selectionChanged];
  }
}

// Trigger a haptic vibration for a notification. This is a no-op for devices
// that do not support it.
void TriggerHapticFeedbackForNotification(UINotificationFeedbackType type) {
  // Although Apple documentation claims that UIFeedbackGenerator and its
  // concrete subclasses are available on iOS 10+, they are not really
  // available on an app whose deployment target is iOS 10.0 (iOS 10.1+ are
  // okay) and Chrome will fail at dynamic link time and instantly crash.
  // NSClassFromString() checks if Objective-C run-time has the class before
  // using it.
  Class generatorClass = NSClassFromString(@"UINotificationFeedbackGenerator");
  if (generatorClass) {
    UINotificationFeedbackGenerator* generator = [[generatorClass alloc] init];
    [generator notificationOccurred:type];
  }
}

NSAttributedString* TextForTabCount(int count, CGFloat font_size) {
  NSString* string;
  if (count <= 0) {
    string = @"0";
  } else if (count > 99) {
    string = @":)";
  } else {
    string = [NSString stringWithFormat:@"%d", count];
  }

  UIFontWeight weight = UIAccessibilityIsBoldTextEnabled() ? UIFontWeightBlack
                                                           : UIFontWeightHeavy;
  UIFont* font = [UIFont systemFontOfSize:font_size weight:weight];
  UIFontDescriptor* descriptor = [font.fontDescriptor
      fontDescriptorWithDesign:UIFontDescriptorSystemDesignRounded];
  font = [UIFont fontWithDescriptor:descriptor size:font_size];

  return [[NSAttributedString alloc] initWithString:string
                                         attributes:@{
                                           NSFontAttributeName : font,
                                           NSKernAttributeName : @(-0.8),
                                         }];
}

NSAttributedString* TextForTabGroupCount(int count, CGFloat font_size) {
  NSString* string;
  if (count <= 0) {
    string = @"";
  } else if (count < 100) {
    string = [NSString stringWithFormat:@"%d", count];
  } else {
    string = @"99+";
  }

  UIFont* font = [UIFont systemFontOfSize:font_size weight:UIFontWeightMedium];
  UIFontDescriptor* descriptor = [font.fontDescriptor
      fontDescriptorWithDesign:UIFontDescriptorSystemDesignRounded];
  font = [UIFont fontWithDescriptor:descriptor size:font_size];

  return
      [[NSAttributedString alloc] initWithString:string
                                      attributes:@{NSFontAttributeName : font}];
}

UIView* ViewHierarchyRootForView(UIView* view) {
  if (view.window) {
    return view.window;
  }

  if (!view.superview) {
    return view;
  }

  return ViewHierarchyRootForView(view.superview);
}

CGFloat RemainingScrollDistanceToTop(UIScrollView* scroll_view) {
  return scroll_view.contentOffset.y + scroll_view.adjustedContentInset.top;
}

CGFloat RemainingScrollDistanceToBottom(UIScrollView* scroll_view) {
  CGFloat scrollable_height = scroll_view.contentSize.height +
                              scroll_view.adjustedContentInset.bottom -
                              scroll_view.bounds.size.height;
  return scrollable_height - scroll_view.contentOffset.y;
}

CGFloat DeviceCornerRadius() {
  UIWindow* window = nil;
  for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
    UIWindowScene* windowScene =
        base::apple::ObjCCastStrict<UIWindowScene>(scene);
    UIWindow* firstWindow = [windowScene.windows firstObject];
    if (firstWindow) {
      window = firstWindow;
      break;
    }
  }

  // Estimated iPhone rounded corners radii.
  if (window.safeAreaInsets.bottom &&
      ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_PHONE) {
    return 50.0;
  }

  // Estimated iPad rounded corners radii.
  if (window.safeAreaInsets.bottom &&
      ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_TABLET) {
    return 18.0;
  }

  // Device has square corners.
  return 0.0;
}

bool IsBottomOmniboxAvailable() {
  return ui::GetDeviceFormFactor() == ui::DEVICE_FORM_FACTOR_PHONE;
}

NSArray<UITrait>* TraitCollectionSetForTraits(NSArray<UITrait>* traits) {
  if (base::FeatureList::IsEnabled(kEnableTraitCollectionRegistration) &&
      traits) {
    return traits;
  }

  static dispatch_once_t once;
  static NSArray<UITrait>* everyUIMutableTrait = nil;
  dispatch_once(&once, ^{
    // This is a list of all the UITraits provided by iOS. This was generated
    // from Apple's documentation on UIMutableTraits and is subject to change
    // with subsequent releases of iOS. See
    // https://developer.apple.com/documentation/uikit/uimutabletraits?language=objc
    NSMutableArray<UITrait>* mutableTraits = [@[
      UITraitAccessibilityContrast.class, UITraitActiveAppearance.class,
      UITraitDisplayGamut.class, UITraitDisplayScale.class,
      UITraitForceTouchCapability.class, UITraitHorizontalSizeClass.class,
      UITraitImageDynamicRange.class, UITraitLayoutDirection.class,
      UITraitLegibilityWeight.class, UITraitPreferredContentSizeCategory.class,
      UITraitSceneCaptureState.class, UITraitToolbarItemPresentationSize.class,
      UITraitTypesettingLanguage.class, UITraitUserInterfaceIdiom.class,
      UITraitUserInterfaceLevel.class, UITraitUserInterfaceStyle.class,
      UITraitVerticalSizeClass.class, UITraitListEnvironment.class
    ] mutableCopy];

    everyUIMutableTrait = [NSArray arrayWithArray:mutableTraits];
  });

  return everyUIMutableTrait;
}

size_t MemoryFootprintForImage(UIImage* image) {
  CGImageRef cgImage = [image CGImage];
  size_t bytesPerRow = CGImageGetBytesPerRow(cgImage);
  size_t height = CGImageGetHeight(cgImage);
  size_t totalBytes = bytesPerRow * height;
  return totalBytes / 1024;
}

void ExecuteWhenTransitionsComplete(ProceduralBlock action,
                                    UIViewController* viewController) {
  CHECK(NSThread.isMainThread, base::NotFatalUntil::M168);
  if (!viewController) {
    return;
  }

  // If there is another transition going on (e.g. dismissal/presentation),
  // postpone the execution of the block to allow it to complete first.
  id<UIViewControllerTransitionCoordinator> transitionCoordinator =
      viewController.transitionCoordinator;
  if (transitionCoordinator) {
    __weak UIViewController* weakViewController = viewController;
    // Captures the task runner now: the completion block can run after the
    // main thread's task runner is torn down, when `GetCurrentDefault()` would
    // crash. Posting to the captured runner then fails without crashing.
    scoped_refptr<base::SingleThreadTaskRunner> taskRunner =
        base::SingleThreadTaskRunner::GetCurrentDefault();
    [transitionCoordinator
        animateAlongsideTransition:nil
                        completion:^(
                            id<UIViewControllerTransitionCoordinatorContext>
                                context) {
                          if (!weakViewController) {
                            return;
                          }
                          // Re-evaluate in the next run loop turn.
                          taskRunner->PostTask(
                              FROM_HERE, base::BindOnce(^{
                                ExecuteWhenTransitionsComplete(
                                    action, weakViewController);
                              }));
                        }];
    return;
  }

  id<ContextMenuTransitionStateProviding> provider = nil;
  if ([viewController
          conformsToProtocol:@protocol(ContextMenuTransitionStateProviding)]) {
    provider = (id<ContextMenuTransitionStateProviding>)viewController;
  }

  if (provider.activeContextMenuAnimator) {
    __weak UIViewController* weakViewController = viewController;
    // Captured before registering the block, for the same reason as above.
    scoped_refptr<base::SingleThreadTaskRunner> taskRunner =
        base::SingleThreadTaskRunner::GetCurrentDefault();
    [provider.activeContextMenuAnimator addCompletion:^{
      if (!weakViewController) {
        return;
      }
      // Re-evaluate in the next run loop turn.
      taskRunner->PostTask(FROM_HERE, base::BindOnce(^{
                             ExecuteWhenTransitionsComplete(action,
                                                            weakViewController);
                           }));
    }];
  } else {
    action();
  }
}
