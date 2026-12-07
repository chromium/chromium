// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTHENTICATION_UI_BUNDLED_AUTHENTICATION_FLOW_AGE_MISMATCH_CAPABILITIES_FETCHER_H_
#define IOS_CHROME_BROWSER_AUTHENTICATION_UI_BUNDLED_AUTHENTICATION_FLOW_AGE_MISMATCH_CAPABILITIES_FETCHER_H_

#import <Foundation/Foundation.h>

#import "base/functional/callback.h"
#import "components/signin/public/identity_manager/tribool.h"
#import "google_apis/gaia/core_account_id.h"

namespace signin {
class IdentityManager;

using CapabilityFetchCompletionCallback =
    base::OnceCallback<void(signin::Tribool)>;
}  // namespace signin

// LINT.IfChange(CanSignInToChromeCapabilityResult)
enum class CanSignInToChromeCapabilityResult {
  kFalse = 0,
  kTrue = 1,
  kTimeout = 2,
  kMaxValue = kTimeout,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/signin/enums.xml:CanSignInToChromeCapabilityResult)

@interface AgeMismatchCapabilitiesFetcher : NSObject

- (instancetype)init NS_UNAVAILABLE;

// Initializes a single-use fetcher for the `can_sign_in_to_chrome` capability
// of `accountId` backed by `identityManager`. Once started, invokes `callback`
// asynchronously with the result unless shut down first.
- (instancetype)
    initWithIdentityManager:(signin::IdentityManager*)identityManager
                    account:(CoreAccountId)accountId
                   callback:(signin::CapabilityFetchCompletionCallback)callback
    NS_DESIGNATED_INITIALIZER;

// Stops processing callbacks and stops the async AccountInfo capability
// fetcher.
- (void)shutdown;

// Starts fetching capability to determine if the user can sign in to Chrome.
// Must be called at most once.
- (void)startFetchingCanSignInToChromeCapability;

@end

#endif  // IOS_CHROME_BROWSER_AUTHENTICATION_UI_BUNDLED_AUTHENTICATION_FLOW_AGE_MISMATCH_CAPABILITIES_FETCHER_H_
