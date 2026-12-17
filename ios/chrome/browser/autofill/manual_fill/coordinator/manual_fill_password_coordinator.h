// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_COORDINATOR_MANUAL_FILL_PASSWORD_COORDINATOR_H_
#define IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_COORDINATOR_MANUAL_FILL_PASSWORD_COORDINATOR_H_

#import <string>

#import "base/ios/block_types.h"
#import "ios/chrome/browser/autofill/manual_fill/coordinator/fallback_coordinator.h"
#import "url/origin.h"

namespace password_manager {
struct CredentialUIEntry;
}

// Delegate for the coordinator actions.
@protocol PasswordCoordinatorDelegate <FallbackCoordinatorDelegate>

// Opens the password manager.
- (void)openPasswordManager;

// Opens the passwords settings.
- (void)openPasswordSettings;

// Opens the all passwords picker, used for manual fallback.
- (void)openAllPasswordsPicker;

// Opens password suggestion confirmation alert.
- (void)openPasswordSuggestion;

// Opens the details of the given credential in edit mode.
- (void)openPasswordDetailsInEditModeForCredential:
    (password_manager::CredentialUIEntry)credential;

// Asks the user to confirm filling a grouped password saved for
// `passwordOrigin`, invoking `completion` if confirmed.
- (void)showGroupedPasswordConfirmationForOrigin:(NSString*)passwordOrigin
                                      completion:(ProceduralBlock)completion;

@end

@protocol ManualFillPasswordCoordinatorConsumer

// Notifies that passwords were fetched.
- (void)passwordsFetched;

@end

// Creates and manages a view controller to present passwords to the user. It
// will filter the passwords based on the passed URL when instantiating it. Any
// selected password will be sent to the current field in the active web state.
@interface ManualFillPasswordCoordinator : FallbackCoordinator

// The delegate for this coordinator. Delegate protocol conforms to
// FallbackCoordinatorDelegate, and replaces the superclass delegate.
@property(nonatomic, weak) id<PasswordCoordinatorDelegate> delegate;

// The consumer for this coordinator.
@property(nonatomic, weak) id<ManualFillPasswordCoordinatorConsumer> consumer;

// Creates a coordinator that uses a `viewController`, `browser`,
// `origin`, `frameID`, an `injectionHandler` and relevant information related
// to the current form.
- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                                    origin:(url::Origin)origin
                                   frameID:(std::string)frameID
                          injectionHandler:
                              (ManualFillInjectionHandler*)injectionHandler
                  invokedOnObfuscatedField:(BOOL)invokedOnObfuscatedField
                    showAutofillFormButton:(BOOL)showAutofillFormButton
    NS_DESIGNATED_INITIALIZER;

// Unavailable, use
// -initWithBaseViewController:browser:origin:frameID:injectionHandler:invokedOnObfuscatedField:showAutofillFormButton:.
- (instancetype)initWithBaseViewController:(UIViewController*)viewController
                                   browser:(Browser*)browser
                          injectionHandler:
                              (ManualFillInjectionHandler*)injectionHandler
    NS_UNAVAILABLE;

// Presents the password view controller as a popover from the passed button.
- (void)presentFromButton:(UIButton*)button;

@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_COORDINATOR_MANUAL_FILL_PASSWORD_COORDINATOR_H_
