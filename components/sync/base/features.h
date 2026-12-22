// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SYNC_BASE_FEATURES_H_
#define COMPONENTS_SYNC_BASE_FEATURES_H_

#include "base/feature_list.h"
#include "base/metrics/field_trial_params.h"
#include "build/build_config.h"

namespace syncer {

// Customizes the delay of a deferred sync startup.
// Note from 04/2024: The first attempt to roll this out on 05/2023 ran into
// performance regressions (go/deferred-startup-experiment-metrics, sorry
// Googlers only). It might still be possible to launch by investigating and
// fixing the performance issues. crbug.com/40872516 tracks that.
BASE_DECLARE_FEATURE(kDeferredSyncStartupCustomDelay);
inline constexpr base::FeatureParam<int>
    kDeferredSyncStartupCustomDelayInSeconds{
        &kDeferredSyncStartupCustomDelay,
        "DeferredSyncStartupCustomDelayInSeconds", 1};

// Enables syncing comments for shared contexts.
BASE_DECLARE_FEATURE(kSyncSharedComment);

// Enables syncing of AI threads across devices.
BASE_DECLARE_FEATURE(kSyncAIThread);

// Enables syncing of contextual tasks.
BASE_DECLARE_FEATURE(kSyncContextualTask);

// Enables syncing of Gemini threads across devices.
BASE_DECLARE_FEATURE(kSyncGeminiThread);

// Enables syncing of Encrypted Tab Context across devices.
BASE_DECLARE_FEATURE(kSyncEncryptedTabContext);

#if BUILDFLAG(IS_IOS)
// Enables syncing of themes across iOS devices.
BASE_DECLARE_FEATURE(kSyncThemesIos);
#endif  // BUILDFLAG(IS_IOS)

// Enables syncing of New Tab Page customization themes on Android.
BASE_DECLARE_FEATURE(kNewTabPageCustomizationThemeSync);

// Enables syncing of usage metadata for loyalty cards.
BASE_DECLARE_FEATURE(kSyncLoyaltyCardMetadata);

// Enables syncing Notebooks.
BASE_DECLARE_FEATURE(kSyncNotebook);

// Enables syncing history journeys.
BASE_DECLARE_FEATURE(kSyncJourney);

// Enables syncing entity suppression records for Autofill AI.
BASE_DECLARE_FEATURE_WITH_COUNTRY_RESTRICTIONS(kSyncAutofillEntitySuppression);

#if BUILDFLAG(IS_CHROMEOS)
// Do not use this flag directly. Use
// IsContactInfoDataTypeForCustomPassphraseUsersEnabled() instead.
BASE_DECLARE_FEATURE(kSyncEnableContactInfoDataTypeForCustomPassphraseUsers);
#endif  // BUILDFLAG(IS_CHROMEOS)

// If enabled, the Contact Info data type will be enabled for users with custom
// passphrase.
bool IsContactInfoDataTypeForCustomPassphraseUsersEnabled();

BASE_DECLARE_FEATURE(kSyncEnableContactInfoDataTypeForDasherUsers);

// AutofillAi is launched globally on desktop, but restricted to certain
// countries on mobile.
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
#define DECLARE_SYNC_AUTOFILL_AI_FEATURE(feature_name) \
  BASE_DECLARE_FEATURE_WITH_COUNTRY_RESTRICTIONS(feature_name)
#else
#define DECLARE_SYNC_AUTOFILL_AI_FEATURE(feature_name) \
  BASE_DECLARE_FEATURE(feature_name)
#endif

// Enables syncing of settings from the user's account.
DECLARE_SYNC_AUTOFILL_AI_FEATURE(kSyncAccountSettings);

// Enables syncing of valuables from the user's account.
#if BUILDFLAG(IS_IOS)
DECLARE_SYNC_AUTOFILL_AI_FEATURE(kSyncAutofillValuable);
#endif

// Enables syncing of usage metadata from Google Wallet passes.
DECLARE_SYNC_AUTOFILL_AI_FEATURE(kSyncAutofillValuableMetadata);

// Enables syncing of flight reservations coming from Google Wallet.
DECLARE_SYNC_AUTOFILL_AI_FEATURE(kSyncWalletFlightReservations);

// Enables syncing of vehicle registrations coming from Google Wallet.
DECLARE_SYNC_AUTOFILL_AI_FEATURE(kSyncWalletVehicleRegistrations);

#undef DECLARE_SYNC_AUTOFILL_AI_FEATURE

// If enabled, the spellcheck custom dictionary will keep the account dictionary
// separate from the local dictionary.
// TODO(crbug.com/443954137): This feature doesn't yet do anything. Implement
// the local and account data separation behind this feature flag.
BASE_DECLARE_FEATURE(kSpellcheckSeparateLocalAndAccountDictionaries);

// If enabled, sync-the-transport will auto-start (avoid deferring startup) if
// sync metadata isn't available (i.e. initial sync never completed).
BASE_DECLARE_FEATURE(kSyncAlwaysForceImmediateStartIfTransportDataMissing);

// If enabled, the local change nudge delays for single-client users are
// increased by some factor, specified via the FeatureParam below.
BASE_DECLARE_FEATURE(kSyncIncreaseNudgeDelayForSingleClient);

inline constexpr base::FeatureParam<double>
    kSyncIncreaseNudgeDelayForSingleClientFactor{
        &kSyncIncreaseNudgeDelayForSingleClient,
        "SyncIncreaseNudgeDelayForSingleClientFactor", 2.0};

#if BUILDFLAG(IS_ANDROID)
// If enabled, the error message to unlock passwords is shown for longer.
BASE_DECLARE_FEATURE(kSyncTrustedVaultErrorMessageDuration);
#endif  // BUILDFLAG(IS_ANDROID)

// If enabled, use the access token propagated from SyncSchedulerImpl through
// SyncCycle rather than reading from ServerConnectionManager's cache.
BASE_DECLARE_FEATURE(kSyncUsePropagatedAccessToken);

#if BUILDFLAG(IS_ANDROID)
// If enabled, search engines and site search will be synced on Android LFF.
BASE_DECLARE_FEATURE(kSyncSearchEnginesAndroidLFF);

// If enabled, ignores the value set in sessions_invalidations_enabled_ and
// always registers for sessions invalidations.
BASE_DECLARE_FEATURE(kAlwaysRegisterSessionsInvalidationsAndroid);
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
// Feature flag for ChromeOS only to estimate new sign-in users population.
BASE_DECLARE_FEATURE(kEstimateNewSignInUsersWithFinchAvailablePopulation);
#endif  // BUILDFLAG(IS_CHROMEOS)

// If enabled, disambiguates duplicate device display names using release
// channel labels (e.g., "(Canary)").
BASE_DECLARE_FEATURE(kSyncDisambiguateDeviceNamesWithChannel);

// Authenticate the Initialization Vector (IV) in Nigori encryption.
BASE_DECLARE_FEATURE(kSyncNigoriAuthenticateIV);

// If enabled, migrates users with deprecated IMPLICIT_PASSPHRASE to
// KEYSTORE_PASSPHRASE (if encrypt_everything is false) or
// CUSTOM_PASSPHRASE (if encrypt_everything is true).
BASE_DECLARE_FEATURE(kSyncMigrateFromImplicitPassphrase);

// If enabled, treats the deprecated IMPLICIT_PASSPHRASE passphrase type as
// invalid (unknown) when reading NigoriSpecifics, local Nigori storage, or
// cached passphrase type prefs.
BASE_DECLARE_FEATURE(kSyncDisallowImplicitPassphrase);

// If enabled, replaces the cross-user sharing key pair when upgrading to a
// custom passphrase or trusted vault passphrase.
BASE_DECLARE_FEATURE(kSyncReplaceCrossUserSharingKeyOnPassphraseUpgrade);

// When enabled, on-disk LoopbackServer state is migrated to use client tag
// hash and deterministic server IDs for bookmarks.
BASE_DECLARE_FEATURE(kSyncMigrateLoopbackServerBookmarksToClientTagHash);

#if !BUILDFLAG(IS_CHROMEOS)
// If enabled, prevents registration of controllers for APPS and APP_SETTINGS
// data types. Used as a kill switch during deprecation.
BASE_DECLARE_FEATURE(kSyncDoNotSyncAppsAndAppSettings);

// If enabled, wipes existing APPS and APP_SETTINGS data and metadata from
// DataTypeStore on startup.
// TODO(crbug.com/40267153): Enabled by default in October 2026; remove in a
// year (around October 2027).
BASE_DECLARE_FEATURE(kSyncWipeAppsAndAppSettingsData);
#endif  // !BUILDFLAG(IS_CHROMEOS)

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)
// Enables the "Device tab visibility" subpage in Chrome Settings to choose
// which synced devices appear in cross-device tab lists.
BASE_DECLARE_FEATURE(kDeviceTabVisibilitySettings);

