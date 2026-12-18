// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTUATION_WORKLOG_CONSTANTS_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTUATION_WORKLOG_CONSTANTS_H_

#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>

#import "ios/chrome/browser/intelligence/ui/intelligence_ui_constants.h"

// Accessibility identifier for the actuation header close button.
inline constexpr NSString* const
    kActuationHeaderCloseButtonAccessibilityIdentifier =
        @"ActuationHeaderCloseButtonAccessibilityIdentifier";

// Accessibility identifier for the actuation header pause button.
inline constexpr NSString* const
    kActuationHeaderPauseButtonAccessibilityIdentifier =
        @"ActuationHeaderPauseButtonAccessibilityIdentifier";

// Identifier of the actuation header item stopping the task.
inline constexpr NSString* const kActuationHeaderCloseItemIdentifier =
    @"ActuationHeaderCloseItemIdentifier";

// Identifier of the actuation header item pausing the task.
inline constexpr NSString* const kActuationHeaderPauseItemIdentifier =
    @"ActuationHeaderPauseItemIdentifier";

// Accessibility identifier for the actuation header view button.
inline constexpr NSString* const
    kActuationHeaderViewButtonAccessibilityIdentifier =
        @"ActuationHeaderViewButtonAccessibilityIdentifier";

// Identifier of the actuation header item revealing the pending intervention.
inline constexpr NSString* const kActuationHeaderViewItemIdentifier =
    @"ActuationHeaderViewItemIdentifier";

// Accessibility identifier for the actuation header button triggering an action
// of the pending intervention.
inline constexpr NSString* const
    kActuationHeaderInterventionActionButtonAccessibilityIdentifier =
        @"ActuationHeaderInterventionActionButtonAccessibilityIdentifier";

// Identifier of the actuation header item triggering an action of the pending
// intervention from the minimized header, which hides the intervention.
inline constexpr NSString* const
    kActuationHeaderInterventionActionItemIdentifier =
        @"ActuationHeaderInterventionActionItemIdentifier";

// Accessibility identifier for the compact worklog view.
inline constexpr NSString* const kCompactWorklogAccessibilityIdentifier =
    @"CompactWorklogAccessibilityIdentifier";

// Accessibility identifier for the actuation intervention card view.
inline constexpr NSString* const
    kActuationInterventionCardAccessibilityIdentifier =
        @"ActuationInterventionCardAccessibilityIdentifier";

// Accessibility identifier for the stack holding the intervention buttons.
inline constexpr NSString* const
    kActuationInterventionButtonStackAccessibilityIdentifier =
        @"ActuationInterventionButtonStackAccessibilityIdentifier";

// Accessibility identifier for the input plate of the intervention.
inline constexpr NSString* const
    kActuationInterventionInputPlateAccessibilityIdentifier =
        @"ActuationInterventionInputPlateAccessibilityIdentifier";

// Accessibility identifier for the text field of the actor input plate.
inline constexpr NSString* const
    kActorInputPlateTextFieldAccessibilityIdentifier =
        @"ActorInputPlateTextFieldAccessibilityIdentifier";

// Accessibility identifier for the send button of the actor input plate.
inline constexpr NSString* const
    kActorInputPlateSendButtonAccessibilityIdentifier =
        @"ActorInputPlateSendButtonAccessibilityIdentifier";

// Returns the accessibility identifier of the button displaying the action at
// `index` of `ActuationInterventionData.actions`.
NSString* ActuationInterventionActionButtonAccessibilityIdentifier(
    NSUInteger index);

// TODO(crbug.com/553535673): Remove C++ namespace for UI constants.
namespace intelligence::actor {

// Standard spacing constants for worklog UI elements.
inline constexpr CGFloat kSpacingTiny = kIntelligenceSpacingTiny;
inline constexpr CGFloat kSpacingSmall = kIntelligenceSpacingSmall;
inline constexpr CGFloat kSpacingMedium = kIntelligenceSpacingMedium;
inline constexpr CGFloat kSpacingLarge = kIntelligenceSpacingLarge;

// Layout dimension for the timeline gutter/connector lines.
inline constexpr CGFloat kTimelineGutterWidth =
    kIntelligenceHeaderLeadingIconContainerWidth;

// Size of the largest indicators centered in the timeline gutter.
inline constexpr CGFloat kTimelineLargeIndicatorSize = 32.0;

// Leading inset of the header and compact worklog, so that the large
// indicators' leading edge aligns with the content's `kSpacingLarge` margin.
inline constexpr CGFloat kTimelineLeadingInset =
    kSpacingLarge - (kTimelineGutterWidth - kTimelineLargeIndicatorSize) / 2.0;

// The fixed layout height of the actor tool chip view.
inline constexpr CGFloat kToolChipHeight = 32.0;

}  // namespace intelligence::actor

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTUATION_WORKLOG_CONSTANTS_H_
