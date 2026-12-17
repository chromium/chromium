// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_factory.h"

#import "components/strings/grit/components_strings.h"
#import "ios/chrome/browser/shared/public/features/features.h"
#import "ios/chrome/browser/shared/ui/symbols/symbols.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_button_visibility.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_buttons_utils.h"
#import "ios/chrome/browser/toolbar/ui/buttons/toolbar_tab_grid_badge_button.h"
#import "ios/chrome/browser/toolbar/ui/toolbar_constants.h"
#import "ios/chrome/common/ui/util/constraints_ui_util.h"
#import "ios/chrome/grit/ios_strings.h"
#import "ui/base/l10n/l10n_util.h"

namespace {
// Point size for toolbar button symbols.
constexpr CGFloat kSymbolPointSize = 23.0;
}  // namespace

@implementation ToolbarButtonFactory {
  BOOL _incognito;
  // Point size of the symbols of the buttons it makes.
  CGFloat _symbolPointSize;
}

- (instancetype)initWithIncognito:(BOOL)incognito
                  symbolPointSize:(CGFloat)symbolPointSize {
  if ((self = [super init])) {
    _incognito = incognito;
    _symbolPointSize = symbolPointSize;
  }
  return self;
}

- (instancetype)initWithIncognito:(BOOL)incognito {
  return [self initWithIncognito:incognito symbolPointSize:kSymbolPointSize];
}

- (ToolbarButton*)makeBackButton {
  ToolbarButton* button = [self toolbarButtonForSymbol:SymbolBack];
  button.visibilityMask = ToolbarButtonVisibility::kRegularRegular;
  button.accessibilityIdentifier = kToolbarBackButtonIdentifier;
  button.accessibilityLabel = l10n_util::GetNSString(IDS_ACCNAME_BACK);
  button.accessibilityHint =
      l10n_util::GetNSString(IDS_IOS_TOOLBAR_ACCESSIBILITY_HINT_BACK);
  return button;
}

- (ToolbarButton*)makeForwardButton {
  ToolbarButton* button = [self toolbarButtonForSymbol:SymbolForward];
  button.visibilityMask = ToolbarButtonVisibility::kRegularRegular;
  button.accessibilityIdentifier = kToolbarForwardButtonIdentifier;
  button.accessibilityLabel = l10n_util::GetNSString(IDS_ACCNAME_FORWARD);
  button.accessibilityHint =
      l10n_util::GetNSString(IDS_IOS_TOOLBAR_ACCESSIBILITY_HINT_FORWARD);
  return button;
}

- (ToolbarButton*)makeReloadButton {
  ToolbarButton* button = [self toolbarButtonForSymbol:SymbolArrowClockWise];
  button.visibilityMask = ToolbarButtonVisibility::kWideLayout;
  button.accessibilityIdentifier = kToolbarReloadButtonIdentifier;
  button.accessibilityLabel = l10n_util::GetNSString(IDS_IOS_ACCNAME_RELOAD);
  return button;
}

- (ToolbarButton*)makeStopButton {
  ToolbarButton* button = [self toolbarButtonForSymbol:SymbolXMark];
  button.visibilityMask = ToolbarButtonVisibility::kWideLayout;
  button.accessibilityIdentifier = kToolbarStopButtonIdentifier;
  button.accessibilityLabel = l10n_util::GetNSString(IDS_IOS_ACCNAME_STOP);
  return button;
}

