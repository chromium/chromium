// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TOOLBAR_TAB_GROUP_UI_TAB_GROUP_INDICATOR_CONSUMER_H_
#define IOS_CHROME_BROWSER_TOOLBAR_TAB_GROUP_UI_TAB_GROUP_INDICATOR_CONSUMER_H_

#import <Foundation/Foundation.h>

#import <optional>

#import "components/tab_groups/tab_group_id.h"
#import "ios/chrome/browser/share_kit/model/sharing_state.h"

@class TabGroupColorPalette;
@protocol FacePileProviding;

// TabGroupIndicator Consumer interface.
@protocol TabGroupIndicatorConsumer <NSObject>

// Sets the identifier of the displayed tab group, or `std::nullopt` if no
// group is active.
- (void)setTabGroupID:(std::optional<tab_groups::TabGroupId>)groupID;

// Sets the `groupTitle` and the `tabGroupColorPalette` to be displayed in the
// view.
- (void)setTabGroupTitle:(NSString*)groupTitle
    tabGroupColorPalette:(TabGroupColorPalette*)tabGroupColorPalette;

// Sets whether the group can be shared or not.
- (void)setShareAvailable:(BOOL)shareAvailable;

// Sets the sharing state of a group.
- (void)setSharingState:(tab_groups::SharingState)state;

// Sets the face pile provider to display the share button or the face pile.
- (void)setFacePileProvider:(id<FacePileProviding>)facePileProvider;

@end

#endif  // IOS_CHROME_BROWSER_TOOLBAR_TAB_GROUP_UI_TAB_GROUP_INDICATOR_CONSUMER_H_
