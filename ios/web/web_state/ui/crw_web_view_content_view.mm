// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/web_state/ui/crw_web_view_content_view.h"

#import <cmath>
#import <limits>
#import <optional>

#import "base/check.h"
#import "base/feature_list.h"
#import "base/functional/bind.h"
#import "base/notreached.h"
#import "base/strings/sys_string_conversions.h"
#import "base/time/time.h"
#import "base/timer/timer.h"
#import "ios/web/common/crw_viewport_controller.h"
#import "ios/web/common/crw_web_view_resizing_type.h"
#import "ios/web/public/content_type_util.h"
#import "ios/web/public/web_client.h"

namespace {

// Feature flag to enable the strict bounds check for WKWebView viewport insets.
BASE_FEATURE(kCRWWebViewContentViewLayoutFix, base::FEATURE_ENABLED_BY_DEFAULT);

// Helper function to replicate WebKit's validation logic for a single inset.
// WebKit casts `frame.size` and insets to 32-bit floats and considers the
// viewport valid if the unobscured size is not empty (> 0), or if the inset
// itself is empty.
BOOL IsInsetValidForFrame(UIEdgeInsets inset, CGSize frameSize) {
  float insetWidth = static_cast<float>(inset.left + inset.right);
  float insetHeight = static_cast<float>(inset.top + inset.bottom);
  BOOL insetEmpty = insetWidth <= 0 || insetHeight <= 0;
  if (insetEmpty) {
    return YES;
  }

  float frameWidth = static_cast<float>(frameSize.width);
  float frameHeight = static_cast<float>(frameSize.height);

  BOOL unobscuredEmpty =
      (frameWidth - insetWidth) <= 0 || (frameHeight - insetHeight) <= 0;
  return !unobscuredEmpty;
}

// Helper function to check if the frame is large enough for both min/max
// insets.
BOOL IsFrameLargeEnoughToApplyViewportInsets(CGSize frameSize,
                                             UIEdgeInsets minInset,
                                             UIEdgeInsets maxInset) {
  if (!IsInsetValidForFrame(maxInset, frameSize)) {
    return NO;
  }
  return IsInsetValidForFrame(minInset, frameSize);
}

// Returns `contentInsets` reduced by `maxInsets` (excluding bottom) to simulate
// toolbar collapse visually for PDFs without changing the web view frame.
UIEdgeInsets AdjustedPdfContentInsets(UIEdgeInsets contentInsets,
                                      UIEdgeInsets maxInsets) {
  UIEdgeInsets adjusted = contentInsets;
  adjusted.top -= maxInsets.top;
  adjusted.left -= maxInsets.left;
  adjusted.right -= maxInsets.right;
  return adjusted;
}

// Background color RGB values for the content view which is displayed when the
// `_webView` is offset from the screen due to user interaction. Displaying this
// background color is handled by UIWebView but not WKWebView, so it needs to be
// set in CRWWebViewContentView to support both. The color value matches that
// used by UIWebView.
const CGFloat kBackgroundRGBComponents[] = {0.75f, 0.74f, 0.76f};

// Trailing delay used to coalesce `UIAccessibilityLayoutChangedNotification`
// until `contentInset` updates stop.
constexpr base::TimeDelta kAccessibilityLayoutNotificationDelay =
    base::Milliseconds(150);

// Tolerance (in points) for treating `_scrollView.contentOffset.y` as pinned
// at the top inset edge `-oldInsets.top`.
constexpr CGFloat kTopScrollOffsetTolerance = 0.1;

}  // namespace

@implementation CRWWebViewContentView {
  std::optional<UIEdgeInsets> _minViewportInset;
  std::optional<UIEdgeInsets> _maxViewportInset;
  BOOL _hasPendingViewportInsets;
  // Bounds size at the last viewport insets notification. Rotation can change
  // the size without changing the insets (e.g. on iPad).
  std::optional<CGSize> _lastViewportInsetsBoundsSize;
  BOOL _usesObscuredInsets;
  std::string _mimeTypeString;
  // Coalesces `UIAccessibilityLayoutChangedNotification` across per-frame
  // viewport inset updates.
  base::OneShotTimer _accessibilityNotificationTimer;
}
@synthesize contentOffset = _contentOffset;
@synthesize contentInset = _contentInset;
@synthesize obscuredInsets = _obscuredInsets;
@synthesize scrollView = _scrollView;
@synthesize shouldUseViewContentInset = _shouldUseViewContentInset;
@synthesize viewportEdgesAffectedBySafeArea = _viewportEdgesAffectedBySafeArea;
@synthesize viewportInsets = _viewportInsets;
@synthesize webView = _webView;
@synthesize fullscreenState = _fullscreenState;
@synthesize webViewResizingType = _webViewResizingType;
@synthesize mimeType = _mimeType;

