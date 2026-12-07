// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTOR_CLOSE_TAB_CONFIRMATION_ALERT_H_
#define IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTOR_CLOSE_TAB_CONFIRMATION_ALERT_H_

#import <UIKit/UIKit.h>

#import "base/ios/block_types.h"

// Returns an alert asking the user to confirm closing a tab that an actor task
// is actuating. `confirm_action` runs if the user confirms; nothing runs if
// they cancel. This function only creates and returns the alert controller;
// calling code is responsible for presenting it.
UIAlertController* CreateActorCloseTabConfirmationAlert(
    ProceduralBlock confirm_action);

#endif  // IOS_CHROME_BROWSER_INTELLIGENCE_ACTOR_UI_ACTOR_CLOSE_TAB_CONFIRMATION_ALERT_H_
