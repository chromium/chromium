// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_CONTENT_SUGGESTIONS_SET_UP_LIST_UI_SET_UP_LIST_SHOW_MORE_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_CONTENT_SUGGESTIONS_SET_UP_LIST_UI_SET_UP_LIST_SHOW_MORE_VIEW_CONTROLLER_H_

#import <UIKit/UIKit.h>

@class SetUpListItemViewData;
@protocol SetUpListTapDelegate;

// View controller to show the entire list of Set Up List elements
@interface SetUpListShowMoreViewController : UIViewController

- (instancetype)initWithItems:(NSArray<SetUpListItemViewData*>*)items
    NS_DESIGNATED_INITIALIZER;
- (instancetype)initWithNibName:(NSString*)nibNameOrNil
                         bundle:(NSBundle*)nibBundleOrNil NS_UNAVAILABLE;
- (instancetype)initWithCoder:(NSCoder*)coder NS_UNAVAILABLE;

// The object that should receive a message when an item or the dismiss button
// is tapped. Must be set before the view loads.
@property(nonatomic, weak) id<SetUpListTapDelegate> tapDelegate;

@end

#endif  // IOS_CHROME_BROWSER_CONTENT_SUGGESTIONS_SET_UP_LIST_UI_SET_UP_LIST_SHOW_MORE_VIEW_CONTROLLER_H_
