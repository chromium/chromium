// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_BADGES_UI_BUNDLED_BADGE_VIEW_VISIBILITY_DELEGATE_H_
#define IOS_CHROME_BROWSER_BADGES_UI_BUNDLED_BADGE_VIEW_VISIBILITY_DELEGATE_H_

#import <Foundation/Foundation.h>

// TODO(crbug.com/569998074): Remove when migration is complete.
// Observer notified when the shared pill background behind the badge view
// switches between highlighted (blue gradient) and non-highlighted (neutral
// overlay or hidden pill background) so adaptable icons keep sufficient
// foreground contrast.
@protocol BadgePillBackgroundObserving <NSObject>

// Updates whether the shared pill background is currently visible and
// highlighted (`NO` when neutral or hidden).
- (void)badgePillBackgroundDidChangeHighlighted:(BOOL)highlighted;

@end

// A delegate for the badge view visibility.
@protocol BadgeViewVisibilityDelegate

// TODO(crbug.com/569998074): Remove when migration is complete.
// Observer notified when the shared pill background switches between
// highlighted and non-highlighted. Assigning a new observer immediately pushes
// the current highlight state when a shared pill background is in use.
@property(nonatomic, weak) id<BadgePillBackgroundObserving>
    pillBackgroundObserver;

// Show/hide the badge view, preserving its pill-highlight requirement.
- (void)setBadgeViewHidden:(BOOL)hidden;

// TODO(crbug.com/569998074): Remove when migration is complete.
// Shows or hides the badge view and updates whether its displayed badges
// require a highlighted pill background.
- (void)setBadgeViewHidden:(BOOL)hidden
    requiresHighlightedPill:(BOOL)requiresHighlightedPill;

@end

#endif  // IOS_CHROME_BROWSER_BADGES_UI_BUNDLED_BADGE_VIEW_VISIBILITY_DELEGATE_H_
