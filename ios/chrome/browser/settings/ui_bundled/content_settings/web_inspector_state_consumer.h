// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_CONTENT_SETTINGS_WEB_INSPECTOR_STATE_CONSUMER_H_
#define IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_CONTENT_SETTINGS_WEB_INSPECTOR_STATE_CONSUMER_H_

#import <UIKit/UIKit.h>

// Consumer protocol for the screen allowing the user to choose whether to
// enable Web Inspector support.
@protocol WebInspectorStateConsumer

// Sets whether Web Inspector is enabled and whether the setting is managed by
// enterprise policy.
- (void)setWebInspectorEnabled:(BOOL)enabled
               managedByPolicy:(BOOL)managedByPolicy;

@end

#endif  // IOS_CHROME_BROWSER_SETTINGS_UI_BUNDLED_CONTENT_SETTINGS_WEB_INSPECTOR_STATE_CONSUMER_H_
