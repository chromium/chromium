// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/authentication/ui_bundled/authentication_flow/age_mismatch_capabilities_fetcher.h"

#import <memory>
#import <utility>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/location.h"
#import "base/memory/raw_ptr.h"
#import "base/metrics/histogram_functions.h"
#import "base/sequence_checker.h"
#import "base/task/sequenced_task_runner.h"
#import "base/time/time.h"
#import "components/signin/public/identity_manager/account_capabilities.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/signin/public/identity_manager/objc/identity_manager_observer_bridge.h"
#import "ios/chrome/browser/authentication/ui_bundled/signin/signin_constants.h"

using signin::CapabilityFetchCompletionCallback;
using signin::Tribool;

@interface AgeMismatchCapabilitiesFetcher () <IdentityManagerObserving>
@end

@implementation AgeMismatchCapabilitiesFetcher {
  raw_ptr<signin::IdentityManager> _identityManager;
  std::unique_ptr<signin::IdentityManagerObserverBridge>
      _identityManagerObserver;
  CoreAccountId _accountId;
  CapabilityFetchCompletionCallback _callback;
  base::TimeTicks _startTime;
  BOOL _started;
  SEQUENCE_CHECKER(_sequenceChecker);
}

- (instancetype)
    initWithIdentityManager:(signin::IdentityManager*)identityManager
                    account:(CoreAccountId)accountId
                   callback:(CapabilityFetchCompletionCallback)callback {
  self = [super init];
  if (self) {
    CHECK(identityManager);
    CHECK(!accountId.empty());
    CHECK(callback);
    _identityManager = identityManager;
    _identityManagerObserver =
        std::make_unique<signin::IdentityManagerObserverBridge>(identityManager,
                                                                self);
    _accountId = std::move(accountId);
    _callback = std::move(callback);
  }
  return self;
}

- (void)shutdown {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  _callback.Reset();
  _identityManagerObserver.reset();
  _identityManager = nullptr;
}

- (void)startFetchingCanSignInToChromeCapability {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  CHECK(!_started);
  _started = YES;
  _startTime = base::TimeTicks::Now();

  // `_identityManager` can be `nullptr` if `-shutdown` or
  // `-identityManagerDidShutdown:` ran before this method (which also resets
  // `_callback`).
  if (!_identityManager) {
    return;
  }

  Tribool capability = [self canSignInToChromeCapability];
  if (capability != Tribool::kUnknown) {
    [self onCapabilityReceived:capability];
    return;
  }

  [self scheduleTimeout];
}

#pragma mark - IdentityManagerObserving

- (void)identityManagerDidShutdown:(signin::IdentityManager*)identityManager {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  [self shutdown];
}

- (void)extendedAccountInfoDidUpdate:(const AccountInfo&)accountInfo {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  if (!_started || accountInfo.GetAccountId() != _accountId) {
    return;
  }
  signin::Tribool capability =
      accountInfo.GetAccountCapabilities().can_sign_in_to_chrome();
  if (capability != Tribool::kUnknown) {
    [self onCapabilityReceived:capability];
  }
}

#pragma mark - Private

// Returns the `can_sign_in_to_chrome` capability for `_accountId` from
// `_identityManager`.
- (Tribool)canSignInToChromeCapability {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  CHECK(_identityManager);
  AccountInfo accountInfo =
      _identityManager->FindExtendedAccountInfoByAccountId(_accountId);
  return accountInfo.GetAccountCapabilities().can_sign_in_to_chrome();
}

// Schedules a timeout that resolves the fetch with `Tribool::kUnknown` if it
// has not completed within `kCanSignInToChromeCapabilityFetchTimeout`.
- (void)scheduleTimeout {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);
  __weak __typeof(self) weakSelf = self;
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          [](__typeof(self) strong_self) {
            [strong_self onCapabilityReceived:Tribool::kUnknown];
          },
          weakSelf),
      kCanSignInToChromeCapabilityFetchTimeout);
}

// Completes the pending fetch if still active, recording metrics and posting
// `_callback` with `capability`.
- (void)onCapabilityReceived:(Tribool)capability {
  DCHECK_CALLED_ON_VALID_SEQUENCE(_sequenceChecker);

  if (!_callback) {
    // The callback is already executed, either because
    // `-extendedAccountInfoDidUpdate:` was called before timeout, or vice
    // versa, or `-shutdown` was called.
    return;
  }

  // Record fetch metrics.
  base::TimeDelta duration = base::TimeTicks::Now() - _startTime;
  base::UmaHistogramTimes(
      "Signin.AccountCapabilities.CanSignInToChrome.FetchDuration", duration);

  CanSignInToChromeCapabilityResult result;
  switch (capability) {
    case Tribool::kFalse:
      result = CanSignInToChromeCapabilityResult::kFalse;
      break;
    case Tribool::kTrue:
      result = CanSignInToChromeCapabilityResult::kTrue;
      break;
    case Tribool::kUnknown:
      result = CanSignInToChromeCapabilityResult::kTimeout;
      break;
  }
  base::UmaHistogramEnumeration(
      "Signin.AccountCapabilities.CanSignInToChrome.FetchResult", result);

  CapabilityFetchCompletionCallback callback = std::move(_callback);
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback), capability));
}

@end
