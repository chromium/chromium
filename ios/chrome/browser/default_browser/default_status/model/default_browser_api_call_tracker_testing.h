// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_STATUS_MODEL_DEFAULT_BROWSER_API_CALL_TRACKER_TESTING_H_
#define IOS_CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_STATUS_MODEL_DEFAULT_BROWSER_API_CALL_TRACKER_TESTING_H_

#import "build/build_config.h"

#if !BUILDFLAG(IS_IOS_MACCATALYST)
#import <UIKit/UIKit.h>

#import "ios/chrome/browser/default_browser/default_status/model/default_browser_api_call_tracker.h"

// Converts the `status` and `error` returned by `UIApplication`'s default
// status API into a `DefaultBrowserAPISystemResult`. Per UIKit's contract, a
// definite `status` (`UIApplicationCategoryDefaultStatusIsDefault` or
// `UIApplicationCategoryDefaultStatusNotDefault`) is treated as a valid answer,
// and `error` is inspected only when `status` is not definite.
DefaultBrowserAPISystemResult ConvertSystemAPIOutcomeForTesting(
    UIApplicationCategoryDefaultStatus status,
    NSError* error) API_AVAILABLE(ios(18.2));
#endif  // !BUILDFLAG(IS_IOS_MACCATALYST)

#endif  // IOS_CHROME_BROWSER_DEFAULT_BROWSER_DEFAULT_STATUS_MODEL_DEFAULT_BROWSER_API_CALL_TRACKER_TESTING_H_
