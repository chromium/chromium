// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SIGNIN_MODEL_SIGNIN_TEST_UTIL_H_
#define IOS_CHROME_BROWSER_SIGNIN_MODEL_SIGNIN_TEST_UTIL_H_

// Shared unit-test helpers for setting up iOS sign-in model state (such as
// signed-in managed profiles and local-state account restriction policies).
// UI/EarlGrey sign-in helpers, test fakes, and feature-specific helpers belong
// in their own headers (for example, `signin_earl_grey.h` or dedicated
// `fake_*.h` files).

#import <Foundation/Foundation.h>

#import <string_view>

#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"

@protocol SystemIdentity;
class TestProfileManagerIOS;

// Registers `managed_identity` in `FakeSystemIdentityManager` (if not already
// registered), adds the default `AuthenticationServiceFactory` and
// `SyncServiceFactory` testing factories required for sign-in to `builder`, and
// adds a signed-in managed `TestProfileIOS` for `managed_identity` to
// `profile_manager` using `builder`. The personal profile must already have
// been added to `profile_manager`, and `managed_identity` must represent a
// managed account. Returns a pointer to the created `TestProfileIOS`.
TestProfileIOS* AddManagedProfileWithBuilder(
    TestProfileManagerIOS& profile_manager,
    id<SystemIdentity> managed_identity,
    TestProfileIOS::Builder builder = TestProfileIOS::Builder());

// Sets the `prefs::kRestrictAccountsToPatterns` enterprise policy in local
// state to a single `pattern`. Must only be called in unit tests with an active
// `IOSChromeScopedTestingLocalState`, which resets local state after each test.
void SetRestrictAccountsToPattern(std::string_view pattern);

#endif  // IOS_CHROME_BROWSER_SIGNIN_MODEL_SIGNIN_TEST_UTIL_H_