- (instancetype)initWithWebView:(UIView<CRWViewportController>*)webView
                     scrollView:(UIScrollView*)scrollView
                fullscreenState:(CrFullscreenState)fullscreenState {
  self = [super initWithFrame:CGRectZero];
  if (self) {
    DCHECK(webView);
    DCHECK(scrollView);
    DCHECK([scrollView isDescendantOfView:webView]);
    _webView = webView;
    _scrollView = scrollView;
    _fullscreenState = fullscreenState;
    // Explicitly expose `_webView` as the accessibility element so VoiceOver
    // queries this view's overridden `-accessibilityFrame`.
    self.accessibilityElements = @[ _webView ];
    // Default resizing value.
    if (@available(iOS 26, *)) {
      _webViewResizingType = WebViewResizingType::kContentInset;
    } else {
      _webViewResizingType = WebViewResizingType::kFrame;
    }
  }
  return self;
}

- (void)setMimeType:(NSString*)mimeType {
  if (_mimeType != mimeType && ![_mimeType isEqualToString:mimeType]) {
    _mimeType = mimeType;
    _mimeTypeString = base::SysNSStringToUTF8(mimeType);
    [self setNeedsLayout];
    if (_usesObscuredInsets) {
      // Force a re-evaluation of obscuredInsets now that the MIME type is
      // known.
      UIEdgeInsets currentInsets = _obscuredInsets;
      _obscuredInsets = UIEdgeInsetsZero;
      [self setObscuredInsets:currentInsets];
    }
  }
}

- (instancetype)initForTesting {
  return [super initWithFrame:CGRectZero];
}

- (instancetype)initWithCoder:(NSCoder*)decoder {
  NOTREACHED();
}

- (instancetype)initWithFrame:(CGRect)frame {
  NOTREACHED();
}

- (void)dealloc {
  _accessibilityNotificationTimer.Stop();
}

- (void)willMoveToWindow:(UIWindow*)newWindow {
  [super willMoveToWindow:newWindow];
  if (!newWindow) {
    _accessibilityNotificationTimer.Stop();
  }
}

- (void)didMoveToSuperview {
  [super didMoveToSuperview];
  if (self.superview) {
    self.autoresizingMask =
        UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    [self addSubview:_webView];
    self.backgroundColor = [UIColor colorWithRed:kBackgroundRGBComponents[0]
                                           green:kBackgroundRGBComponents[1]
                                            blue:kBackgroundRGBComponents[2]
                                           alpha:1.0];
  }
}

- (BOOL)becomeFirstResponder {
  return [_webView becomeFirstResponder];
}

- (void)updateFullscreenState:(CrFullscreenState)fullscreenState {
  _fullscreenState = fullscreenState;
}

- (void)setViewportFitCover:(BOOL)viewportFitCover {
  if (_viewportFitCover == viewportFitCover) {
    return;
  }
  _viewportFitCover = viewportFitCover;
  [self reapplySafeAreaDependentInsets];
}

- (void)safeAreaInsetsDidChange {
  [super safeAreaInsetsDidChange];
  [self reapplySafeAreaDependentInsets];
}

// Re-applies cached viewport and obscured insets when `safeAreaInsets` or
// `viewportFitCover` changes.
- (void)reapplySafeAreaDependentInsets {
  if (_minViewportInset && _maxViewportInset) {
    [self setMinimumViewportInset:*_minViewportInset
             maximumViewportInset:*_maxViewportInset];
  }
  if (_usesObscuredInsets) {
    UIEdgeInsets obscuredInsets = self.obscuredInsets;
    [UIView performWithoutAnimation:^{
      self.obscuredInsets = obscuredInsets;
    }];
  }
}

// Returns `insets` with horizontal edges expanded to at least `safeAreaInsets`,
// unless `viewportFitCover` is YES.
- (UIEdgeInsets)adjustInsetsForSafeArea:(UIEdgeInsets)insets {
  if (self.viewportFitCover) {
    return insets;
  }
  UIEdgeInsets safeAreaInsets = self.safeAreaInsets;
  insets.left = std::max(insets.left, safeAreaInsets.left);
  insets.right = std::max(insets.right, safeAreaInsets.right);
  return insets;
}

