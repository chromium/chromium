// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_HEADER_MENU_ITEM_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_HEADER_MENU_ITEM_H_

#import <Foundation/Foundation.h>

namespace ios::provider {
enum class GeminiHeaderMenuIdentifier;
enum class GeminiHeaderMenuItemState;
}  // namespace ios::provider

// Metadata for a provider-supplied item in the Gemini conversation header
// overflow menu.
@interface GeminiHeaderMenuItem : NSObject

// The identifier for this menu item.
@property(nonatomic, assign, readonly)
    ios::provider::GeminiHeaderMenuIdentifier identifier;

// Localized display title, including its current state when applicable.
@property(nonatomic, copy, readonly) NSString* title;

// Current state for this menu item, or `kNone` if it has none.
@property(nonatomic, assign, readonly)
    ios::provider::GeminiHeaderMenuItemState itemState;

// Designated initializer.
- (instancetype)
    initWithIdentifier:(ios::provider::GeminiHeaderMenuIdentifier)identifier
                 title:(NSString*)title
             itemState:(ios::provider::GeminiHeaderMenuItemState)itemState
    NS_DESIGNATED_INITIALIZER;

// Convenience initializer defaulting `itemState` to `kNone`.
- (instancetype)initWithIdentifier:
                    (ios::provider::GeminiHeaderMenuIdentifier)identifier
                             title:(NSString*)title;

- (instancetype)init NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_MODEL_GEMINI_HEADER_MENU_ITEM_H_
