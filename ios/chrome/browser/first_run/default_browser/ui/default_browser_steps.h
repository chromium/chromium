// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FIRST_RUN_DEFAULT_BROWSER_UI_DEFAULT_BROWSER_STEPS_H_
#define IOS_CHROME_BROWSER_FIRST_RUN_DEFAULT_BROWSER_UI_DEFAULT_BROWSER_STEPS_H_

#import <Foundation/Foundation.h>

// Returns the localized steps to change the default browser from the iOS
// settings page opened by the Default Browser screen in the FRE. The Set Up
// List reuses that screen, but only when the Default Apps settings are not
// available, so its steps always match Chrome's page.
NSArray<NSString*>* FirstRunDefaultBrowserSteps();

#endif  // IOS_CHROME_BROWSER_FIRST_RUN_DEFAULT_BROWSER_UI_DEFAULT_BROWSER_STEPS_H_
