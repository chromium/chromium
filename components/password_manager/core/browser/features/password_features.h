// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_FEATURES_PASSWORD_FEATURES_H_
#define COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_FEATURES_PASSWORD_FEATURES_H_

// This file defines all password manager features used in the browser process.
// Prefer adding new features here instead of "core/common/".

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "build/build_config.h"

namespace password_manager::features {
// All features in alphabetical order. The features should be documented
// alongside the definition of their values in the .cc file.

BASE_DECLARE_FEATURE(kActorLogin);
// Killswitch for the conflicting permission cleanup. Conflicting permissions
// are the ones granted for 2 different accounts on the same website.
BASE_DECLARE_FEATURE(kActorLoginConflictingPermissionCleanup);
BASE_DECLARE_FEATURE(kActorLoginLocalClassificationModel);

#if BUILDFLAG(IS_ANDROID)
// Enables the Actor Login Permissions Settings UI on Android.
BASE_DECLARE_FEATURE(kActorLoginPermissionsUi);
#endif

// Enables syncing password permissions.
BASE_DECLARE_FEATURE(kActorLoginSyncsPasswordPermissions);

#if BUILDFLAG(IS_ANDROID)
// Enables the "Select password" option in the right-click context menu on
// Android.
BASE_DECLARE_FEATURE(kAndroidSelectPasswordContextMenu);
#endif  // BUILDFLAG(IS_ANDROID)

// Enables using clientside form classifier predictions for password forms.
BASE_DECLARE_FEATURE(kApplyClientsideModelPredictionsForPasswordTypes);

// When enabled, updates to shared existing passwords from the same sender are
// auto-approved.
BASE_DECLARE_FEATURE(kAutoApproveSharedPasswordUpdatesFromSameSender);

// If enabled, the user may be prompted a HaTS survey about the personalization
// experience and the perceived trust they have in the features.
BASE_DECLARE_FEATURE(kAutofillPersonalizationAndTrustPasswordSurvey);

// Enables Biometrics for the Touch To Fill feature. This only effects Android.
BASE_DECLARE_FEATURE(kBiometricTouchToFill);

// Kill switch for calling OnAddPasswordFillData() asynchronously to avoid
// reentrant AutofillManager::Observer events.
// TODO(crbug.com/500883329): Clean up after M141 BP (June 29, 2026).
BASE_DECLARE_FEATURE(kCallOnAddPasswordFillDataAsynchronously);

// Checks if submitted form is identical to an observed form before evaluating
// login success/failure.
BASE_DECLARE_FEATURE(kCheckIfSubmittedFormIdenticalToObserved);

// Delete undecryptable passwords from the login database.
BASE_DECLARE_FEATURE(kClearUndecryptablePasswords);

// Delete undecryptable passwords from the store when Sync is active.
BASE_DECLARE_FEATURE(kClearUndecryptablePasswordsOnSync);

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)  // Desktop
// Enables the Unified UI for the Password Manager.
BASE_DECLARE_FEATURE(kCredentialManagementUnifiedUi);
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

// When enabled, a PasswordStore binds its internal callbacks weakly and is
// destroyed together with its profile instead of being retained after context
// destruction. Disabled by default while components that outlive the store are
// fixed.
// TODO(crbug.com/595110688): Enable by default, then remove.
BASE_DECLARE_FEATURE(kDestroyPasswordStoreOnProfileShutdown);

#if BUILDFLAG(IS_WIN)
// Killswitch for invoking the pending callback and recording kCanceledByChrome
// when DeviceAuthenticatorWin::Cancel() is called.
// TODO(crbug.com/515090582): Remove in M163.
BASE_DECLARE_FEATURE(kDeviceAuthenticatorWinCancel);
#endif  // BUILDFLAG(IS_WIN)

// Killswitch to revert the device reauth refactor that splits availability
// checking from authentication into `DeviceAuthAvailabilityChecker`.
BASE_DECLARE_FEATURE(kDeviceReauthRefactor);

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)  // Desktop
// Enables Phase 2 of the Mojo JavaScript API migration for the password
// manager, replacing the legacy passwordsPrivate extension API.
BASE_DECLARE_FEATURE(kEnablePasswordManagerMojoApiPhase2);

// Enables the Desktop Trusted Vault unlock UI flow.
BASE_DECLARE_FEATURE(kTrustedVaultDesktopUnlock);

// Enables the Desktop Passkey unlock promo card UI flow.
BASE_DECLARE_FEATURE(kPasskeyUnlockPromo);
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

// Cross domain credential data is not previewed by the manual fallback
// suggestion popup.
BASE_DECLARE_FEATURE(kFallbackNoPreviewForCrossDomainCredentials);

// Fetches change password url if the credential has been identified as leaked.
// Later change password url is used during password change.
BASE_DECLARE_FEATURE(kFetchChangePasswordUrlForPasswordChange);

// Enables the experiment for the password manager to only fill on account
// selection, rather than autofilling on page load, with highlighting of fields.
BASE_DECLARE_FEATURE(kFillOnAccountSelect);

