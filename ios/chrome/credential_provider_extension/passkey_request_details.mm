// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/credential_provider_extension/passkey_request_details.h"

#import <AuthenticationServices/AuthenticationServices.h>

#import <cstdint>
#import <optional>
#import <vector>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/not_fatal_until.h"
#import "base/numerics/safe_conversions.h"
#import "base/time/time.h"
#import "components/trusted_vault/trusted_vault_key_and_version.h"
#import "device/fido/public/fido_constants.h"
#import "ios/chrome/common/credential_provider/credential.h"
#import "ios/chrome/common/credential_provider/net_util.h"
#import "ios/chrome/credential_provider_extension/passkey_util.h"
#import "ios/chrome/credential_provider_extension/passkey_util_swift.h"
#import "ios/chrome/credential_provider_extension/ui/feature_flags.h"

namespace {
// The maximum time elapsed since a password was used to consider it for a
// passkey upgrade prompt.
constexpr base::TimeDelta kPasskeyUpgradeRecencyThreshold = base::Minutes(5);

// Returns whether `algorithm` is supported for passkey creation in CPE.
// Note: CPE does not initialize `base::FeatureList`, so P-384 creation is
// gated via `IsPasskeyP384CreateEnabled()` (mirrored from Chrome through App
// Group UserDefaults) instead of `passkey_model_utils::IsSupportedAlgorithm()`.
// LINT.IfChange(IsAlgorithmSupportedForPasskeyCreation)
bool IsAlgorithmSupportedForPasskeyCreation(int32_t algorithm) {
  if (algorithm ==
      base::strict_cast<int32_t>(device::CoseAlgorithmIdentifier::kEs256)) {
    return true;
  }
  if (algorithm ==
      base::strict_cast<int32_t>(device::CoseAlgorithmIdentifier::kEs384)) {
    return IsPasskeyP384CreateEnabled() && IsPasskeyP384AssertEnabled();
  }
  return false;
}
// LINT.ThenChange(//components/webauthn/core/browser/passkey_model_utils.cc:IsSupportedAlgorithm)
}  // namespace

@interface PasskeyRequestDetails ()

// Hash of client data for credential provider to sign as part of the operation.
@property(strong, nonatomic, readwrite) NSData* clientDataHash;

// A preference for whether the authenticator should attempt to verify that it
// is being used by its owner.
@property(nonatomic, readwrite) BOOL userVerificationRequired;

// The relying party identifier for this request.
@property(copy, nonatomic, readwrite) NSString* relyingPartyIdentifier;

// A list of allowed credential IDs for this request. An empty list means all
// credentials are allowed.
@property(strong, nonatomic, readwrite) NSArray<NSData*>* allowedCredentials;

// A list of excluded credentials for this request. An empty list means no
// credentials are excluded.
@property(strong, nonatomic, readwrite) NSArray<NSData*>* excludedCredentials;

// Whether at least one signing algorithm is supported by the relying party.
// Unused by assertion requests.
@property(nonatomic, readwrite) BOOL algorithmIsSupported;

// The user name of the passkey credential.
@property(copy, nonatomic, readwrite) NSString* userName;

// The user handle of the passkey credential.
@property(strong, nonatomic, readwrite) NSData* userHandle;

@end

@implementation PasskeyRequestDetails {
  PRFData* _prf;
  // Caches whether the registration request supports the large blob extension.
  BOOL _largeBlobCheckSupported;
  // The selected COSE signing algorithm for passkey registration, or
  // `std::nullopt` if none of the requested algorithms are supported.
  std::optional<device::CoseAlgorithmIdentifier> _selectedAlgorithm;
}

// Checks if Large Blob support is requested from the registration input.
// This is determined by the presence of the 'largeBlob' property on the input
// object which indicates that support is either required or preferred.
+ (BOOL)isLargeBlobSupportRequestedFromRegistrationInput:
    (ASPasskeyRegistrationCredentialExtensionInput*)registrationInput {
  if (!IsPasskeyLargeBlobEnabled()) {
    return NO;
  }
  // The presence of the Large Blob input means support is either required or
  // preferred.
  return registrationInput.largeBlob ? YES : NO;
}

