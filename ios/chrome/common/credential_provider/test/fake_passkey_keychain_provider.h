// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_COMMON_CREDENTIAL_PROVIDER_TEST_FAKE_PASSKEY_KEYCHAIN_PROVIDER_H_
#define IOS_CHROME_COMMON_CREDENTIAL_PROVIDER_TEST_FAKE_PASSKEY_KEYCHAIN_PROVIDER_H_

#import <Foundation/Foundation.h>

#import <vector>

#import "components/trusted_vault/trusted_vault_key_and_version.h"
#import "components/webauthn/ios/passkey_types.h"
#import "ios/chrome/common/credential_provider/passkey_keychain_provider.h"

@class UINavigationController;
@class UIView;

// Fake `PasskeyKeychainProvider` which synchronously returns configurable
// results instead of accessing the trusted vault.
class FakePasskeyKeychainProvider : public PasskeyKeychainProvider {
 public:
  // `keys` are the keys returned by `FetchKeys()`.
  explicit FakePasskeyKeychainProvider(
      std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys = {});

  FakePasskeyKeychainProvider(const FakePasskeyKeychainProvider&) = delete;
  FakePasskeyKeychainProvider& operator=(const FakePasskeyKeychainProvider&) =
      delete;

  ~FakePasskeyKeychainProvider() override;

  // Sets the keys returned by `FetchKeys()`.
  void SetKeys(std::vector<trusted_vault::TrustedVaultKeyAndVersion> keys);

  // Sets a sequence of key lists returned by consecutive `FetchKeys()` calls.
  // Once exhausted, subsequent calls return the last element.
  void SetFetchKeysResults(
      std::vector<std::vector<trusted_vault::TrustedVaultKeyAndVersion>>
          results);

  // Sets the error returned by `FetchKeys()`.
  void SetFetchKeysError(NSError* error);

  // Sets the enrollment status and error returned by `CheckEnrolled()`.
  void SetIsEnrolled(bool is_enrolled, NSError* error = nil);

  // If `hold` is true, `CheckEnrolled()` never invokes its callback.
  void SetHoldCheckEnrolled(bool hold);

  // Sets the error returned by `Enroll()`.
  void SetEnrollError(NSError* error);

  // Sets the keys returned by `Reauthenticate()`.
  void SetReauthenticateResult(
      std::vector<trusted_vault::TrustedVaultKeyAndVersion> result);

  // Sets the error returned by `Reauthenticate()`.
  void SetReauthenticateError(NSError* error);

  // Sets the degraded recoverability status and error returned by
  // `CheckDegradedRecoverability()`.
  void SetInDegradedRecoverability(bool in_degraded_recoverability,
                                   NSError* error = nil);

  // Sets the error returned by `FixDegradedRecoverability()`.
  void SetFixDegradedRecoverabilityError(NSError* error);

  int enroll_call_count() const { return enroll_call_count_; }
  int fetch_keys_call_count() const { return fetch_keys_call_count_; }
  int mark_keys_as_stale_call_count() const {
    return mark_keys_as_stale_call_count_;
  }
  int reauthenticate_call_count() const { return reauthenticate_call_count_; }
  int check_degraded_recoverability_call_count() const {
    return check_degraded_recoverability_call_count_;
  }
  int fix_degraded_recoverability_call_count() const {
    return fix_degraded_recoverability_call_count_;
  }

  // PasskeyKeychainProvider:
  void CheckEnrolled(NSString* gaia, CheckEnrolledCallback callback) override;
  void Enroll(NSString* gaia,
              UINavigationController* navigation_controller,
              UIView* navigation_item_title_view,
              EnrollCallback callback) override;
  void FetchKeys(NSString* gaia,
                 webauthn::ReauthenticatePurpose purpose,
                 webauthn::KeysWithVersionsFetchedCallback callback) override;
  void MarkKeysAsStale(NSString* gaia,
                       KeysMarkedAsAsStaleCallback callback) override;
  void Reauthenticate(
      NSString* gaia,
      UINavigationController* navigation_controller,
      UIView* navigation_item_title_view,
      webauthn::ReauthenticatePurpose purpose,
      webauthn::KeysWithVersionsFetchedCallback callback) override;
  void CheckDegradedRecoverability(
      NSString* gaia,
      CheckDegradedRecoverabilityCallback callback) override;
  void FixDegradedRecoverability(
      NSString* gaia,
      UINavigationController* navigation_controller,
      UIView* navigation_item_title_view,
      FixDegradedRecoverabilityCallback callback) override;

 private:
  std::vector<std::vector<trusted_vault::TrustedVaultKeyAndVersion>>
      fetch_keys_results_;
  NSError* fetch_keys_error_ = nil;
  bool is_enrolled_ = true;
  NSError* check_enrolled_error_ = nil;
  bool hold_check_enrolled_ = false;
  NSError* enroll_error_ = nil;
  std::vector<trusted_vault::TrustedVaultKeyAndVersion> reauthenticate_result_;
  NSError* reauthenticate_error_ = nil;
  bool in_degraded_recoverability_ = false;
  NSError* degraded_recoverability_error_ = nil;
  NSError* fix_degraded_recoverability_error_ = nil;
  int enroll_call_count_ = 0;
  int fetch_keys_call_count_ = 0;
  int mark_keys_as_stale_call_count_ = 0;
  int reauthenticate_call_count_ = 0;
  int check_degraded_recoverability_call_count_ = 0;
  int fix_degraded_recoverability_call_count_ = 0;
};

#endif  // IOS_CHROME_COMMON_CREDENTIAL_PROVIDER_TEST_FAKE_PASSKEY_KEYCHAIN_PROVIDER_H_
