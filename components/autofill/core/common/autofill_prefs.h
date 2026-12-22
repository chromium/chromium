// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_COMMON_AUTOFILL_PREFS_H_
#define COMPONENTS_AUTOFILL_CORE_COMMON_AUTOFILL_PREFS_H_

#include <string_view>

#include "base/time/time.h"
#include "build/build_config.h"

class PrefRegistrySimple;
class PrefService;

namespace user_prefs {
class PrefRegistrySyncable;
}  // namespace user_prefs

namespace autofill::prefs {

// Alphabetical list of preference names specific to the Autofill
// component. Keep in alphabetical order. Do not get/set the value of this pref
// directly. Use provided getter/setter.

// Please use kAutofillCreditCardEnabled and kAutofillProfileEnabled instead.
inline constexpr char kAutofillEnabledDeprecated[] = "autofill.enabled";
// String serving as a seed for ablation studies.
inline constexpr std::string_view kAutofillAblationSeedPref =
    "autofill.ablation_seed";
// Boolean that is true if identity-related entities of Autofill AI are enabled.
// Otherwise, saving and filling of these entities is disabled.
inline constexpr char kAutofillAiIdentityEntitiesEnabled[] =
    "autofill.autofill_ai.identity_entities_enabled";
// Boolean that is true if shopping-related entities of Autofill AI are enabled.
// Otherwise, filling of these entities is disabled.
inline constexpr char kAutofillAiShoppingEntitiesEnabled[] =
    "autofill.autofill_ai.shopping_entities_enabled";

// A dictionary that contains (hashed) GAIA ids and their opt-in status for
// Autofill AI.
// Note that the feature AutofillAiAvailableByDefault is currently in the
// process of being launched. Once this is done, this pref will not control
// whether Autofill AI is available, but whether online model calls and MQLS
// logging (Enhanced Autofill) are.
inline constexpr char kAutofillAiOptInStatus[] =
    "autofill.autofill_ai.opt_in_status";
// Timestamp when the user acknowledged the private inference notice UI by
// clicking Ok/Got it.
inline constexpr char kAutofillAiPrivateInferenceNoticeAcknowledgedTimestamp[] =
    "autofill.autofill_ai.private_inference_notice_acknowledged_timestamp";
// Timestamp when the user last saw the private inference notice UI.
inline constexpr char kAutofillAiPrivateInferenceNoticeShownTimestamp[] =
    "autofill.autofill_ai.private_inference_notice_shown_timestamp";
// Boolean that is true if the user is opted-in to private inference in Autofill
// AI.
inline constexpr char kAutofillAiPrivateInferenceOptInStatus[] =
    "autofill.autofill_ai.private_inference_opt_in_status";
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID) || \
    BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_IOS)
// Boolean that is true if re-authentication is required before viewing Autofill
// AI values. This could happen during the filling moment or when visiting the
// management page.
inline constexpr char kAutofillAiReauthBeforeViewingSensitiveData[] =
    "autofill.autofill_ai.reauth_before_viewing_sensitive_data";
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID) ||
        // BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_IOS)
// Integer that is set to the last version where the Autofill AI deduping
// routine was run. This routine will be run once per version.
inline constexpr char kAutofillAiLastVersionDeduped[] =
    "autofill.ai_last_version_deduped";
// Boolean that is true if travel-related entities of Autofill AI are enabled.
// Otherwise, saving and filling of these entities is disabled.
inline constexpr char kAutofillAiTravelEntitiesEnabled[] =
    "autofill.autofill_ai.travel_entities_enabled";
// Boolean that is true if BNPL on Autofill is enabled.
inline constexpr char kAutofillBnplEnabled[] = "autofill.bnpl_enabled";
// Boolean that is true if the user has ever seen a BNPL suggestion or the Pay
// Later tab.
inline constexpr char kAutofillHasSeenBnpl[] = "autofill.has_seen_bnpl";
// Boolean that is true if the Chrome user has seen the Amount Extraction AI
// terms.
inline constexpr char kAutofillAmountExtractionAiTermsSeen[] =
    "autofill.amount_extraction_ai_terms_seen";
// Boolean that is true if Autofill is enabled and allowed to save credit card
// data.
inline constexpr char kAutofillCreditCardEnabled[] =
    "autofill.credit_card_enabled";
