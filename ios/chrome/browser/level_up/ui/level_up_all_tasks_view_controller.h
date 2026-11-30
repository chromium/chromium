// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_LEVEL_UP_UI_LEVEL_UP_ALL_TASKS_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_LEVEL_UP_UI_LEVEL_UP_ALL_TASKS_VIEW_CONTROLLER_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/browser/level_up/ui/level_up_all_tasks_consumer.h"

@class LevelUpAllTasksViewController;
@class LevelUpTask;

// Delegate protocol for All Tasks view controller actions.
@protocol LevelUpAllTasksViewControllerDelegate <NSObject>

// Called when the user taps an individual task row on the All Tasks screen.
- (void)levelUpAllTasksViewController:(LevelUpAllTasksViewController*)controller
                           didTapTask:(LevelUpTask*)task;

@end

// View controller displaying all level-up tasks grouped by category cards.
@interface LevelUpAllTasksViewController
    : UIViewController <LevelUpAllTasksConsumer>

// The delegate for this view controller.
@property(nonatomic, weak) id<LevelUpAllTasksViewControllerDelegate> delegate;

@end

#endif  // IOS_CHROME_BROWSER_LEVEL_UP_UI_LEVEL_UP_ALL_TASKS_VIEW_CONTROLLER_H_