- (void)layoutSubviews {
  [super layoutSubviews];
  switch (self.webViewResizingType) {
    case WebViewResizingType::kContentInset: {
      if (!_minViewportInset || !_maxViewportInset) {
        break;
      }
      BOOL boundsSizeChanged =
          _lastViewportInsetsBoundsSize &&
          !CGSizeEqualToSize(*_lastViewportInsetsBoundsSize, self.bounds.size);
      if (_hasPendingViewportInsets || boundsSizeChanged) {
        [self setMinimumViewportInset:*_minViewportInset
                 maximumViewportInset:*_maxViewportInset];
      }
      break;
    }
    case WebViewResizingType::kFrame:
      if (!_usesObscuredInsets) {
        break;
      }
      if (web::IsContentTypePdf(_mimeTypeString)) {
        if (_maxViewportInset) {
          UIEdgeInsets maxInsets = *_maxViewportInset;
          maxInsets.bottom = 0;
          _webView.frame = UIEdgeInsetsInsetRect(self.bounds, maxInsets);
        }
      } else {
        UIEdgeInsets contentInsets =
            [self adjustInsetsForSafeArea:_obscuredInsets];
        _webView.frame = UIEdgeInsetsInsetRect(self.bounds, contentInsets);
      }
      break;
  }
}

- (void)viewportInsetsDidChangeWithMinInset:(UIEdgeInsets)minInset
                                   maxInset:(UIEdgeInsets)maxInset {
}

- (void)scheduleAccessibilityLayoutChangedNotification {
  if (!self.window) {
    return;
  }
  // Restarts the delay on every call so per-frame inset updates post a single
  // notification once they stop.
  _accessibilityNotificationTimer.Start(
      FROM_HERE, kAccessibilityLayoutNotificationDelay,
      base::BindOnce(&UIAccessibilityPostNotification,
                     UIAccessibilityLayoutChangedNotification, nil));
}

#pragma mark - UIAccessibility

// Returns the visible inset region in screen coordinates so VoiceOver orders
// toolbars ahead of scrolled web content when `contentInset` is used.
- (CGRect)accessibilityFrame {
  if (!_webView) {
    return [super accessibilityFrame];
  }
  CGRect visibleFrame =
      UIEdgeInsetsInsetRect(_webView.frame, _scrollView.contentInset);
  if (CGRectIsEmpty(visibleFrame)) {
    return CGRectZero;
  }
  return UIAccessibilityConvertFrameToScreenCoordinates(visibleFrame, self);
}

#pragma mark Layout

- (void)setContentOffset:(CGPoint)contentOffset {
  if (CGPointEqualToPoint(_contentOffset, contentOffset)) {
    return;
  }
  _contentOffset = contentOffset;
  [self setNeedsLayout];
}

- (UIEdgeInsets)contentInset {
  return self.shouldUseViewContentInset ? [_scrollView contentInset]
                                        : _contentInset;
}

- (void)setContentInset:(UIEdgeInsets)contentInset {
  UIEdgeInsets oldInsets = self.contentInset;
  CGFloat delta = std::fabs(oldInsets.top - contentInset.top) +
                  std::fabs(oldInsets.left - contentInset.left) +
                  std::fabs(oldInsets.bottom - contentInset.bottom) +
                  std::fabs(oldInsets.right - contentInset.right);
  if (delta <= std::numeric_limits<CGFloat>::epsilon()) {
    return;
  }
  _contentInset = contentInset;
  if (self.shouldUseViewContentInset) {
    [_scrollView setContentInset:contentInset];
    [self scheduleAccessibilityLayoutChangedNotification];
  }
}