// Boolean that is true if Google Wallet offers and loyalty cards are enabled
// for autofill. Otherwise, filling of offers and loyalty cards is disabled.
inline constexpr char kAutofillOffersAndLoyaltyCardsEnabled[] =
    "autofill.offers_and_loyalty_cards_enabled";
// Boolean that is true once `kAutofillOffersAndLoyaltyCardsEnabled` has been
// initialized from `kAutofillCreditCardEnabled`, so that this only happens once
// per profile.
inline constexpr char kAutofillOffersAndLoyaltyCardsMigrated[] =
    "autofill.offers_and_loyalty_cards_migrated";
// Boolean that is true if FIDO Authentication is enabled for card unmasking.
inline constexpr char kAutofillCreditCardFidoAuthEnabled[] =
    "autofill.credit_card_fido_auth_enabled";
#if BUILDFLAG(IS_ANDROID)
// Boolean that is true if Autofill is enabled and allowed to save data.
inline constexpr char kAutofillCreditCardFidoAuthOfferCheckboxState[] =
    "autofill.credit_card_fido_auth_offer_checkbox_state";
#endif  // BUILDFLAG(IS_ANDROID)
// Boolean that is true if email verification is enabled.
inline constexpr char kAutofillEmailVerificationEnabled[] =
    "autofill.email_verification_enabled";

// Dictionary that contains email addresses and their verification status.
// The value is a dictionary mapping email addresses to a dictionary containing:
// - `allowed`: boolean indicating if the user allowed it.
// - `issuer_site`: string indicating the site that issued the token.
// - `issuer_logo_url`: optional string with the URL of the issuer's logo, from
//   its `.well-known/web-identity` file.
// - `timestamp`: timestamp when the decision was made.
inline constexpr char kAutofillEmailVerificationState[] =
    "autofill.email_verification_state";

// Boolean that is true if a form with an IBAN field has ever been submitted, or
// an IBAN has ever been saved via Chrome payments settings page. This helps to
// enable IBAN functionality for those users who are not in a country where IBAN
// is generally available but have used IBAN already.
inline constexpr char kAutofillHasSeenIban[] = "autofill.has_seen_iban";
// Integer that is set to the last version where the profile deduping routine
// was run. This routine will be run once per version.
inline constexpr char kAutofillLastVersionDeduped[] =
    "autofill.last_version_deduped";

// Boolean that is true if the user enabled fetching OTPs from the signed in
// Gmail account.
// LINT.IfChange(AutofillGmailOtpFillingPref)
inline constexpr char kAutofillGmailOtpFillingEnabled[] =
    "autofill.gmail_otp_filling.enabled";
// LINT.ThenChange(//chrome/browser/resources/settings/autofill_page/contact_info/contact_info_page.ts:AutofillGmailOtpFillingPref)
// Timestamp the user dismissed the activation dialog to enable fetching Gmail
// OTPs the last time.
inline constexpr char kAutofillGmailOtpFillingActivationDismissalTimestamp[] =
    "autofill.gmail_otp_filling.activation_dismissal_timestamp";

// Boolean that is true, when users can save their CVCs.
inline constexpr char kAutofillPaymentCvcStorage[] =
    "autofill.payment_cvc_storage";
// Boolean that is true when users can see the card benefits with the card.
inline constexpr char kAutofillPaymentCardBenefits[] =
    "autofill.payment_card_benefits";
// Boolean that is true if Autofill is enabled and allowed to save profile data.
// Do not get/set the value of this pref directly. Use provided getter/setter.
inline constexpr char kAutofillProfileEnabled[] = "autofill.profile_enabled";
// The opt-ins for Sync Transport features for each client.
inline constexpr char kAutofillSyncTransportOptIn[] =
    "autofill.sync_transport_opt_ins";
// A list of GURL wildcard patterns and data categories that are blocked
// from Autofill by enterprise policy.
inline constexpr char kAutofillTypesBlocked[] = "autofill.types_blocked";

// Keys and values used in `kAutofillTypesBlocked` preference.
inline constexpr char kAutofillBlockedTypesAllValue[] = "all";
inline constexpr char kAutofillBlockedTypesUrlPatternKey[] = "url_pattern";
inline constexpr char kAutofillBlockedTypesBlockedTypesKey[] = "blocked_types";

inline constexpr char kAutofillBlockedTypesContactInfoValue[] = "contact_info";
inline constexpr char kAutofillBlockedTypesPaymentsValue[] = "payments";
inline constexpr char kAutofillBlockedTypesIdentityDocsValue[] =
    "identity_docs";
