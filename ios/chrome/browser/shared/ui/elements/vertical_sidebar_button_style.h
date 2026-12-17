// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_UI_ELEMENTS_VERTICAL_SIDEBAR_BUTTON_STYLE_H_
#define IOS_CHROME_BROWSER_SHARED_UI_ELEMENTS_VERTICAL_SIDEBAR_BUTTON_STYLE_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/shared/ui/symbols/symbols.h"

// Style of the buttons in a `VerticalSidebarView`, shared by the sidebars so
// that they all look like the system vertical bar.

// Size of the buttons, as the system vertical bar's items.
inline constexpr CGFloat kVerticalSidebarButtonSize = 38;

// Point size of the buttons' symbols, for `SymbolWithPointSize()`. The system
// vertical bar draws its symbols at the body text size (17pt) in the large
// symbol scale, which is this size in `SymbolWithPointSize()`'s medium scale.
inline constexpr CGFloat kVerticalSidebarSymbolPointSize = 22;

// Font size of the tab count shown in a tab grid button's square symbol.
inline constexpr CGFloat kVerticalSidebarTabCountFontSize = 14;

// Returns the color of an enabled button's symbol: black, or white in dark
// mode.
UIColor* VerticalSidebarSymbolColor();

// Returns the color of a disabled button's symbol.
UIColor* VerticalSidebarDisabledSymbolColor();

// Returns a plain button showing `symbol` at `kVerticalSidebarSymbolPointSize`,
// sized `kVerticalSidebarButtonSize` square, with the symbol colored by the
// button's enabled state. It doesn't change its look while pressed, as the
// sidebar's interactive glass pill shows the press feedback.
UIButton* CreateVerticalSidebarButton(Symbol symbol);

#endif  // IOS_CHROME_BROWSER_SHARED_UI_ELEMENTS_VERTICAL_SIDEBAR_BUTTON_STYLE_H_
