// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync_preferences/common_syncable_prefs_database.h"

#include <string_view>

#include "base/containers/fixed_flat_map.h"
#include "base/containers/fixed_flat_set.h"
#include "base/feature_list.h"
#include "build/build_config.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/bookmarks/common/bookmark_pref_names.h"
#include "components/browsing_data/core/pref_names.h"
#include "components/commerce/core/pref_names.h"
#include "components/content_settings/core/common/pref_names.h"
#include "components/contextual_search/pref_names.h"
#include "components/desktop_to_mobile_promos/pref_names.h"
#include "components/language/core/browser/pref_names.h"
#include "components/metrics/demographics/user_demographics.h"
#include "components/metrics/metrics_pref_names.h"
#include "components/ntp_tiles/custom_links_pref_names.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/password_manager/core/common/password_manager_pref_names.h"
#include "components/payments/core/payment_prefs.h"
#include "components/safe_browsing/core/common/safe_browsing_prefs.h"
#include "components/saved_tab_groups/public/pref_names.h"
#include "components/sharing_message/pref_names.h"
#include "components/site_token_provider/site_token_provider_prefs.h"
#include "components/subscription_eligibility/subscription_eligibility_prefs.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/features.h"
#include "components/sync_preferences/cross_device_pref_tracker/prefs/cross_device_pref_names.h"
#include "components/translate/core/browser/translate_pref_names.h"
#include "components/translate/core/browser/translate_prefs.h"
#include "components/variations/service/google_groups_manager_prefs.h"
#include "components/web_distiller/core/pref_names.h"

