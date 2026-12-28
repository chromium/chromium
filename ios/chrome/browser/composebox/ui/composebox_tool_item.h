// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_COMPOSEBOX_UI_COMPOSEBOX_TOOL_ITEM_H_
#define IOS_CHROME_BROWSER_COMPOSEBOX_UI_COMPOSEBOX_TOOL_ITEM_H_

#import <UIKit/UIKit.h>

#import "third_party/omnibox_proto/tool_mode.pb.h"

// A read-only, displayable tool item of the composebox. Items are built by the
// input state manager and rebuilt on every input state change.
// TODO(crbug.com/584254458): Populate in ComposeboxInputStateManager and
// consume in the composebox menus and input plate.
@interface ComposeboxToolItem : NSObject

// The tool mode this item represents.
@property(nonatomic, readonly) omnibox::ToolMode toolMode;
// The localized label of the tool in the menu.
@property(nonatomic, readonly, copy) NSString* title;
// The optional localized subtitle of the tool in the menu.
@property(nonatomic, readonly, copy) NSString* subtitle;
// The localized label of the tool on the input plate pill button.
@property(nonatomic, readonly, copy) NSString* chipLabel;
// The optional localized placeholder hint text when the tool is active.
@property(nonatomic, readonly, copy) NSString* hintText;
// The localized accessibility label for removing the active tool chip.
@property(nonatomic, readonly, copy) NSString* removeAccessibilityLabel;
// The accessibility identifier for this tool item in the plus menu.
@property(nonatomic, readonly, copy) NSString* menuAccessibilityIdentifier;
// The accessibility identifier for this tool item on the input plate button.
@property(nonatomic, readonly, copy) NSString* buttonAccessibilityIdentifier;
// The icon of the tool.
@property(nonatomic, readonly, strong) UIImage* icon;
// Whether the tool is the active one.
@property(nonatomic, readonly, getter=isSelected) BOOL selected;
// Whether the tool is allowed but cannot be picked in the current state.
@property(nonatomic, readonly, getter=isDisabled) BOOL disabled;
// Whether the tool is shown on the top-level menu in the split `More options`
// menu layout.
@property(nonatomic, readonly, getter=isPrimaryMenuTool) BOOL primaryMenuTool;

// Initializes a tool item with the given `toolMode`, display strings, `icon`,
// active selection state (`selected`), availability (`disabled`), and menu
// placement (`primaryMenuTool`). Defaults `chipLabel` to `title` when `nil` or
// empty.
- (instancetype)initWithToolMode:(omnibox::ToolMode)toolMode
                           title:(NSString*)title
                        subtitle:(NSString*)subtitle
                       chipLabel:(NSString*)chipLabel
                        hintText:(NSString*)hintText
        removeAccessibilityLabel:(NSString*)removeAccessibilityLabel
                            icon:(UIImage*)icon
                        selected:(BOOL)selected
                        disabled:(BOOL)disabled
                 primaryMenuTool:(BOOL)primaryMenuTool
    NS_DESIGNATED_INITIALIZER;
- (instancetype)init NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_COMPOSEBOX_UI_COMPOSEBOX_TOOL_ITEM_H_