inline constexpr char kAutofillBlockedTypesTravelValue[] = "travel";
inline constexpr char kAutofillBlockedTypesShoppingValue[] = "shopping";
inline constexpr char kAutofillBlockedTypesDealsAndRewardsValue[] =
    "deals_and_rewards";
// The file path where the autofill states data is downloaded to.
inline constexpr char kAutofillStatesDataDir[] = "autofill.states_data_dir";
// The (randomly inititialied) seed value to use when encoding form/field
// metadata for randomized uploads. The value of this pref is a string.
inline constexpr char kAutofillUploadEncodingSeed[] =
    "autofill.upload_encoding_seed";
// Dictionary pref used to track which form signature vote uploads have been
// performed. Each entry in the dictionary maps a form signature (reduced
// via a 10-bit modulus) to an integer bit-field where each bit denotes whether
// or not a given vote upload event has occurred.
inline constexpr char kAutofillVoteUploadEvents[] = "autofill.upload_events";
// Dictionary pref used to track which secondary form signature vote uploads
// have been performed. Each entry in the dictionary maps a form signature
// (reduced via a 10-bit modulus) to an integer bit-field where each bit denotes
// whether or not a given vote upload event has occurred.
inline constexpr char kAutofillVoteSecondaryFormSignatureUploadEvents[] =
    "autofill.secondary_form_signature_upload_events";
// Dictionary pref used to track which form signature metadata uploads have been
// performed. Each entry in the dictionary maps a form signature (reduced
// via a 10-bit modulus) to an integer flag that denotes whether or not a given
// metadata upload event has occurred.
// Throttling is done for both Autofill and Password Manager metadata uploads.
inline constexpr char kAutofillMetadataUploadEvents[] =
    "autofill.metadata_upload_events";
// The timestamp (seconds since the Epoch UTC) for when the the upload event
// prefs was last reset.
inline constexpr char kAutofillUploadEventsLastResetTimestamp[] =
    "autofill.upload_events_last_reset_timestamp";
// A string that stores hash of concatenated NAME_FULL and EMAIL_ADDRESS info
// coming from the Account Name Email profile.
// TODO(crbug.com/590565362): Remove once
// `kAutofillNameAndEmailProfileSignatureV2` is rolled out.
inline constexpr char kAutofillNameAndEmailProfileSignature[] =
    "autofill.name_and_email_profile_signature";
// Same as `kAutofillNameAndEmailProfileSignature`, except the email address
// (and full name when it matches the email case-insensitively) is
// ASCII-lowercased before hashing.
inline constexpr char kAutofillNameAndEmailProfileSignatureV2[] =
    "autofill.name_and_email_profile_signature_v2";
// A counter responsible for keeping track of number of times the user did not
// accept `kAccountNameEmail` profile suggestion.
inline constexpr char kAutofillNameAndEmailProfileNotSelectedCounter[] =
    "autofill.name_and_email_profile_not_selected_counter";
// Boolean responsible for storing if kAccountNameEmail profile suggestion was
// filled and submitted. The use_count (and other types of `AutofillProfile`
// metadata) are not synced for kAccountNameEmail profile, thus making the
// tracking of the usage pref based.
inline constexpr char kAutofillWasNameAndEmailProfileUsed[] =
    "autofill.was_name_and_email_profile_used";
// Integer that is set to the last major version where the Autocomplete
// retention policy was run.
inline constexpr char kAutocompleteLastVersionRetentionPolicy[] =
    "autocomplete.retention_policy_last_version";
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID) || \
    BUILDFLAG(IS_IOS) || BUILDFLAG(IS_CHROMEOS)
// Boolean that is set when payment methods mandatory re-auth is enabled by the
// user.
inline constexpr char kAutofillPaymentMethodsMandatoryReauth[] =
    "autofill.payment_methods_mandatory_reauth";
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID) ||
        // BUILDFLAG(IS_IOS) || BUILDFLAG(IS_CHROMEOS)
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID) || \
    BUILDFLAG(IS_CHROMEOS)
// Integer that is incremented when the mandatory re-auth promo is shown. If
// this is less than `kMaxValueForMandatoryReauthPromoShownCounter`, that
// implies that the user has not yet decided whether or not to turn on the
// payments mandatory re-auth feature.
inline constexpr char
    kAutofillPaymentMethodsMandatoryReauthPromoShownCounter[] =
        "autofill.payment_methods_mandatory_reauth_promo_counter";
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID) ||
        // BUILDFLAG(IS_CHROMEOS)