- (instancetype)initWithParameters:(ASPasskeyCredentialRequestParameters*)
                                       passkeyCredentialRequestParameters
    isBiometricAuthenticationEnabled:(BOOL)isBiometricAuthenticationEnabled {
  CHECK(passkeyCredentialRequestParameters);

  self = [super init];
  if (self) {
    self.clientDataHash = passkeyCredentialRequestParameters.clientDataHash;
    self.userVerificationRequired = ShouldPerformUserVerificationForPreference(
        passkeyCredentialRequestParameters.userVerificationPreference,
        isBiometricAuthenticationEnabled, /*is_conditional_create=*/NO);
    self.relyingPartyIdentifier =
        passkeyCredentialRequestParameters.relyingPartyIdentifier;
    self.allowedCredentials =
        passkeyCredentialRequestParameters.allowedCredentials;
    self.excludedCredentials = nil;
    self.algorithmIsSupported = NO;
    self.userName = nil;
    self.userHandle = nil;
    _prf = [PRFData fromParameters:passkeyCredentialRequestParameters];
  }
  return self;
}

- (instancetype)initWithRequest:(id<ASCredentialRequest>)credentialRequest
    isBiometricAuthenticationEnabled:(BOOL)isBiometricAuthenticationEnabled
                 isConditionalCreate:(BOOL)isConditionalCreate {
  CHECK(credentialRequest);

  self = [super init];
  if (self) {
    ASPasskeyCredentialRequest* passkeyCredentialRequest =
        base::apple::ObjCCastStrict<ASPasskeyCredentialRequest>(
            credentialRequest);

    self.clientDataHash = passkeyCredentialRequest.clientDataHash;
    self.userVerificationRequired = ShouldPerformUserVerificationForPreference(
        passkeyCredentialRequest.userVerificationPreference,
        isBiometricAuthenticationEnabled, isConditionalCreate);

    for (NSNumber* algorithm in passkeyCredentialRequest.supportedAlgorithms) {
      const NSInteger algorithmValue = algorithm.integerValue;
      if (base::IsValueInRangeForNumericType<int32_t>(algorithmValue)) {
        const int32_t coseAlgorithm = static_cast<int32_t>(algorithmValue);
        if (IsAlgorithmSupportedForPasskeyCreation(coseAlgorithm)) {
          _selectedAlgorithm =
              static_cast<device::CoseAlgorithmIdentifier>(coseAlgorithm);
          break;
        }
      }
    }
    self.algorithmIsSupported = _selectedAlgorithm.has_value();

    ASPasskeyCredentialIdentity* identity =
        base::apple::ObjCCastStrict<ASPasskeyCredentialIdentity>(
            passkeyCredentialRequest.credentialIdentity);

    self.relyingPartyIdentifier = identity.relyingPartyIdentifier;
    self.userName = identity.userName;
    self.userHandle = identity.userHandle;
    self.allowedCredentials = nil;
    self.excludedCredentials = nil;

    if (passkeyCredentialRequest.excludedCredentials.count) {
      NSMutableArray<NSData*>* excludedCredentials = [NSMutableArray array];
      for (ASAuthorizationPlatformPublicKeyCredentialDescriptor* credential in
               passkeyCredentialRequest.excludedCredentials) {
        [excludedCredentials addObject:credential.credentialID];
      }
      self.excludedCredentials = [excludedCredentials copy];
    }

    _prf = [PRFData fromRequest:passkeyCredentialRequest];

    // Registration side large blob extension.
    _largeBlobCheckSupported = [PasskeyRequestDetails
        isLargeBlobSupportRequestedFromRegistrationInput:
            passkeyCredentialRequest.registrationExtensionInput];
  }
  return self;
}

- (ASPasskeyRegistrationCredential*)
           createPasskeyForGaia:(NSString*)gaia
               trustedVaultKeys:
                   (std::vector<trusted_vault::TrustedVaultKeyAndVersion>)
                       trustedVaultKeys
    didCompleteUserVerification:(BOOL)didCompleteUserVerification {
  NSArray<NSData*>* prfInputs = nil;
  if (_prf.inputValues) {
    prfInputs = [NSArray arrayWithObjects:_prf.inputValues.saltInput1,
                                          _prf.inputValues.saltInput2, nil];
  } else if (_prf.checkForSupport) {
    // Initialize prfInputs with a non nil empty array to check for support.
    prfInputs = [NSArray array];
  }
  CHECK(_selectedAlgorithm.has_value(), base::NotFatalUntil::M165);
  if (!_selectedAlgorithm.has_value()) {
    return nil;
  }
  PasskeyCreationOutput passkeyCreationOutput = PerformPasskeyCreation(
      self.clientDataHash, self.relyingPartyIdentifier, self.userName,
      self.userHandle, gaia, std::move(trustedVaultKeys), *_selectedAlgorithm,
      prfInputs, didCompleteUserVerification);
  if (passkeyCreationOutput.credential) {
    if ([passkeyCreationOutput.prf_outputs count]) {
      PRFOutputValues* prfOutputValues =
          [PRFOutputValues fromValues:passkeyCreationOutput.prf_outputs];
      [passkeyCreationOutput.credential setPRFFromOutputValues:prfOutputValues];
    } else if (_prf.checkForSupport) {
      [passkeyCreationOutput.credential setPRFIsSupported];
    }
    if (_largeBlobCheckSupported) {
      [passkeyCreationOutput.credential setLargeBlobIsSupported];
    }
  }
  return passkeyCreationOutput.credential;
}

