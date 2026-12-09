// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/common/credential_provider/test/fake_passkey_keychain_provider.h"

#import <utility>
#import <vector>

#import "base/functional/callback.h"

FakePasskeyKeychainProvider::FakePasskeyKeychainProvider(
    std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys)
    : PasskeyKeychainProvider(/*metrics_reporting_enabled=*/false),
      fetch_keys_results_({std::move(keys)}) {}

FakePasskeyKeychainProvider::~FakePasskeyKeychainProvider() = default;

void FakePasskeyKeychainProvider::SetKeys(
    std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys) {
  fetch_keys_results_ = {std::move(keys)};
}

void FakePasskeyKeychainProvider::SetFetchKeysResults(
    std::vector<std::vector<trusted_vault::TrustedVaultKeyAndVersion>>
        results) {
  fetch_keys_results_ = std::move(results);
}

void FakePasskeyKeychainProvider::SetFetchKeysError(NSError* error) {
  fetch_keys_error_ = error;
}

void FakePasskeyKeychainProvider::SetIsEnrolled(bool is_enrolled,
                                                NSError* error) {
  is_enrolled_ = is_enrolled;
  check_enrolled_error_ = error;
}

void FakePasskeyKeychainProvider::SetHoldCheckEnrolled(bool hold) {
  hold_check_enrolled_ = hold;
}

void FakePasskeyKeychainProvider::SetEnrollError(NSError* error) {
  enroll_error_ = error;
}

void FakePasskeyKeychainProvider::SetReauthenticateResult(
    std::vector<trusted_vault::TrustedVaultKeyAndVersion> result) {
  reauthenticate_result_ = std::move(result);
}

void FakePasskeyKeychainProvider::SetReauthenticateError(NSError* error) {
  reauthenticate_error_ = error;
}

void FakePasskeyKeychainProvider::SetInDegradedRecoverability(
    bool in_degraded_recoverability,
    NSError* error) {
  in_degraded_recoverability_ = in_degraded_recoverability;
  degraded_recoverability_error_ = error;
}

void FakePasskeyKeychainProvider::SetFixDegradedRecoverabilityError(
    NSError* error) {
  fix_degraded_recoverability_error_ = error;
}

void FakePasskeyKeychainProvider::CheckEnrolled(
    NSString* gaia,
    CheckEnrolledCallback callback) {
  if (hold_check_enrolled_) {
    return;
  }
  std::move(callback).Run(is_enrolled_ ? YES : NO, check_enrolled_error_);
}

void FakePasskeyKeychainProvider::Enroll(
    NSString* gaia,
    UINavigationController* navigation_controller,
    UIView* navigation_item_title_view,
    EnrollCallback callback) {
  ++enroll_call_count_;
  std::move(callback).Run(enroll_error_);
}

void FakePasskeyKeychainProvider::FetchKeys(
    NSString* gaia,
    webauthn::ReauthenticatePurpose purpose,
    webauthn::KeysWithVersionsFetchedCallback callback) {
  const size_t result_index = static_cast<size_t>(fetch_keys_call_count_);
  ++fetch_keys_call_count_;
  std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys;
  if (result_index < fetch_keys_results_.size()) {
    keys = fetch_keys_results_[result_index];
  } else if (!fetch_keys_results_.empty()) {
    keys = fetch_keys_results_.back();
  }
  std::move(callback).Run(std::move(keys), fetch_keys_error_);
}

void FakePasskeyKeychainProvider::MarkKeysAsStale(
    NSString* gaia,
    KeysMarkedAsAsStaleCallback callback) {
  ++mark_keys_as_stale_call_count_;
  std::move(callback).Run();
}

void FakePasskeyKeychainProvider::Reauthenticate(
    NSString* gaia,
    UINavigationController* navigation_controller,
    UIView* navigation_item_title_view,
    webauthn::ReauthenticatePurpose purpose,
    webauthn::KeysWithVersionsFetchedCallback callback) {
  ++reauthenticate_call_count_;
  std::move(callback).Run(reauthenticate_result_, reauthenticate_error_);
}

void FakePasskeyKeychainProvider::CheckDegradedRecoverability(
    NSString* gaia,
    CheckDegradedRecoverabilityCallback callback) {
  ++check_degraded_recoverability_call_count_;
  std::move(callback).Run(in_degraded_recoverability_ ? YES : NO,
                          degraded_recoverability_error_);
}

void FakePasskeyKeychainProvider::FixDegradedRecoverability(
    NSString* gaia,
    UINavigationController* navigation_controller,
    UIView* navigation_item_title_view,
    FixDegradedRecoverabilityCallback callback) {
  ++fix_degraded_recoverability_call_count_;
  std::move(callback).Run(fix_degraded_recoverability_error_);
}
