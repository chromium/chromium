// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_UI_GEMINI_HEADER_CONFIGURATIONS_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_UI_GEMINI_HEADER_CONFIGURATIONS_H_

#import <Foundation/Foundation.h>

enum class AssistantContainerDetent : NSInteger;
@class IntelligenceHeaderConfiguration;

// Immutable snapshot of the `IntelligenceHeaderConfiguration` to display at
// each detent of the Gemini container. Pushed as a single bundle so the
// container UI can display the active detent and pre-measure inactive detent
// snap heights locally.
@interface GeminiHeaderConfigurations : NSObject

// Initializes a snapshot with the configurations for the three container
// detents. A `nil` configuration hides the header at that detent.
- (instancetype)
    initWithMinimizedConfiguration:
        (IntelligenceHeaderConfiguration*)minimizedConfiguration
               mediumConfiguration:
                   (IntelligenceHeaderConfiguration*)mediumConfiguration
                largeConfiguration:
                    (IntelligenceHeaderConfiguration*)largeConfiguration
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

// Returns the header configuration to display at `detent`, or `nil` if the
// header should be hidden at that detent.
- (IntelligenceHeaderConfiguration*)configurationForDetent:
    (AssistantContainerDetent)detent;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_UI_GEMINI_HEADER_CONFIGURATIONS_H_