- (ASPasskeyAssertionCredential*)
        assertPasskeyCredential:(id<Credential>)credential
               trustedVaultKeys:
                   (std::vector<trusted_vault::TrustedVaultKeyAndVersion>)
                       trustedVaultKeys
    didCompleteUserVerification:(BOOL)didCompleteUserVerification {
  NSArray<NSData*>* prfInputs = nil;
  PRFInputValues* inputValues = nil;
  if (_prf) {
    // Check if there's per credential values available.
    inputValues = _prf.perCredentialInputValues[credential.credentialId];
    if (!inputValues) {
      // If there are no per credential values, use the generic values.
      inputValues = _prf.inputValues;
    }
    if (inputValues) {
      prfInputs = [NSArray
          arrayWithObjects:inputValues.saltInput1, inputValues.saltInput2, nil];
    }
  }
  PasskeyAssertionOutput passkeyAssertionOutput = PerformPasskeyAssertion(
      credential, self.clientDataHash, self.allowedCredentials,
      std::move(trustedVaultKeys), prfInputs, didCompleteUserVerification);
  if (passkeyAssertionOutput.credential &&
      [passkeyAssertionOutput.prf_outputs count]) {
    PRFOutputValues* prfOutputValues =
        [PRFOutputValues fromValues:passkeyAssertionOutput.prf_outputs];
    [passkeyAssertionOutput.credential setPRFFromOutputValues:prfOutputValues];
  }
  return passkeyAssertionOutput.credential;
}

// NOTE: If you change the domain matching logic in this method, please also
// update the corresponding logic in
// components/webauthn/ios/passkey_tab_helper.mm
// (CanPerformAutomaticPasskeyUpgrade).
// That code can't be reused here due to language constraints (these values come
// from a credential store that only holds Obj-C objects) and dependencies
// (//net is a large library not currently included in the extension), but the
// rules enforced by the two should be kept in sync.
- (BOOL)hasMatchingPassword:(NSArray<id<Credential>>*)credentials {
  if (!credentials.count) {
    return NO;
  }

  base::Time now = base::Time::Now();

  NSString* rpID = self.relyingPartyIdentifier;
  NSUInteger credentialIndex =
      [credentials indexOfObjectPassingTest:^BOOL(id<Credential> credential,
                                                  NSUInteger idx, BOOL* stop) {
        BOOL matchingDomain = credential_provider::SecureHostsMatch(
            rpID, credential.registryControlledDomain);

        base::TimeDelta timeSinceLastUse =
            now - base::Time::FromDeltaSinceWindowsEpoch(
                      base::Microseconds(credential.lastUsedTime));
        BOOL isRecentlyUsed =
            timeSinceLastUse >= base::TimeDelta() &&
            timeSinceLastUse <= kPasskeyUpgradeRecencyThreshold;

        return !credential.isPasskey && matchingDomain && isRecentlyUsed &&
               [credential.username isEqualToString:self.userName];
      }];
  return credentialIndex != NSNotFound;
}

- (BOOL)hasExcludedPasskey:(NSArray<id<Credential>>*)credentials {
  if (!credentials.count || !self.excludedCredentials.count) {
    return NO;
  }

  NSUInteger credentialIndex = [credentials indexOfObjectPassingTest:^BOOL(
                                                id<Credential> credential,
                                                NSUInteger idx, BOOL* stop) {
    return credential.isPasskey && !credential.hidden &&
           [credential.rpId isEqualToString:self.relyingPartyIdentifier] &&
           [self.excludedCredentials containsObject:credential.credentialId];
  }];
  return credentialIndex != NSNotFound;
}

#pragma mark - PasskeyRequestDetails (Testing)

- (instancetype)initWithURL:(NSString*)url
                   username:(NSString*)username
        excludedCredentials:(NSArray<NSData*>*)excludedCredentials {
  self = [super init];
  if (self) {
    self.relyingPartyIdentifier = url;
    self.userName = username;
    self.excludedCredentials = excludedCredentials;
  }
  return self;
}

@end