- (void)setObscuredInsets:(UIEdgeInsets)obscuredInsets {
  WebViewResizingType resizingType = self.webViewResizingType;
  // In `kContentInset` mode, record opt-in even for zero insets (before any
  // early return) so later `safeAreaInsets` or `viewportFitCover` updates still
  // re-apply horizontal safe area insets.
  if (!UIEdgeInsetsEqualToEdgeInsets(obscuredInsets, UIEdgeInsetsZero) ||
      resizingType == WebViewResizingType::kContentInset) {
    _usesObscuredInsets = YES;
  }
  BOOL insetsEqual =
      UIEdgeInsetsEqualToEdgeInsets(_obscuredInsets, obscuredInsets);

  UIEdgeInsets contentInsets = [self adjustInsetsForSafeArea:obscuredInsets];

  BOOL appliedInsetsEqual = YES;
  switch (resizingType) {
    case WebViewResizingType::kContentInset: {
      // Preserve any larger bottom content inset set by external callers (such
      // as for the virtual keyboard) so toolbar inset updates do not clobber
      // it. Note that this must check against `_obscuredInsets.bottom` (the
      // previous toolbar inset) rather than `obscuredInsets.bottom`, otherwise
      // the inset would never shrink when collapsing toolbars on scroll.
      if (_scrollView.contentInset.bottom > _obscuredInsets.bottom) {
        contentInsets.bottom =
            std::max(contentInsets.bottom, _scrollView.contentInset.bottom);
      }
      appliedInsetsEqual =
          UIEdgeInsetsEqualToEdgeInsets(_scrollView.contentInset,
                                        contentInsets) &&
          UIEdgeInsetsEqualToEdgeInsets(
              _scrollView.verticalScrollIndicatorInsets, contentInsets) &&
          UIEdgeInsetsEqualToEdgeInsets(
              _scrollView.horizontalScrollIndicatorInsets, contentInsets);
      break;
    }
    case WebViewResizingType::kFrame:
      if (!_usesObscuredInsets) {
        break;
      }
      if (web::IsContentTypePdf(_mimeTypeString)) {
        if (_maxViewportInset) {
          appliedInsetsEqual = UIEdgeInsetsEqualToEdgeInsets(
              _scrollView.contentInset,
              AdjustedPdfContentInsets(contentInsets, *_maxViewportInset));
        }
      } else {
        appliedInsetsEqual = CGRectEqualToRect(
            _webView.frame, UIEdgeInsetsInsetRect(self.bounds, contentInsets));
      }
      break;
  }
  if (insetsEqual && appliedInsetsEqual) {
    return;
  }
  switch (resizingType) {
    case WebViewResizingType::kContentInset: {
      _scrollView.contentInsetAdjustmentBehavior =
          UIScrollViewContentInsetAdjustmentNever;
      // Disable automatic indicator inset adjustment so UIKit uses
      // `contentInsets` directly for all four edges without double-counting
      // `adjustedContentInset`.
      _scrollView.automaticallyAdjustsScrollIndicatorInsets = NO;
      UIEdgeInsets oldInsets = _scrollView.contentInset;
      _scrollView.contentInset = contentInsets;
      _scrollView.verticalScrollIndicatorInsets = contentInsets;
      _scrollView.horizontalScrollIndicatorInsets = contentInsets;
      // Keep non-PDF pages pinned to the top edge when the top inset changes
      // while scrolled to the top (PDFs manage their own offset).
      CGFloat topDelta = contentInsets.top - oldInsets.top;
      if (!web::IsContentTypePdf(_mimeTypeString) && topDelta != 0) {
        CGPoint offset = _scrollView.contentOffset;
        if (std::fabs(offset.y - (-oldInsets.top)) <
            kTopScrollOffsetTolerance) {
          offset.y = -contentInsets.top;
          _scrollView.contentOffset = offset;
        }
      }
      if (@available(iOS 26, *)) {
        _webView.obscuredContentInsets = obscuredInsets;
      }
      _obscuredInsets = obscuredInsets;
      if (!UIEdgeInsetsEqualToEdgeInsets(oldInsets, contentInsets)) {
        [self scheduleAccessibilityLayoutChangedNotification];
      }
      break;
    }
    case WebViewResizingType::kFrame: {
      if (!_usesObscuredInsets) {
        break;
      }
      if (web::IsContentTypePdf(_mimeTypeString)) {
        _obscuredInsets = obscuredInsets;
        if (_maxViewportInset) {
          _scrollView.contentInsetAdjustmentBehavior =
              UIScrollViewContentInsetAdjustmentNever;

          // Keep the WKWebView frame constant during scroll. Resizing the frame
          // dynamically breaks scroll momentum in PDFs. We do not change the
          // frame here, but rather rely on layoutSubviews and
          // setMinimumViewportInset.
          UIEdgeInsets pdfInsets =
              AdjustedPdfContentInsets(contentInsets, *_maxViewportInset);
          if (!UIEdgeInsetsEqualToEdgeInsets(_scrollView.contentInset,
                                             pdfInsets)) {
            _scrollView.contentInset = pdfInsets;
            [self scheduleAccessibilityLayoutChangedNotification];
          }
        }
        break;
      }

      // Update the scroll offset to account for the changing frame.
      CGPoint offset = _scrollView.contentOffset;
      if (offset.y > 0) {
        CGFloat topDelta = obscuredInsets.top - _obscuredInsets.top;
        offset.y = std::max<CGFloat>(0, offset.y + topDelta);
        _scrollView.contentOffset = offset;
      }
      // Update the frame.
      _webView.frame = UIEdgeInsetsInsetRect(self.bounds, contentInsets);
      _obscuredInsets = obscuredInsets;
      break;
    }
  }
}

