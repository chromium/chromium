// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_BWG_UI_GEMINI_HEADER_CONFIGURATIONS_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_BWG_UI_GEMINI_HEADER_CONFIGURATIONS_H_

#import <Foundation/Foundation.h>

@class IntelligenceHeaderConfiguration;

enum class AssistantContainerDetent : NSInteger;

// Immutable snapshot of the `IntelligenceHeaderConfiguration` to display at
// each detent of the Gemini container. Pushed as a single bundle so the
// container UI can display the active detent and pre-measure inactive detent
// snap heights locally.
@interface GeminiHeaderConfigurations : NSObject

// Initializes a snapshot with non-nil configurations for all three container
// detents.
- (instancetype)
    initWithMinimizedConfiguration:
        (IntelligenceHeaderConfiguration*)minimizedConfiguration
               mediumConfiguration:
                   (IntelligenceHeaderConfiguration*)mediumConfiguration
                largeConfiguration:
                    (IntelligenceHeaderConfiguration*)largeConfiguration
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

// Returns the non-nil header configuration to display at `detent`.
- (IntelligenceHeaderConfiguration*)configurationForDetent:
    (AssistantContainerDetent)detent;

@end

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_BWG_UI_GEMINI_HEADER_CONFIGURATIONS_H_
