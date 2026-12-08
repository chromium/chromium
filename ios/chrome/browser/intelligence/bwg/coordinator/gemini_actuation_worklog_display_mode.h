// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_ACTUATION_WORKLOG_DISPLAY_MODE_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_ACTUATION_WORKLOG_DISPLAY_MODE_H_

#import <Foundation/Foundation.h>

#import "ios/chrome/browser/intelligence/actor/ui/actuation_worklog_view_data.h"

enum class AssistantContainerDetent : NSInteger;

// Returns the actuation worklog display mode corresponding to `detent`. The
// minimized detent only shows the header, the medium detent shows the compact
// worklog, and the large detent shows the header above the conversation.
ActuationWorklogDisplayMode ActuationWorklogDisplayModeForDetent(
    AssistantContainerDetent detent);

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_COORDINATOR_GEMINI_ACTUATION_WORKLOG_DISPLAY_MODE_H_
