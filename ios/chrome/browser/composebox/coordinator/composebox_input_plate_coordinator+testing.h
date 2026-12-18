// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_INPUT_PLATE_COORDINATOR_TESTING_H_
#define IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_INPUT_PLATE_COORDINATOR_TESTING_H_

#import "ios/chrome/browser/composebox/coordinator/composebox_input_plate_coordinator.h"
#import "ios/chrome/browser/omnibox/ui/omnibox_focus_delegate.h"
#import "ios/public/provider/chrome/browser/voice_search/voice_search_coordinator_delegate.h"

@class ComposeboxInputPlateMediator;
@class OmniboxCoordinator;

// Testing category exposing private collaborators and delegate methods of
// `ComposeboxInputPlateCoordinator`.
@interface ComposeboxInputPlateCoordinator (
    Testing) <OmniboxFocusDelegate, VoiceSearchCoordinatorDelegate>

- (void)setOmniboxCoordinatorForTesting:(OmniboxCoordinator*)omniboxCoordinator;
- (void)setMediatorForTesting:(ComposeboxInputPlateMediator*)mediator;
- (void)setVoiceSearchCoordinatorForTesting:
    (ChromeCoordinator*)voiceSearchCoordinator;

@end

#endif  // IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_INPUT_PLATE_COORDINATOR_TESTING_H_
