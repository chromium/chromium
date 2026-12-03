// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_PASSWORDS_PASSWORD_BREACH_UI_PASSWORD_PROTECTION_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_PASSWORDS_PASSWORD_BREACH_UI_PASSWORD_PROTECTION_VIEW_CONTROLLER_H_

#import "ios/chrome/common/ui/confirmation_alert/confirmation_alert_view_controller.h"

@class ButtonStackConfiguration;

@interface PasswordProtectionViewController : ConfirmationAlertViewController

// Initializes the view controller with saved-password warning strings.
- (instancetype)initForSavedPasswordWarning NS_DESIGNATED_INITIALIZER;

// Initializes the view controller with enterprise warning strings.
- (instancetype)initForEnterpriseWarning NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;
- (instancetype)initWithConfiguration:(ButtonStackConfiguration*)configuration
    NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_PASSWORDS_PASSWORD_BREACH_UI_PASSWORD_PROTECTION_VIEW_CONTROLLER_H_