namespace sync_preferences {

namespace {
// Not an enum class to ease cast to int.
namespace syncable_prefs_ids {
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused. When adding a new entry, append the
// enumerator to the end and add it to the `SyncablePref` enum in
// tools/metrics/histograms/metadata/sync/enums.xml. When removing an unused
// enumerator, comment it out here, making it clear the value was previously
// used, and add "(obsolete)" to the corresponding entry in enums.xml.
// LINT.IfChange(CommonSyncablePref)
enum {
  kSyncablePrefForTesting = 0,  // For tests.
  kAutofillCreditCardEnabled = 1,
  // kAutofillEnabledDeprecated = 2, (deprecated)
  kAutofillHasSeenIban = 3,
  // kAutofillIbanEnabled = 4,  (obsolete).
  kAutofillLastVersionDeduped = 5,
  // kAutofillLastVersionDisusedAddressesDeleted = 6, (deprecated)
  kAutofillProfileEnabled = 7,
  kShowAppsShortcutInBookmarkBar = 8,
  kShowBookmarkBar = 9,
  kShowManagedBookmarksInBookmarkBar = 10,
  // kClearBrowsingDataHistoryNoticeShownTimes = 11, (was never actually synced)
  // kDeleteBrowsingHistory = 12, (no longer synced)
  // kDeleteBrowsingHistoryBasic = 13, (no longer synced)
  // kDeleteCache = 14, (no longer synced)
  // kDeleteCacheBasic = 15, (no longer synced)
  // kDeleteCookies = 16, (no longer synced)
  // kDeleteCookiesBasic = 17, (no longer synced)
  // kDeleteDownloadHistory = 18, (no longer synced)
  // kDeleteFormData = 19, (no longer synced)
  // kDeleteHostedAppsData = 20, (no longer synced)
  // kDeletePasswords = 21, (no longer synced)
  // kDeleteSiteSettings = 22, (no longer synced)
  // kDeleteTimePeriod = 23, (no longer synced)
  // kDeleteTimePeriodBasic = 24, (no longer synced)
  kLastClearBrowsingDataTime = 25,
  // kPreferencesMigratedToBasic = 26, (deprecated)
  kPriceEmailNotificationsEnabled = 27,
  // kFont = 28, (deprecated)
  // kOfferReaderMode = 29, (deprecated)
  // kReaderForAccessibility = 30, (deprecated)
  // kTheme = 31, (deprecated)
  kAcceptLanguages = 32,
  // kApplicationLocale = 33,  (moved to chrome_syncable_prefs_database.cc)
  kSelectedLanguages = 34,
  kSyncDemographicsPrefName = 35,
  kCustomLinksInitialized = 36,
  kCustomLinksList = 37,
  kKeywordSpaceTriggeringEnabled = 38,
  kCredentialsEnableAutosignin = 39,
  kCredentialsEnableService = 40,
  kPasswordDismissCompromisedAlertEnabled = 41,
  kPasswordLeakDetectionEnabled = 42,
  // kSyncedLastTimePasswordCheckCompleted = 43, (deprecated)
  kWasAutoSignInFirstRunExperienceShown = 44,
  kCanMakePaymentEnabled = 45,
  kAccountTailoredSecurityUpdateTimestamp = 46,
  kCookieControlsMode = 47,
  kSafeBrowsingEnabled = 48,
  // kSyncedDefaultSearchProviderGUID = 49, (deprecated)
  kPrefForceTriggerTranslateCount = 50,
  // kPrefNeverPromptSitesDeprecated = 51, (deprecated)
  kPrefTranslateAcceptedCount = 52,
  kPrefTranslateAutoAlwaysCount = 53,
  kPrefTranslateAutoNeverCount = 54,
  kPrefTranslateDeniedCount = 55,
  // kPrefTranslateIgnoredCount = 56, (no longer synced)
  kBlockedLanguages = 57,
  kOfferTranslateEnabled = 58,
  kPrefAlwaysTranslateList = 59,
  kPrefNeverPromptSitesWithTime = 60,
  kPrefTranslateRecentTarget = 61,
  kDogfoodGroupsSyncPrefName = 62,
  kSyncableMergeableDictPrefForTesting = 63,  // For tests.
  kAutofillPaymentCvcStorage = 64,
  // kDeleteTimePeriodV2 = 65, (no longer synced)
  // kDeleteTimePeriodV2Basic = 66, (no longer synced)
  kSyncableMergeableListPrefForTesting = 67,         // For tests.
  kSyncableHistorySensitiveListPrefForTesting = 68,  // For tests.
  kAutofillPaymentCardBenefits = 69,
  // kCloseTabs = 70, (no longer synced)
  kShowTabGroupsInBookmarkBar = 71,
  kFacilitatedPaymentsPix = 72,
  kSyncableTabGroups = 73,
  kAutoPinNewTabGroups = 74,
  kShowGoogleLensShortcut = 75,
  // kSharingVapidKey = 76, (deprecated)
  // kFirstPlusAddressCreationTime = 77, (deprecated)
  // kLastPlusAddressFillingTime = 78, (deprecated)
  kSafeBrowsingEnhanced = 79,
  kFacilitatedPaymentsEwallet = 80,
  kAutofillBnplEnabled = 81,
  kAutofillHasSeenBnpl = 82,
  kAutomaticPasskeyUpgrades = 83,
  kSyncablePriorityPrefForTesting = 84,               // For tests.
  kSyncableAlwaysSyncingPriorityPrefForTesting = 85,  // For tests.
  kFacilitatedPaymentsPixAccountLinking = 86,
  kShowSearchTools = 87,
  kAutofillHomeMetadata = 88,
  kAutofillWorkMetadata = 89,
  kFacilitatedPaymentsA2AEnabled = 90,
  kFacilitatedPaymentsA2ATriggeredOnce = 91,
  // kFingerprintingProtectionEnabled = 92, (deprecated)
  kAutofillNameAndEmailProfileSignature = 93,
  kAutofillNameAndEmailProfileNotSelectedCounter = 94,
  kAutofillAiLastVersionDeduped = 96,
  kCrossDeviceOmniboxIsInBottomPosition = 97,
  kAutofillWasNameAndEmailProfileUsed = 98,
  kCrossDeviceCrossPlatformPromosIOS16thActiveDay = 99,
  kCrossDeviceSafetyCheckHomeModuleEnabled = 100,
  kAutofillAiIdentityEntitiesEnabled = 101,
  kAutofillAiTravelEntitiesEnabled = 102,
  kCrossDeviceTabResumptionHomeModuleEnabled = 103,
  kAutofillAmountExtractionAiTermsSeen = 104,
  kCrossDevicePriceTrackingHomeModuleEnabled = 105,
  kCrossDeviceMostVisitedHomeModuleEnabled = 106,
  kCrossDeviceTipsHomeModuleEnabled = 107,
  kCrossDeviceMagicStackHomeModuleEnabled = 108,
  kShowAiModeOmniboxButton = 109,
  // kAutofillAiSyncedOptInStatus = 110, (deprecated)
  kIOSPromoReminder = 111,
  kAutofillAiReauthBeforeViewingSensitiveData = 112,
  // kDriveDisclaimerAccepted = 113,  // (deprecated)
  kAutofillAiShoppingEntitiesEnabled = 114,
  kPrefTranslateRecentTargets = 115,
  kBookmarkBarVisibilityState = 116,
  kSyncableAccountScopedPrefForTesting = 117,  // For tests.
  // kAutofillAtMemoryTriggerInfo = 118, (deprecated)
  kAutofillGmailOtpFillingEnabled = 119,
  kAutofillGmailOtpFillingActivationDismissalTimestamp = 120,
  kDriveConsentState = 121,
  kAutofillAiPrivateInferenceOptInStatus = 122,
  kAutofillWalletReminderNoticeShown = 123,
  // kAutofillAtMemoryDoubleCtrlTriggerEnabled = 124, (deprecated)
  // kAutofillAtMemoryShortcut = 125, (deprecated)
  kSubscriptionEligibilitySubscriptionBenefits = 126,
  kCustomLinksInitializedMobile = 127,
  kCustomLinksListMobile = 128,
  kSiteTokenProviderPref = 129,
  kReaderForAccessibility = 130,
  kSafeBrowsingNoProtectionDisabledTimestamp = 131,
  kSafeBrowsingPreNoProtectionState = 132,
  kSafeBrowsingNoProtectionDisabledPermanently = 133,
  kSafeBrowsingNoProtectionReminderDismissed = 134,
  kSafeBrowsingNoProtectionReminderLastShown = 135,
  kSafeBrowsingNoProtectionReminderCount = 136,
  kAutofillOffersAndLoyaltyCardsEnabled = 137,
  kAutofillNameAndEmailProfileSignatureV2 = 138,
  kRemoteActorManualAuthSaveToGpmDefault = 139,
  // New entries should be added above this line.
  kSubscriptionEligibilityAiSubscriptionTier =
      100338,  // (different ID as it's a move from //chrome)
  // See components/sync_preferences/README.md about adding new entries here.
  // vvvvv IMPORTANT! vvvvv
  // Note to the reviewer: IT IS YOUR RESPONSIBILITY to ensure that new syncable
  // prefs follow privacy guidelines! See the readme file linked above for
  // guidance and escalation path in case anything is unclear.
  // ^^^^^ IMPORTANT! ^^^^^
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/sync/enums.xml:CommonSyncablePref)
}  // namespace syncable_prefs_ids

// List of syncable preferences common across platforms.
constexpr auto kCommonSyncablePrefsAllowlist =
    base::MakeFixedFlatMap<std::string_view, SyncablePrefMetadata>({
        {autofill::prefs::kAutofillCreditCardEnabled,
         {syncable_prefs_ids::kAutofillCreditCardEnabled, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillOffersAndLoyaltyCardsEnabled,
         {syncable_prefs_ids::kAutofillOffersAndLoyaltyCardsEnabled,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillHasSeenIban,
         {syncable_prefs_ids::kAutofillHasSeenIban, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillLastVersionDeduped,
         {syncable_prefs_ids::kAutofillLastVersionDeduped, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillAiIdentityEntitiesEnabled,
         {syncable_prefs_ids::kAutofillAiIdentityEntitiesEnabled,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillAiShoppingEntitiesEnabled,
         {syncable_prefs_ids::kAutofillAiShoppingEntitiesEnabled,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillAiLastVersionDeduped,
         {syncable_prefs_ids::kAutofillAiLastVersionDeduped,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillAiTravelEntitiesEnabled,
         {syncable_prefs_ids::kAutofillAiTravelEntitiesEnabled,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID) || \
    BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_IOS)
        {autofill::prefs::kAutofillAiReauthBeforeViewingSensitiveData,
         {syncable_prefs_ids::kAutofillAiReauthBeforeViewingSensitiveData,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
#endif
        {autofill::prefs::kAutofillProfileEnabled,
         {syncable_prefs_ids::kAutofillProfileEnabled, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillNameAndEmailProfileSignature,
         {syncable_prefs_ids::kAutofillNameAndEmailProfileSignature,
          syncer::PRIORITY_PREFERENCES,
          PrefSensitivity::kExemptFromUserControlWhileSignedIn,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillNameAndEmailProfileSignatureV2,
         {syncable_prefs_ids::kAutofillNameAndEmailProfileSignatureV2,
          syncer::PRIORITY_PREFERENCES,
          PrefSensitivity::kExemptFromUserControlWhileSignedIn,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillNameAndEmailProfileNotSelectedCounter,
         {syncable_prefs_ids::kAutofillNameAndEmailProfileNotSelectedCounter,
          syncer::PRIORITY_PREFERENCES,
          PrefSensitivity::kExemptFromUserControlWhileSignedIn,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillWasNameAndEmailProfileUsed,
         {syncable_prefs_ids::kAutofillWasNameAndEmailProfileUsed,
          syncer::PRIORITY_PREFERENCES,
          PrefSensitivity::kExemptFromUserControlWhileSignedIn,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {bookmarks::prefs::kShowAppsShortcutInBookmarkBar,
         {syncable_prefs_ids::kShowAppsShortcutInBookmarkBar,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {bookmarks::prefs::kShowTabGroupsInBookmarkBar,
         {syncable_prefs_ids::kShowTabGroupsInBookmarkBar, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {bookmarks::prefs::kShowBookmarkBar,
         {syncable_prefs_ids::kShowBookmarkBar, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {bookmarks::prefs::kShowManagedBookmarksInBookmarkBar,
         {syncable_prefs_ids::kShowManagedBookmarksInBookmarkBar,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {bookmarks::prefs::kBookmarkBarVisibilityState,
         {syncable_prefs_ids::kBookmarkBarVisibilityState, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {browsing_data::prefs::kLastClearBrowsingDataTime,
         {syncable_prefs_ids::kLastClearBrowsingDataTime, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {commerce::kPriceEmailNotificationsEnabled,
         {syncable_prefs_ids::kPriceEmailNotificationsEnabled,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {language::prefs::kAcceptLanguages,
         {syncable_prefs_ids::kAcceptLanguages, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {language::prefs::kSelectedLanguages,
         {syncable_prefs_ids::kSelectedLanguages, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {metrics::kSyncDemographicsPrefName,
         {syncable_prefs_ids::kSyncDemographicsPrefName,
          syncer::PRIORITY_PREFERENCES,
          PrefSensitivity::kExemptFromUserControlWhileSignedIn,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {ntp_tiles::prefs::kCustomLinksInitialized,
         {syncable_prefs_ids::kCustomLinksInitialized, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {ntp_tiles::prefs::kCustomLinksList,
         {syncable_prefs_ids::kCustomLinksList, syncer::PREFERENCES,
          PrefSensitivity::kSensitiveRequiresHistory, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {ntp_tiles::prefs::kCustomLinksInitializedMobile,
         {syncable_prefs_ids::kCustomLinksInitializedMobile,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {ntp_tiles::prefs::kCustomLinksListMobile,
         {syncable_prefs_ids::kCustomLinksListMobile, syncer::PREFERENCES,
          PrefSensitivity::kSensitiveRequiresHistory, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {omnibox::kKeywordSpaceTriggeringEnabled,
         {syncable_prefs_ids::kKeywordSpaceTriggeringEnabled,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {omnibox::kShowGoogleLensShortcut,
         {syncable_prefs_ids::kShowGoogleLensShortcut, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {password_manager::prefs::kCredentialsEnableAutosignin,
         {syncable_prefs_ids::kCredentialsEnableAutosignin,
          syncer::PRIORITY_PREFERENCES, PrefSensitivity::kNone,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {password_manager::prefs::kCredentialsEnableService,
         {syncable_prefs_ids::kCredentialsEnableService,
          syncer::PRIORITY_PREFERENCES, PrefSensitivity::kNone,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {password_manager::prefs::kAutomaticPasskeyUpgrades,
         {syncable_prefs_ids::kAutomaticPasskeyUpgrades,
          syncer::PRIORITY_PREFERENCES, PrefSensitivity::kNone,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {password_manager::prefs::kRemoteActorManualAuthSaveToGpmDefault,
         {syncable_prefs_ids::kRemoteActorManualAuthSaveToGpmDefault,
          syncer::PRIORITY_PREFERENCES, PrefSensitivity::kNone,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {password_manager::prefs::kPasswordDismissCompromisedAlertEnabled,
         {syncable_prefs_ids::kPasswordDismissCompromisedAlertEnabled,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {password_manager::prefs::kPasswordLeakDetectionEnabled,
         {syncable_prefs_ids::kPasswordLeakDetectionEnabled,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {password_manager::prefs::kWasAutoSignInFirstRunExperienceShown,
         {syncable_prefs_ids::kWasAutoSignInFirstRunExperienceShown,
          syncer::PRIORITY_PREFERENCES, PrefSensitivity::kNone,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {payments::kPaymentMethodQueriesEnabled,
         {syncable_prefs_ids::kCanMakePaymentEnabled, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {prefs::kAccountTailoredSecurityUpdateTimestamp,
         {syncable_prefs_ids::kAccountTailoredSecurityUpdateTimestamp,
          syncer::PRIORITY_PREFERENCES, PrefSensitivity::kNone,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {prefs::kCookieControlsMode,
         {syncable_prefs_ids::kCookieControlsMode, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {prefs::kCrossDeviceCrossPlatformPromosIOS16thActiveDay,
         {syncable_prefs_ids::kCrossDeviceCrossPlatformPromosIOS16thActiveDay,
          syncer::PREFERENCES, PrefSensitivity::kNone,
          MergeBehavior::kMergeableDict, WriteBehavior::kWriteToBoth}},
        {prefs::kCrossDeviceMagicStackHomeModuleEnabled,
         {syncable_prefs_ids::kCrossDeviceMagicStackHomeModuleEnabled,
          syncer::PREFERENCES, PrefSensitivity::kNone,
          MergeBehavior::kMergeableDict, WriteBehavior::kWriteToBoth}},
        {prefs::kCrossDeviceMostVisitedHomeModuleEnabled,
         {syncable_prefs_ids::kCrossDeviceMostVisitedHomeModuleEnabled,
          syncer::PREFERENCES, PrefSensitivity::kNone,
          MergeBehavior::kMergeableDict, WriteBehavior::kWriteToBoth}},
        {prefs::kCrossDeviceOmniboxIsInBottomPosition,
         {syncable_prefs_ids::kCrossDeviceOmniboxIsInBottomPosition,
          syncer::PREFERENCES, PrefSensitivity::kNone,
          MergeBehavior::kMergeableDict, WriteBehavior::kWriteToBoth}},
        {prefs::kCrossDevicePriceTrackingHomeModuleEnabled,
         {syncable_prefs_ids::kCrossDevicePriceTrackingHomeModuleEnabled,
          syncer::PREFERENCES, PrefSensitivity::kNone,
          MergeBehavior::kMergeableDict, WriteBehavior::kWriteToBoth}},
        {prefs::kCrossDeviceSafetyCheckHomeModuleEnabled,
         {syncable_prefs_ids::kCrossDeviceSafetyCheckHomeModuleEnabled,
          syncer::PREFERENCES, PrefSensitivity::kNone,
          MergeBehavior::kMergeableDict, WriteBehavior::kWriteToBoth}},
        {prefs::kCrossDeviceTabResumptionHomeModuleEnabled,
         {syncable_prefs_ids::kCrossDeviceTabResumptionHomeModuleEnabled,
          syncer::PREFERENCES, PrefSensitivity::kNone,
          MergeBehavior::kMergeableDict, WriteBehavior::kWriteToBoth}},
        {prefs::kCrossDeviceTipsHomeModuleEnabled,
         {syncable_prefs_ids::kCrossDeviceTipsHomeModuleEnabled,
          syncer::PREFERENCES, PrefSensitivity::kNone,
          MergeBehavior::kMergeableDict, WriteBehavior::kWriteToBoth}},
        {prefs::kSafeBrowsingEnabled,
         {syncable_prefs_ids::kSafeBrowsingEnabled, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {tab_groups::prefs::kAutoPinNewTabGroups,
         {syncable_prefs_ids::kAutoPinNewTabGroups, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {translate::TranslatePrefs::kPrefForceTriggerTranslateCount,
         {syncable_prefs_ids::kPrefForceTriggerTranslateCount,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {translate::TranslatePrefs::kPrefTranslateAcceptedCount,
         {syncable_prefs_ids::kPrefTranslateAcceptedCount, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
        {translate::TranslatePrefs::kPrefTranslateAutoAlwaysCount,
         {syncable_prefs_ids::kPrefTranslateAutoAlwaysCount,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {translate::TranslatePrefs::kPrefTranslateAutoNeverCount,
         {syncable_prefs_ids::kPrefTranslateAutoNeverCount, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_IOS)
        {translate::TranslatePrefs::kPrefTranslateDeniedCount,
         {syncable_prefs_ids::kPrefTranslateDeniedCount, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {translate::prefs::kBlockedLanguages,
         {syncable_prefs_ids::kBlockedLanguages, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {translate::prefs::kOfferTranslateEnabled,
         {syncable_prefs_ids::kOfferTranslateEnabled, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {translate::prefs::kPrefAlwaysTranslateList,
         {syncable_prefs_ids::kPrefAlwaysTranslateList, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {translate::prefs::kPrefNeverPromptSitesWithTime,
         {syncable_prefs_ids::kPrefNeverPromptSitesWithTime,
          syncer::PREFERENCES, PrefSensitivity::kSensitiveRequiresHistory,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {translate::prefs::kPrefTranslateRecentTarget,
         {syncable_prefs_ids::kPrefTranslateRecentTarget, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {translate::prefs::kPrefTranslateRecentTargets,
         {syncable_prefs_ids::kPrefTranslateRecentTargets, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
// For Ash, the OS_PRIORITY_PREFERENCES equivalent is defined in
// chrome/browser/sync/prefs/chrome_syncable_prefs_database.cc instead.
#if !BUILDFLAG(IS_CHROMEOS)
        {variations::kDogfoodGroupsSyncPrefName,
         {syncable_prefs_ids::kDogfoodGroupsSyncPrefName,
          syncer::PRIORITY_PREFERENCES,
          PrefSensitivity::kExemptFromUserControlWhileSignedIn,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
#endif
        {kSyncablePrefForTesting,
         {syncable_prefs_ids::kSyncablePrefForTesting, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {kSyncableAccountScopedPrefForTesting,
         {syncable_prefs_ids::kSyncableAccountScopedPrefForTesting,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToAccountOnly}},
        {kSyncableMergeableDictPrefForTesting,
         {syncable_prefs_ids::kSyncableMergeableDictPrefForTesting,
          syncer::PREFERENCES, PrefSensitivity::kNone,
          MergeBehavior::kMergeableDict, WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillPaymentCvcStorage,
         {syncable_prefs_ids::kAutofillPaymentCvcStorage, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {kSyncableMergeableListPrefForTesting,
         {syncable_prefs_ids::kSyncableMergeableListPrefForTesting,
          syncer::PREFERENCES, PrefSensitivity::kNone,
          MergeBehavior::kMergeableListWithRewriteOnUpdate,
          WriteBehavior::kWriteToBoth}},
        {kSyncableHistorySensitiveListPrefForTesting,
         {syncable_prefs_ids::kSyncableHistorySensitiveListPrefForTesting,
          syncer::PREFERENCES, PrefSensitivity::kSensitiveRequiresHistory,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {tab_groups::prefs::kSyncableTabGroups,
         {syncable_prefs_ids::kSyncableTabGroups, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillPaymentCardBenefits,
         {syncable_prefs_ids::kAutofillPaymentCardBenefits, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {prefs::kSafeBrowsingEnhanced,
         {syncable_prefs_ids::kSafeBrowsingEnhanced, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {prefs::kSafeBrowsingNoProtectionDisabledTimestamp,
         {syncable_prefs_ids::kSafeBrowsingNoProtectionDisabledTimestamp,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {prefs::kSafeBrowsingPreNoProtectionState,
         {syncable_prefs_ids::kSafeBrowsingPreNoProtectionState,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {prefs::kSafeBrowsingNoProtectionDisabledPermanently,
         {syncable_prefs_ids::kSafeBrowsingNoProtectionDisabledPermanently,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {prefs::kSafeBrowsingNoProtectionReminderDismissed,
         {syncable_prefs_ids::kSafeBrowsingNoProtectionReminderDismissed,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {prefs::kSafeBrowsingNoProtectionReminderLastShown,
         {syncable_prefs_ids::kSafeBrowsingNoProtectionReminderLastShown,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {prefs::kSafeBrowsingNoProtectionReminderCount,
         {syncable_prefs_ids::kSafeBrowsingNoProtectionReminderCount,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
#if BUILDFLAG(IS_ANDROID)
        {autofill::prefs::kFacilitatedPaymentsPix,
         {syncable_prefs_ids::kFacilitatedPaymentsPix, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kFacilitatedPaymentsEwallet,
         {syncable_prefs_ids::kFacilitatedPaymentsEwallet, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kFacilitatedPaymentsPixAccountLinking,
         {syncable_prefs_ids::kFacilitatedPaymentsPixAccountLinking,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kFacilitatedPaymentsA2AEnabled,
         {syncable_prefs_ids::kFacilitatedPaymentsA2AEnabled,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kFacilitatedPaymentsA2ATriggeredOnce,
         {syncable_prefs_ids::kFacilitatedPaymentsA2ATriggeredOnce,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
#endif  // BUILDFLAG(IS_ANDROID)
        {autofill::prefs::kAutofillBnplEnabled,
         {syncable_prefs_ids::kAutofillBnplEnabled, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillHasSeenBnpl,
         {syncable_prefs_ids::kAutofillHasSeenBnpl, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {kSyncablePriorityPrefForTesting,
         {syncable_prefs_ids::kSyncablePriorityPrefForTesting,
          syncer::PRIORITY_PREFERENCES, PrefSensitivity::kNone,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {kSyncableAlwaysSyncingPriorityPrefForTesting,
         {syncable_prefs_ids::kSyncableAlwaysSyncingPriorityPrefForTesting,
          syncer::PRIORITY_PREFERENCES,
          PrefSensitivity::kExemptFromUserControlWhileSignedIn,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {omnibox::kShowSearchTools,
         {syncable_prefs_ids::kShowSearchTools, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillHomeMetadata,
         {syncable_prefs_ids::kAutofillHomeMetadata,
          syncer::PRIORITY_PREFERENCES,
          PrefSensitivity::kExemptFromUserControlWhileSignedIn,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillWorkMetadata,
         {syncable_prefs_ids::kAutofillWorkMetadata,
          syncer::PRIORITY_PREFERENCES,
          PrefSensitivity::kExemptFromUserControlWhileSignedIn,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillAmountExtractionAiTermsSeen,
         {syncable_prefs_ids::kAutofillAmountExtractionAiTermsSeen,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {omnibox::kShowAiModeOmniboxButton,
         {syncable_prefs_ids::kShowAiModeOmniboxButton, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {prefs::kIOSPromoReminder,
         {syncable_prefs_ids::kIOSPromoReminder, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kMergeableDict,
          WriteBehavior::kWriteToBoth}},
        {contextual_search::kDriveConsentState,
         {syncable_prefs_ids::kDriveConsentState, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {subscription_eligibility::prefs::kAiSubscriptionTier,
         {syncable_prefs_ids::kSubscriptionEligibilityAiSubscriptionTier,
          syncer::PRIORITY_PREFERENCES,
          PrefSensitivity::kExemptFromUserControlWhileSignedIn,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {subscription_eligibility::prefs::kSubscriptionBenefits,
         {syncable_prefs_ids::kSubscriptionEligibilitySubscriptionBenefits,
          syncer::PRIORITY_PREFERENCES,
          PrefSensitivity::kExemptFromUserControlWhileSignedIn,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillGmailOtpFillingEnabled,
         {syncable_prefs_ids::kAutofillGmailOtpFillingEnabled,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillGmailOtpFillingActivationDismissalTimestamp,
         {syncable_prefs_ids::
              kAutofillGmailOtpFillingActivationDismissalTimestamp,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillAiPrivateInferenceOptInStatus,
         {syncable_prefs_ids::kAutofillAiPrivateInferenceOptInStatus,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
        {autofill::prefs::kAutofillWalletReminderNoticeShown,
         {syncable_prefs_ids::kAutofillWalletReminderNoticeShown,
          syncer::PREFERENCES, PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToAccountOnly}},
        {site_token_provider::prefs::kSiteTokenProviderPref,
         {syncable_prefs_ids::kSiteTokenProviderPref,
          syncer::PRIORITY_PREFERENCES,
          PrefSensitivity::kExemptFromUserControlWhileSignedIn,
          MergeBehavior::kNone, WriteBehavior::kWriteToBoth}},
        {web_distiller::prefs::kReaderForAccessibility,
         {syncable_prefs_ids::kReaderForAccessibility, syncer::PREFERENCES,
          PrefSensitivity::kNone, MergeBehavior::kNone,
          WriteBehavior::kWriteToBoth}},
    });

}  // namespace

const SyncablePrefMetadata*
CommonSyncablePrefsDatabase::GetSyncablePrefMetadata(
    std::string_view pref_name) const {
  const auto it = kCommonSyncablePrefsAllowlist.find(pref_name);
  if (it == kCommonSyncablePrefsAllowlist.end()) {
    return nullptr;
  }
  return &it->second;
}

std::map<std::string_view, SyncablePrefMetadata>
CommonSyncablePrefsDatabase::GetAllSyncablePrefsForTest() const {
  return {kCommonSyncablePrefsAllowlist.begin(),
          kCommonSyncablePrefsAllowlist.end()};
}

}  // namespace sync_preferences
