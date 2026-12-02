// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTHENTICATION_ADD_ACCOUNT_SIGNIN_COORDINATOR_ADD_ACCOUNT_SIGNIN_COORDINATOR_H_
#define IOS_CHROME_BROWSER_AUTHENTICATION_ADD_ACCOUNT_SIGNIN_COORDINATOR_ADD_ACCOUNT_SIGNIN_COORDINATOR_H_

#import "ios/chrome/browser/authentication/add_account_signin/public/add_account_signin_enums.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_coordinator.h"

// Coordinates adding an account with different intents:
//  + adding account from the settings
//  + reauthentication
// This class respects the `kRestrictAccountsToPatterns` policy for the final
// signed-in/added identity on the device (showing an error alert if the added
// identity is filtered out by `kRestrictAccountsToPatterns`), whereas
// `prefilledEmail` does not need to correspond to an account on the device.
@interface AddAccountSigninCoordinator : SigninCoordinator

- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                              contextStyle:(SigninContextStyle)contextStyle
                               accessPoint:
                                   (signin_metrics::AccessPoint)accessPoint
    NS_UNAVAILABLE;

// Designated initializer.
// `contextStyle` is used to customize content on screens.
// `viewController` presents the sign-in.
// `accessPoint` is the view where the sign-in button was displayed.
// `promoAction` is promo button used to trigger the sign-in.
// `signinIntent` is the sign-in flow that will be triggered.
// `prefilledEmail` preset the email in the add account dialog. The user can
//     change this email. If the user changes the email and finishes the flow
//     successfully, the coordinator flow is successful and the sign-in callback
//     returns the added identity.
// `optionalHistorySync` is only used when `signinIntent` is `kResignin`, and
//     must be YES for other intents. When YES, the history sync opt-in can be
//     skipped if the user previously declined it too often.
- (instancetype)
    initWithBaseViewController:(UIViewController*)viewController
                       browser:(Browser*)browser
                  contextStyle:(SigninContextStyle)contextStyle
                   accessPoint:(signin_metrics::AccessPoint)accessPoint
                   promoAction:(signin_metrics::PromoAction)promoAction
                  signinIntent:(AddAccountSigninIntent)signinIntent
                prefilledEmail:(NSString*)prefilledEmail
           optionalHistorySync:(BOOL)optionalHistorySync
          continuationProvider:
              (const ChangeProfileContinuationProvider&)continuationProvider
    NS_DESIGNATED_INITIALIZER;

@end

#endif  // IOS_CHROME_BROWSER_AUTHENTICATION_ADD_ACCOUNT_SIGNIN_COORDINATOR_ADD_ACCOUNT_SIGNIN_COORDINATOR_H_