#if BUILDFLAG(IS_IOS)
// Enables the clean up of hanging form extraction requests made by the
// password suggestion helper. This is to fix the cases where the suggestions
// pipeline is broken because the pipeline is waiting for password suggestions
// that are never provided.
BASE_DECLARE_FEATURE(kIosCleanupHangingPasswordFormExtractionRequests);

// The feature parameter that determines the minimal period of time in
// milliseconds before the form extraction request times out.
extern const base::FeatureParam<int>
    kIosPasswordFormExtractionRequestsTimeoutMs;
#endif  // BUILDFLAG(IS_IOS)

// Marks all submitted credentials as leaked, useful for testing of a password
// leak dialog.
BASE_DECLARE_FEATURE(kMarkAllCredentialsAsLeaked);

// Enables OTP phishing checks.
BASE_DECLARE_FEATURE(kOtpPhishGuard);

// Blocks filling and saving on cryptographic origins whose host has an active
// TLS certificate error allow exception or had one granted or honored in this
// session. Kill switch. TODO(crbug.com/586381206): Remove in M163.
BASE_DECLARE_FEATURE(kPasswordBlockCertErrorExceptions);

// Blocks filling on pages that ran subresources with certificate errors or
// user-allowed mixed content. Kill switch. TODO(crbug.com/568445849): Remove in
// M163.
BASE_DECLARE_FEATURE(kPasswordBlockInsecureContent);

// PasswordManagerClient::IsFillingEnabled returns `false` for opaque origins.
// Intended as a kill-switch.
BASE_DECLARE_FEATURE(kPasswordBlockOpaqueOrigins);

// Re-checks `PasswordManagerClient::IsFillingEnabled()` (and frame activity at
// the `ContentPasswordManagerDriver` boundary) before filling passwords.
// Intended as a kill switch.
BASE_DECLARE_FEATURE(kPasswordCheckFillingEnabledBeforeFill);

#if BUILDFLAG(IS_ANDROID)
// When enabled, DeletionOrigin is sent to Android Backend for password
// deletions.
BASE_DECLARE_FEATURE(kPassDeletionOriginToAndroidBackend);

// The minimum GMS version required to send deletion origin to Android Backend.
extern const base::FeatureParam<int> kPassDeletionOriginMinGmsVersion;
#endif  // BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)  // Desktop
// Kill switch for making the credential list in the manage passwords bubble
// scrollable when it exceeds the maximum visible height.
// TODO(crbug.com/591922371): Clean up after M165.
BASE_DECLARE_FEATURE(kManagePasswordsBubbleScrollableList);

// Kill switch for suppressing password bubbles while in HTML content
// fullscreen.
// TODO(crbug.com/577125224): Clean up after M165.
BASE_DECLARE_FEATURE(kPasswordBubbleSuppressInFullscreen);

// Enables displaying a warning banner for compromised credentials in the
// password details card.
BASE_DECLARE_FEATURE(kPasswordCompromiseWarningInDetailsCard);
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

// Enables the actor PasswordChangeTool.
BASE_DECLARE_FEATURE(kChangePasswordTool);

// Populate the `date_last_filled` timestamp for passwords.
BASE_DECLARE_FEATURE(kPasswordDateLastFilled);

// Enables running the clientside form classifier to parse password forms.
BASE_DECLARE_FEATURE(kPasswordFormClientsideClassifier);

// Kill switch for dropping fullscreen and checking pointer lock before
// showing or accepting password generation popups.
BASE_DECLARE_FEATURE(kPasswordGenerationDropFullscreenAndCheckPointerLock);

// Kill switch for ignoring early accepts of password generation popups until
// the popup has been painted and the minimum display duration has elapsed.
BASE_DECLARE_FEATURE(kPasswordGenerationIgnoreEarlyAccepts);

// Enables logging the content of chrome://password-manager-internals to the
// terminal.
BASE_DECLARE_FEATURE(kPasswordManagerLogToTerminal);

// Enables the OnDeviceEncryptionMetricsReporter service which tracks
// on-device encryption states of passwords and passkeys and records
// readiness metrics.
BASE_DECLARE_FEATURE(kPasswordManagerOnDeviceEncryptionMetricsReporter);

// Killswitch for recording PasswordManager.OnDeviceEncryptionTimeToUnlock.*
// metrics.
BASE_DECLARE_FEATURE(kPasswordManagerOnDeviceEncryptionTimeToUnlockMetrics);

// Performs additional security checks wrt. the triggering frame before adding
// the "Select password" entry to the context menu.
BASE_DECLARE_FEATURE(kPasswordManualFallbackSecurityChecks);

// Doesn't trigger the password manual fallback flow for opaque origins.
// TODO(crbug.com/562276485): Clean up when launched.
BASE_DECLARE_FEATURE(kPasswordManualFallbackSkipOpaqueOrigins);