- (ToolbarButton*)makeShareButton {
  CGFloat pointSize = _symbolPointSize;
  // Shift the button up 2px by adding 4px of padding at the bottom.
  UIImage* (^imageLoader)(void) = ^UIImage* {
    UIImage* image = SymbolWithPointSize(SymbolShare, pointSize);
    CGSize newSize = CGSizeMake(image.size.width, image.size.height + 4);

    UIGraphicsImageRendererFormat* format =
        [UIGraphicsImageRendererFormat preferredFormat];
    format.opaque = NO;
    format.scale = image.scale;
    UIGraphicsImageRenderer* renderer =
        [[UIGraphicsImageRenderer alloc] initWithSize:newSize format:format];

    UIImage* newImage = [renderer
        imageWithActions:^(UIGraphicsImageRendererContext* rendererContext) {
          [image
              drawInRect:CGRectMake(0, 0, image.size.width, image.size.height)];
        }];

    return [newImage imageWithRenderingMode:UIImageRenderingModeAlwaysTemplate];
  };

  ToolbarButton* button =
      [[ToolbarButton alloc] initWithImageLoader:imageLoader
                                       incognito:_incognito];
  button.geminiHandler = self.geminiHandler;
  button.visibilityMask = IsGlassToolbarEnabled()
                              ? ToolbarButtonVisibility::kCompactHeight
                              : ToolbarButtonVisibility::kWideLayout;
  button.accessibilityIdentifier = kToolbarShareButtonIdentifier;
  button.accessibilityLabel = l10n_util::GetNSString(IDS_IOS_TOOLS_MENU_SHARE);
  return button;
}

- (ToolbarTabGridBadgeButton*)makeTabGridButton {
  ToolbarTabGridBadgeButton* button =
      [[ToolbarTabGridBadgeButton alloc] initWithImageLoader:nil
                                                   incognito:_incognito];
  button.geminiHandler = self.geminiHandler;
  button.visibilityMask = ToolbarButtonVisibility::kRegularRegular;
  button.accessibilityIdentifier = kToolbarTabGridButtonIdentifier;
  button.accessibilityHint =
      l10n_util::GetNSString(IDS_IOS_TOOLBAR_ACCESSIBILITY_HINT_TAB_GRID);
  return button;
}

- (ToolbarButton*)makeToolsMenuButton {
  ToolbarButton* button = [self toolbarButtonForSymbol:SymbolMenu];
  button.visibilityMask = ToolbarButtonVisibility::kAlways;
  button.accessibilityIdentifier = kToolbarToolsMenuButtonIdentifier;
  button.accessibilityLabel = l10n_util::GetNSString(IDS_IOS_TOOLBAR_SETTINGS);
  return button;
}

- (ToolbarButton*)makeAssistantButton {
#if BUILDFLAG(IOS_USE_BRANDED_ASSETS)
  Symbol symbol = SymbolGeminiBrandedLogo;
#else
  Symbol symbol = SymbolGeminiNonBrandedLogo;
#endif
  ToolbarButton* button = [self toolbarButtonForSymbol:symbol];
  button.visibilityMask = ToolbarButtonVisibility::kRegularRegular;
  button.accessibilityIdentifier = kToolbarAssistantButtonIdentifier;
  button.accessibilityLabel =
      l10n_util::GetNSString(IDS_IOS_APP_BAR_ASK_GEMINI);
  return button;
}

- (ToolbarButton*)makeNewTabButton {
  ToolbarButton* button = [self toolbarButtonForSymbol:SymbolPlus];
  button.visibilityMask = ToolbarButtonVisibility::kAlways;
  button.accessibilityIdentifier = kToolbarOpenNewTabButtonIdentifier;
  button.accessibilityLabel =
      l10n_util::GetNSString(_incognito ? IDS_IOS_TOOLBAR_OPEN_NEW_TAB_INCOGNITO
                                        : IDS_IOS_TOOLBAR_OPEN_NEW_TAB);
  button.accessibilityHint =
      l10n_util::GetNSString(IDS_IOS_TOOLBAR_ACCESSIBILITY_HINT_NEW_TAB);
  return button;
}

#pragma mark - Private

// Returns a toolbar button with the given symbol.
- (ToolbarButton*)toolbarButtonForSymbol:(Symbol)symbol {
  CGFloat pointSize = _symbolPointSize;
  ToolbarButton* button = [[ToolbarButton alloc]
      initWithImageLoader:^UIImage* {
        return SymbolWithPointSize(symbol, pointSize);
      }
                incognito:_incognito];
  button.geminiHandler = self.geminiHandler;
  return button;
}

@end
