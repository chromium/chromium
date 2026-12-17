// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/features/password_features.h"

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "base/time/time.h"
#include "components/password_manager/core/browser/password_manager_buildflags.h"

namespace password_manager::features {
#if !BUILDFLAG(IS_IOS)  // Desktop and Android
BASE_FEATURE(kActorLogin, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kActorLoginConflictingPermissionCleanup,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kActorLoginLocalClassificationModel,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // !BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_IOS)  // iOS
BASE_FEATURE(kActorLogin, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kActorLoginConflictingPermissionCleanup,
             base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kActorLoginLocalClassificationModel,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_IOS)

BASE_FEATURE(kActorLoginSyncsPasswordPermissions,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kActorLoginPermissionsUi, base::FEATURE_ENABLED_BY_DEFAULT);
#endif

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kAndroidSelectPasswordContextMenu,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

BASE_FEATURE(kApplyClientsideModelPredictionsForPasswordTypes,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAutoApproveSharedPasswordUpdatesFromSameSender,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kAutofillPersonalizationAndTrustPasswordSurvey,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kBiometricTouchToFill, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kCallOnAddPasswordFillDataAsynchronously,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kCheckIfSubmittedFormIdenticalToObserved,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kClearUndecryptablePasswords,
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_IOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kClearUndecryptablePasswordsOnSync,
             "ClearUndecryptablePasswordsInSync",
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_IOS) || \
    BUILDFLAG(IS_WIN)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

#if !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID)  // Desktop
// Enabled by default in M157. Remove in or after M163.
BASE_FEATURE(kCredentialManagementUnifiedUi, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID)

BASE_FEATURE(kDestroyPasswordStoreOnProfileShutdown,
             base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_WIN)
BASE_FEATURE(kDeviceAuthenticatorWinCancel, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN)

BASE_FEATURE(kDeviceReauthRefactor, base::FEATURE_ENABLED_BY_DEFAULT);

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)  // Desktop
BASE_FEATURE(kEnablePasswordManagerMojoApiPhase2,
             base::FEATURE_ENABLED_BY_DEFAULT);
BASE_RUNTIME_MUTABLE_FEATURE(kPasskeyUnlockPromo,
                             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

BASE_FEATURE(kFallbackNoPreviewForCrossDomainCredentials,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kFetchChangePasswordUrlForPasswordChange,
#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
             // Desktop only since password change is not available on mobile.
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kFillOnAccountSelect,
             "fill-on-account-select",
             base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_IOS)
BASE_FEATURE(kIosCleanupHangingPasswordFormExtractionRequests,
             base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<int> kIosPasswordFormExtractionRequestsTimeoutMs = {
    &kIosCleanupHangingPasswordFormExtractionRequests,
    /*name=*/"period-ms", /*default_value=*/250};
#endif  // IS_IOS

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
BASE_FEATURE(kTrustedVaultDesktopUnlock, base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

BASE_FEATURE(kMarkAllCredentialsAsLeaked, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kOtpPhishGuard, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPasswordBlockCertErrorExceptions,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPasswordBlockInsecureContent, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPasswordBlockOpaqueOrigins, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPasswordCheckFillingEnabledBeforeFill,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kPassDeletionOriginToAndroidBackend,
             base::FEATURE_ENABLED_BY_DEFAULT);

const base::FeatureParam<int> kPassDeletionOriginMinGmsVersion = {
    &kPassDeletionOriginToAndroidBackend, "min_gms_version", 261630000};
#endif  // BUILDFLAG(IS_ANDROID)

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
BASE_FEATURE(kManagePasswordsBubbleScrollableList,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPasswordBubbleSuppressInFullscreen,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPasswordCompromiseWarningInDetailsCard,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

// Enables the actor PasswordChangeTool.
BASE_FEATURE(kChangePasswordTool, base::FEATURE_DISABLED_BY_DEFAULT);

// Enabled by default in M161. Remove in or after M164.
BASE_FEATURE(kPasswordDateLastFilled, base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPasswordFormClientsideClassifier,
#if BUILDFLAG(IS_IOS)
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kPasswordGenerationDropFullscreenAndCheckPointerLock,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPasswordGenerationIgnoreEarlyAccepts,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPasswordManagerLogToTerminal, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kPasswordManagerOnDeviceEncryptionMetricsReporter,
#if BUILDFLAG(IS_ANDROID)
             // TODO(crbug.com/540854648): Re-enable on Android once empty
             // passkey security domains no longer trigger backend requests.
             base::FEATURE_DISABLED_BY_DEFAULT
#else
             base::FEATURE_ENABLED_BY_DEFAULT
#endif
);

BASE_FEATURE(kPasswordManagerOnDeviceEncryptionTimeToUnlockMetrics,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPasswordManualFallbackSecurityChecks,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPasswordManualFallbackSkipOpaqueOrigins,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPasswordSaveInContextErrorResolution,
#if BUILDFLAG(IS_IOS)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);
#if BUILDFLAG(IS_ANDROID)
const base::FeatureParam<int>
    kPasswordSaveInContextErrorResolutionMinGmsVersion = {
        &kPasswordSaveInContextErrorResolution, "min_gms_version",
        kMinGmsVersionForInFlowZuulRecovery};
#endif

BASE_FEATURE(kPasswordSaveInContextPassphraseErrorResolution,
             base::FEATURE_DISABLED_BY_DEFAULT);

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) || \
    BUILDFLAG(IS_CHROMEOS)
BASE_FEATURE(kPasswordSignInInContextErrorResolution,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX) ||
        // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kPasswordStoreAndroidBackendPagedReads,
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

BASE_FEATURE(kPreventNonHttpSuggestionsInHttpManualFallbackFlows,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kPreventPasswordManagerOnFederatedLogin,
             base::FEATURE_DISABLED_BY_DEFAULT);

// Remove in or after M155.
BASE_FEATURE(kRecordPasswordReadiness, base::FEATURE_ENABLED_BY_DEFAULT);

#if !BUILDFLAG(IS_IOS)
BASE_FEATURE(kRequireAcceptedGenerationForPresave,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // !BUILDFLAG(IS_IOS)

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
BASE_FEATURE(kRestartToGainAccessToKeychain,
#if BUILDFLAG(IS_MAC)
             base::FEATURE_ENABLED_BY_DEFAULT);
#else
             base::FEATURE_DISABLED_BY_DEFAULT);
#endif
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

BASE_FEATURE(kShowTabWithPasswordChangeOnSuccess,
             base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kSkipBiometricReauthCancelOnUnchangedFillData,
             base::FEATURE_ENABLED_BY_DEFAULT);

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kSkipChromeReauthForCredMan, base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

BASE_FEATURE(kSkipUndecryptablePasswords,
#if BUILDFLAG(IS_WIN)
             base::FEATURE_ENABLED_BY_DEFAULT
#else
             base::FEATURE_DISABLED_BY_DEFAULT
#endif
);

#if BUILDFLAG(IS_ANDROID)
BASE_FEATURE(kTouchToFillPasswordInputProtection,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kTouchToFillSheetShowsFrameOrigin,
             base::FEATURE_ENABLED_BY_DEFAULT);
#endif  // BUILDFLAG(IS_ANDROID)

BASE_FEATURE(kTriggerPasswordResyncWhenUndecryptablePasswordsDetected,
             base::FEATURE_ENABLED_BY_DEFAULT);

BASE_FEATURE(kUseProcessBoundPasswordString, base::FEATURE_DISABLED_BY_DEFAULT);

BASE_FEATURE(kUseRustCsvPasswordParser, base::FEATURE_DISABLED_BY_DEFAULT);

}  // namespace password_manager::features