// When enabled, the user can resolve actionable errors in context during a
// password save flow.
BASE_DECLARE_FEATURE(kPasswordSaveInContextErrorResolution);
#if BUILDFLAG(IS_ANDROID)
inline constexpr int kMinGmsVersionForInFlowZuulRecovery = 263600000;
extern const base::FeatureParam<int>
    kPasswordSaveInContextErrorResolutionMinGmsVersion;
#endif

// When enabled, the user can resolve custom passphrase errors in context during
// a password save flow. Only has an effect on desktop.
BASE_DECLARE_FEATURE(kPasswordSaveInContextPassphraseErrorResolution);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
// Enables resolution of Trusted Vault encryption errors directly within the
// sign-in autofill dropdown.
BASE_DECLARE_FEATURE(kPasswordSignInInContextErrorResolution);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_ANDROID)
// When enabled, PasswordStoreAndroidBackend requests passwords in pages from
// GMS Core.
BASE_DECLARE_FEATURE(kPasswordStoreAndroidBackendPagedReads);
#endif  // BUILDFLAG(IS_ANDROID)

// Kill switch for preventing non-HTTP suggestions from being offered in
// manual fallback flows on HTTP pages.
// TODO(crbug.com/562975181): Clean up in M160.
BASE_DECLARE_FEATURE(kPreventNonHttpSuggestionsInHttpManualFallbackFlows);

// Prevents password manager from showing save/update UI on federated login.
BASE_DECLARE_FEATURE(kPreventPasswordManagerOnFederatedLogin);

// Enables publishing of the password readines metric for users with the trusted
// vault passphrase type.
BASE_DECLARE_FEATURE(kRecordPasswordReadiness);

#if !BUILDFLAG(IS_IOS)
// Kill switch for requiring browser-side generation acceptance before presaving
// a generated password.
// TODO(crbug.com/580226414): Remove once stable.
BASE_DECLARE_FEATURE(kRequireAcceptedGenerationForPresave);
#endif  // !BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// Enables "Needs access to keychain, restart chrome" bubble and banner.
BASE_DECLARE_FEATURE(kRestartToGainAccessToKeychain);
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

// Shows a tab with password change instead of bubble/settings page after
// successful password change.
BASE_DECLARE_FEATURE(kShowTabWithPasswordChangeOnSuccess);

// When enabled, `PasswordAutofillManager::OnAddPasswordFillData()` does not
// cancel an ongoing biometric authentication when the incoming fill data has
// the same origin and identical credentials, or is empty on the same origin.
// Kill switch.
BASE_DECLARE_FEATURE(kSkipBiometricReauthCancelOnUnchangedFillData);

#if BUILDFLAG(IS_ANDROID)
// When enabled, Chrome doesn't trigger its own biometric re-auth before filling
// credentials selected in Android Credential Manager, since CredMan already
// authenticates the user. Disable to restore Chrome's re-auth.
// Kill switch. TODO(crbug.com/352720504): Clean up once the CredMan re-auth is
// stable.
BASE_DECLARE_FEATURE(kSkipChromeReauthForCredMan);
#endif  // BUILDFLAG(IS_ANDROID)

// Displays at least the decryptable and never saved logins in the password
// manager
BASE_DECLARE_FEATURE(kSkipUndecryptablePasswords);

#if BUILDFLAG(IS_ANDROID)
// When enabled, the Touch To Fill sheet ignores taps that arrive too soon after
// it is shown.
// Kill switch. TODO(crbug.com/589713569): Remove in M163.
BASE_DECLARE_FEATURE(kTouchToFillPasswordInputProtection);

// When enabled, the Touch To Fill sheet names the site by the frame's origin
// instead of its URL.
// Kill switch. TODO(crbug.com/585368181): Remove in M163.
BASE_DECLARE_FEATURE(kTouchToFillSheetShowsFrameOrigin);
#endif  // BUILDFLAG(IS_ANDROID)

// Starts passwords resync when undecryptable passwords are detected.
BASE_DECLARE_FEATURE(kTriggerPasswordResyncWhenUndecryptablePasswordsDetected);

// Controls rollout of storing `PasswordString` password values encrypted in
// memory via `crypto::ProcessBoundU16String`. When disabled, `PasswordString`
// keeps the password as a plaintext `std::u16string`; when enabled, it uses
// `crypto::ProcessBoundU16String`. The choice is captured at `PasswordString`
// construction time.
// TODO(crbug.com/513276101): Remove flag after rollout completes
BASE_DECLARE_FEATURE(kUseProcessBoundPasswordString);

// When enabled, CSV password imports are parsed by the memory-safe Rust parser
// (`//components/password_manager/core/browser/import/rust`) instead of the
// C++ one. Kill switch.
// TODO(crbug.com/590020637): Remove the C++ parser and this flag once the Rust
// parser has launched.
BASE_DECLARE_FEATURE(kUseRustCsvPasswordParser);

// All features parameters in alphabetical order.

}  // namespace password_manager::features

#endif  // COMPONENTS_PASSWORD_MANAGER_CORE_BROWSER_FEATURES_PASSWORD_FEATURES_H_