#if BUILDFLAG(IS_ANDROID)
// Boolean that is true iff Chrome only provdides a virtual view structure that
// Android Autofill providers can use for filling. This pref is profile bound
// since each profile may have a preference for filling. It is not syncable as
// the setup on each device requires steps outside the browser. Enabling this
// pref on a device without a proper provider may yield a surprising absence of
// filling.
inline constexpr char kAutofillUsingPlatformAutofill[] =
    "autofill.using_virtual_view_structure";
// Boolean set by the `ThirdPartyPasswordManagersAllowed` policy. Defaults to
// true which allows users to set the `kAutofillUsingPlatformAutofill` pref.
// If set to false, user can only use the built-in password manager.
inline constexpr char kAutofillThirdPartyPasswordManagersAllowed[] =
    "autofill.third_party_password_managers_allowed";
// String storing the active autofill service when the user last decided to use
// the virtual view structure for autofilling. Defaults to an empty string. The
// empty string means no autofill service was selected and default built-in
// Autofill should be used.
inline constexpr char kAutofillThirdPartyPackageUsedForPlatformAutofill[] =
    "autofill.third_party_package_used_for_platform_autofill";
inline constexpr char kFacilitatedPaymentsEwallet[] =
    "facilitated_payments.ewallet";
inline constexpr char kFacilitatedPaymentsEwalletAccountLinking[] =
    "facilitated_payments.ewallet_account_linking_enabled";
inline constexpr char kFacilitatedPaymentsPix[] = "facilitated_payments.pix";
inline constexpr char kFacilitatedPaymentsPixAccountLinking[] =
    "facilitated_payments.pix_account_linking_enabled";
inline constexpr char kFacilitatedPaymentsA2AEnabled[] =
    "facilitated_payments.a2a_enabled";
// Whether the user has seen the A2A flow at least once.
inline constexpr char kFacilitatedPaymentsA2ATriggeredOnce[] =
    "facilitated_payments.a2a_triggered_once";
#endif  // BUILDFLAG(IS_ANDROID)
// Dictionaries containing metadata for Home and Work addresses. See
// HomeAndWorkMetadataStore.
inline constexpr char kAutofillHomeMetadata[] = "autofill.home_metadata";
inline constexpr char kAutofillWorkMetadata[] = "autofill.work_metadata";
// The total number of silent updates for Home and Work performed since the last
// signed in. Not synced, as silent updates for Home and Work are not synced.
inline constexpr char kAutofillSilentUpdatesToHomeAddress[] =
    "autofill.silent_updates.home";
inline constexpr char kAutofillSilentUpdatesToWorkAddress[] =
    "autofill.silent_updates.work";

// The generation of the label-sensitive Autocomplete table migration.
// If this is less than the expected migration generation
// (features::kAutofillLabelSensitiveAutocompleteMigrationGeneration), the
// migration logic should be run.
inline constexpr char kAutofillAutocompleteLabelSensitiveMigrationGeneration[] =
    "autofill.autocomplete.label_sensitive_migration_generation";

// The maximum value for the
// `kAutofillPaymentMethodsMandatoryReauthPromoShownCounter` pref. If this
// value is reached, we should not show a mandatory re-auth promo.
const int kMaxValueForMandatoryReauthPromoShownCounter = 2;

// Boolean indicating whether the user has been shown the Wallet reminder
// notice. This pref is synced and is written only to the account store, so is
// effectively tied to a GAIA id.
inline constexpr char kAutofillWalletReminderNoticeShown[] =
    "autofill.wallet_reminder_notice_shown";

namespace sync_transport_opt_in {
enum Flags {
  kWallet = 1 << 0,
};
}  // namespace sync_transport_opt_in

// Registers Autofill prefs.
void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry);
void RegisterLocalStatePrefs(PrefRegistrySimple* registry);

// Migrates deprecated Autofill prefs values.
void MigrateDeprecatedAutofillPrefs(PrefService* prefs);

bool IsAutocompleteEnabled(const PrefService* prefs);

bool IsCreditCardFIDOAuthEnabled(PrefService* prefs);

void SetCreditCardFIDOAuthEnabled(PrefService* prefs, bool enabled);