// Adds a top-level "Device tabs" entry to the desktop app menu that lists open
// tabs from the user's other devices, and removes them from the History
// submenu.
BASE_DECLARE_FEATURE(kCrossDeviceTabsInAppMenu);

// Customizes the top-level label and icon of the desktop app menu's
// cross-device tabs entry when exactly one remote device is visible.
BASE_DECLARE_FEATURE(kCrossDeviceTabsInAppMenuNaming);

// Label variant for `kCrossDeviceTabsInAppMenuNaming`.
enum class CrossDeviceTabsInAppMenuNamingVariant {
  kFormFactor,
  kDeviceModel,
};

inline constexpr base::FeatureParam<CrossDeviceTabsInAppMenuNamingVariant>::
    Option kCrossDeviceTabsInAppMenuNamingVariantOptions[] = {
        {CrossDeviceTabsInAppMenuNamingVariant::kFormFactor, "form_factor"},
        {CrossDeviceTabsInAppMenuNamingVariant::kDeviceModel, "device_model"},
};

inline constexpr base::FeatureParam<CrossDeviceTabsInAppMenuNamingVariant>
    kCrossDeviceTabsInAppMenuNamingVariant{
        &kCrossDeviceTabsInAppMenuNaming, "variant",
        CrossDeviceTabsInAppMenuNamingVariant::kFormFactor,
        &kCrossDeviceTabsInAppMenuNamingVariantOptions};
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_IOS)