- (void)setMinimumViewportInset:(UIEdgeInsets)minInset
           maximumViewportInset:(UIEdgeInsets)maxInset {
  _minViewportInset = minInset;
  _maxViewportInset = maxInset;

  UIEdgeInsets effectiveMinInset = [self adjustInsetsForSafeArea:minInset];
  UIEdgeInsets effectiveMaxInset = [self adjustInsetsForSafeArea:maxInset];

  switch (self.webViewResizingType) {
    case WebViewResizingType::kContentInset: {
      BOOL isFrameLargeEnough;
      if (base::FeatureList::IsEnabled(kCRWWebViewContentViewLayoutFix)) {
        isFrameLargeEnough = IsFrameLargeEnoughToApplyViewportInsets(
            _webView.frame.size, effectiveMinInset, effectiveMaxInset);
      } else {
        isFrameLargeEnough = !CGRectIsEmpty(
            UIEdgeInsetsInsetRect(_webView.bounds, effectiveMaxInset));
      }

      // Only apply the viewport insets if the web view's frame is large enough
      // to accommodate them.
      if (_webView.window && isFrameLargeEnough) {
        _hasPendingViewportInsets = NO;
        BOOL insetsUnchanged =
            UIEdgeInsetsEqualToEdgeInsets(_webView.minimumViewportInset,
                                          effectiveMinInset) &&
            UIEdgeInsetsEqualToEdgeInsets(_webView.maximumViewportInset,
                                          effectiveMaxInset);
        CGSize boundsSize = self.bounds.size;
        BOOL boundsSizeUnchanged =
            _lastViewportInsetsBoundsSize &&
            CGSizeEqualToSize(*_lastViewportInsetsBoundsSize, boundsSize);
        if (insetsUnchanged && boundsSizeUnchanged) {
          break;
        }
        if (!insetsUnchanged) {
          [_webView setMinimumViewportInset:effectiveMinInset
                       maximumViewportInset:effectiveMaxInset];
        }
        _lastViewportInsetsBoundsSize = boundsSize;
        [self viewportInsetsDidChangeWithMinInset:effectiveMinInset
                                         maxInset:effectiveMaxInset];
        [_webView setNeedsLayout];
      } else {
        _hasPendingViewportInsets = YES;
      }
      break;
    }
    case WebViewResizingType::kFrame: {
      if (web::IsContentTypePdf(_mimeTypeString) && _usesObscuredInsets) {
        // Inset the frame by maxInsets to prevent covering the page indicator
        // badge underneath the top toolbar.
        UIEdgeInsets maxInsetsForFrame = maxInset;
        maxInsetsForFrame.bottom = 0;
        _webView.frame = UIEdgeInsetsInsetRect(self.bounds, maxInsetsForFrame);

        _scrollView.contentInsetAdjustmentBehavior =
            UIScrollViewContentInsetAdjustmentNever;
        UIEdgeInsets contentInsets =
            [self adjustInsetsForSafeArea:_obscuredInsets];
        UIEdgeInsets pdfInsets =
            AdjustedPdfContentInsets(contentInsets, maxInset);
        if (!UIEdgeInsetsEqualToEdgeInsets(_scrollView.contentInset,
                                           pdfInsets)) {
          _scrollView.contentInset = pdfInsets;
          [self scheduleAccessibilityLayoutChangedNotification];
        }
      }

      // Do not pass the min/max viewport insets to the underlying web view if
      // we are resizing its frame. Since these insets are relative to the frame
      // and we cannot report negative insets, there is no way to properly
      // report the minimum insets. See http://crbug.com/40944174#comment17. We
      // do, however, cache the maxInset so it can be used to lock the frame
      // size for the iOS 18 PDF scroll momentum workaround.
      break;
    }
  }
}

- (void)setShouldUseViewContentInset:(BOOL)shouldUseViewContentInset {
  if (_shouldUseViewContentInset != shouldUseViewContentInset) {
    UIEdgeInsets oldContentInset = self.contentInset;
    self.contentInset = UIEdgeInsetsZero;
    _shouldUseViewContentInset = shouldUseViewContentInset;
    self.contentInset = oldContentInset;
  }
}

#pragma mark - CRWViewportAdjusting

// TODO(crbug.com/40123534): Implement.
- (void)updateMinViewportInsets:(UIEdgeInsets)minInsets
              maxViewportInsets:(UIEdgeInsets)maxInsets {
}

@end
