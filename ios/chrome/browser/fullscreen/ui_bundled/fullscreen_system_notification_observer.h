// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FULLSCREEN_UI_BUNDLED_FULLSCREEN_SYSTEM_NOTIFICATION_OBSERVER_H_
#define IOS_CHROME_BROWSER_FULLSCREEN_UI_BUNDLED_FULLSCREEN_SYSTEM_NOTIFICATION_OBSERVER_H_

#import <UIKit/UIKit.h>

class FullscreenController;
class LegacyFullscreenMediator;

// Legacy helper that used to listen for system notifications on behalf of the
// legacy `FullscreenController`. It is now inert: system notifications are
// handled by `FullscreenMediator`.
// TODO(crbug.com/490126971): Remove along with `FullscreenController`.
@interface FullscreenSystemNotificationObserver : NSObject

// Designated initializer that updates `controller` and `mediator` for system
// notifications.
- (nullable instancetype)
    initWithController:(nonnull FullscreenController*)controller
              mediator:(nonnull LegacyFullscreenMediator*)mediator
    NS_DESIGNATED_INITIALIZER;
- (nullable instancetype)init NS_UNAVAILABLE;

// Stops observing notifications.
- (void)disconnect;

@end

#endif  // IOS_CHROME_BROWSER_FULLSCREEN_UI_BUNDLED_FULLSCREEN_SYSTEM_NOTIFICATION_OBSERVER_H_