// If enabled, tracks metrics about the user's storage of data on other devices.
BASE_DECLARE_FEATURE(kSyncRecordDeviceStatisticsMetrics);

// If enabled, adds random jitter to the scheduled time for recording device
// statistics metrics.
BASE_DECLARE_FEATURE(kSyncRecordDeviceStatisticsMetricsJitter);

// If enabled, converges Send Tab to Self (entries, target devices, Android
// notifications and tab card data, and ChromeOS Birch), `DeviceInfoPrefs` local
// cache GUID retention (shared across Sync consumers), and foreign sessions
// returned by `OpenTabsUIDelegate::GetAllForeignSessions()` and
// `GetAllForeignSessionLastModifiedTimes()` to a 14-day expiration threshold
// instead of 10 and 28 days. `SessionSyncBridge` garbage collection remains at
// 28 days so foreign session filtering stays client-local and non-destructive.
BASE_DECLARE_FEATURE(kSyncCrossDevice14DayExpiry);

// If enabled, disables the local sync backend (a.k.a. roaming profiles),
// causing the RoamingProfileSupportEnabled enterprise policy and the
// --enable-local-sync-backend command-line switch to be ignored.
BASE_DECLARE_FEATURE(kSyncDisableLocalSyncBackend);

// If enabled, `SyncSessionDurationsMetricsRecorder` treats browser sign-in
// status as unknown until refresh tokens finish loading when a primary account
// exists, avoiding premature auth-error session duration samples at startup.
BASE_DECLARE_FEATURE(kSyncSessionDurationsWaitForRefreshTokens);

}  // namespace syncer

#endif  // COMPONENTS_SYNC_BASE_FEATURES_H_