bool IsAutofillPaymentMethodsEnabled(const PrefService* prefs);

void SetAutofillPaymentMethodsEnabled(PrefService* prefs, bool enabled);

bool HasSeenIban(const PrefService* prefs);

void SetAutofillHasSeenIban(PrefService* prefs);

bool IsAutofillProfileManaged(const PrefService* prefs);

bool IsAutofillCreditCardManaged(const PrefService* prefs);

bool IsAutofillProfileEnabled(const PrefService* prefs);

void SetAutofillProfileEnabled(PrefService* prefs, bool enabled);

bool IsAutofillGmailOtpFillingEnabled(const PrefService* prefs);
void SetAutofillGmailOtpFillingEnabled(PrefService* prefs, bool enabled);

base::Time GetAutofillGmailOtpFillingActivationDismissalTimestamp(
    const PrefService* prefs);
void SetAutofillGmailOtpFillingActivationDismissalTimestamp(PrefService* prefs,
                                                            base::Time time);
void ClearAutofillGmailOtpFillingActivationDismissalTimestamp(
    PrefService* prefs);

bool IsAutofillAiReauthBeforeFillingEnabled(const PrefService* prefs);

void SetAutofillAiReauthBeforeFillingEnabled(PrefService* prefs, bool enabled);

bool IsPaymentMethodsMandatoryReauthEnabled(const PrefService* prefs);

// Returns true if the user has ever made an explicit decision for
// this pref. Note that this function returns whether the user has set the pref,
// not the value of the pref itself.
bool IsPaymentMethodsMandatoryReauthSetExplicitly(const PrefService* prefs);

void SetPaymentMethodsMandatoryReauthEnabled(PrefService* prefs, bool enabled);

bool IsPaymentMethodsMandatoryReauthPromoShownCounterBelowMaxCap(
    const PrefService* prefs);

void IncrementPaymentMethodsMandatoryReauthPromoShownCounter(
    PrefService* prefs);

bool IsPaymentCvcStorageEnabled(const PrefService* prefs);

void SetPaymentCvcStorage(PrefService* prefs, bool value);

bool IsPaymentCardBenefitsEnabled(const PrefService* prefs);

void SetPaymentCardBenefits(PrefService* prefs, bool value);

void ClearSyncTransportOptIns(PrefService* prefs);

void ClearEmailVerificationState(PrefService* prefs,
                                 const base::Time& delete_begin,
                                 const base::Time& delete_end);

// Migrates email verification preferences to lowercase and deduplicates
// existing entries.
void DeduplicateEmailVerificationState(PrefService* prefs);

void SetFacilitatedPaymentsEwallet(PrefService* prefs, bool value);

bool IsFacilitatedPaymentsEwalletEnabled(const PrefService* prefs);

void SetFacilitatedPaymentsEwalletAccountLinking(PrefService* prefs,
                                                 bool value);

bool IsFacilitatedPaymentsEwalletAccountLinkingEnabled(
    const PrefService* prefs);

void SetFacilitatedPaymentsPix(PrefService* prefs, bool value);

bool IsFacilitatedPaymentsPixEnabled(const PrefService* prefs);

void SetFacilitatedPaymentsPixAccountLinking(PrefService* prefs, bool value);

bool IsFacilitatedPaymentsPixAccountLinkingEnabled(const PrefService* prefs);

bool IsFacilitatedPaymentsA2AEnabled(const PrefService* prefs);

void SetFacilitatedPaymentsA2ATriggeredOnce(PrefService* prefs, bool value);

void SetAutofillBnplEnabled(PrefService* prefs, bool value);

bool IsAutofillBnplEnabled(const PrefService* prefs);

void SetAutofillHasSeenBnpl(PrefService* prefs);

bool HasSeenBnpl(const PrefService* prefs);

void SetAutofillAmountExtractionAiTermsSeen(PrefService* prefs);

bool AmountExtractionAiTermsSeen(const PrefService* prefs);

// Records that the user has been shown the Wallet reminder notice in `prefs`.
void SetHasShownWalletReminderNotice(PrefService* prefs);

// Returns `true` if the user has already been shown the Wallet reminder notice
// according to `prefs`, `false` otherwise.
bool HasShownWalletReminderNotice(const PrefService* prefs);

}  // namespace autofill::prefs

#endif  // COMPONENTS_AUTOFILL_CORE_COMMON_AUTOFILL_PREFS_H_
