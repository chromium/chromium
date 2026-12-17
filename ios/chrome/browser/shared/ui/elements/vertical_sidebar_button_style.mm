// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/ui/elements/vertical_sidebar_button_style.h"

#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/common/ui/colors/semantic_color_names.h"

namespace {

// Opacity of a disabled button's symbol. On a light pill's glass, it gives the
// design's disabled gray (#BFBFBF).
constexpr CGFloat kDisabledSymbolAlpha = 0.22;

}  // namespace

UIColor* VerticalSidebarSymbolColor() {
  return [UIColor colorNamed:kSolidBlackColor];
}

UIColor* VerticalSidebarDisabledSymbolColor() {
  return [VerticalSidebarSymbolColor()
      colorWithAlphaComponent:kDisabledSymbolAlpha];
}

UIButton* CreateVerticalSidebarButton(Symbol symbol) {
  // The sidebar's pill already draws the glass background, so the button only
  // draws its glyph.
  UIButtonConfiguration* configuration =
      [UIButtonConfiguration plainButtonConfiguration];
  configuration.image =
      SymbolWithPointSize(symbol, kVerticalSidebarSymbolPointSize);
  configuration.contentInsets = NSDirectionalEdgeInsetsZero;
  configuration.baseForegroundColor = VerticalSidebarSymbolColor();
  UIButton* button = [UIButton buttonWithConfiguration:configuration
                                         primaryAction:nil];
  __block bool was_enabled = true;
  __block bool was_highlighted = false;
  button.configurationUpdateHandler = ^(UIButton* updated_button) {
    bool enabled = updated_button.enabled;
    bool highlighted = updated_button.highlighted;
    if (enabled == was_enabled && highlighted == was_highlighted) {
      return;
    }
    was_enabled = enabled;
    was_highlighted = highlighted;
    UIButtonConfiguration* updated_configuration = updated_button.configuration;
    if (!enabled) {
      // `plainButtonConfiguration` ignores `baseForegroundColor` when disabled
      // and falls back to `tertiaryLabelColor`.
      updated_configuration.imageColorTransformer = ^UIColor*(UIColor*) {
        return VerticalSidebarDisabledSymbolColor();
      };
    } else if (highlighted) {
      // Keep the enabled color while pressed: the sidebar's interactive glass
      // pill shows the press feedback.
      updated_configuration.imageColorTransformer = ^UIColor*(UIColor*) {
        return VerticalSidebarSymbolColor();
      };
    } else {
      updated_configuration.imageColorTransformer = nil;
    }
    updated_button.configuration = updated_configuration;
  };
  button.translatesAutoresizingMaskIntoConstraints = NO;
  [NSLayoutConstraint activateConstraints:@[
    [button.widthAnchor constraintEqualToConstant:kVerticalSidebarButtonSize],
    [button.heightAnchor constraintEqualToConstant:kVerticalSidebarButtonSize],
  ]];
  return button;
}
