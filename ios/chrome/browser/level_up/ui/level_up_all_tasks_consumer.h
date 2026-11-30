// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_LEVEL_UP_UI_LEVEL_UP_ALL_TASKS_CONSUMER_H_
#define IOS_CHROME_BROWSER_LEVEL_UP_UI_LEVEL_UP_ALL_TASKS_CONSUMER_H_

#import <Foundation/Foundation.h>

@class LevelUpCategory;

// Consumer for the Level Up "All tasks" page.
@protocol LevelUpAllTasksConsumer <NSObject>

// Sets the category card of the "All tasks" page.
- (void)setCategory:(LevelUpCategory*)category;

@end

#endif  // IOS_CHROME_BROWSER_LEVEL_UP_UI_LEVEL_UP_ALL_TASKS_CONSUMER_H_
