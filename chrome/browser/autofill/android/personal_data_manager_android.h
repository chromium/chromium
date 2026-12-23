// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_AUTOFILL_ANDROID_PERSONAL_DATA_MANAGER_ANDROID_H_
#define CHROME_BROWSER_AUTOFILL_ANDROID_PERSONAL_DATA_MANAGER_ANDROID_H_

#include <vector>

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/autofill/android/jni_headers/PersonalDataManager_shared_jni.h"
#include "components/autofill/android/main_autofill_jni_headers/AutofillProfile_shared_jni.h"
#include "components/autofill/android/payments_jni_headers/BankAccount_shared_jni.h"
#include "components/autofill/android/payments_jni_headers/BnplIssuerForSettings_shared_jni.h"
#include "components/autofill/android/payments_jni_headers/Iban_shared_jni.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager_observer.h"
#include "third_party/jni_zero/jni_zero.h"

class PrefService;

namespace autofill {

class AddressDataManager;
class BnplIssuer;
class PaymentsDataManager;
class PaymentInstrument;

// Android wrapper of the PersonalDataManager which provides access from the
// Java layer. Note that on Android, there's only a single profile, and
// therefore a single instance of this wrapper.
class PersonalDataManagerAndroid : public PersonalDataManagerObserver {
 public:
  PersonalDataManagerAndroid(JNIEnv* env,
                             jni_zero::JavaRef<JPersonalDataManager> obj,
                             PersonalDataManager* personal_data_manager,
                             PrefService* prefs);

  PersonalDataManagerAndroid(const PersonalDataManagerAndroid&) = delete;
  PersonalDataManagerAndroid& operator=(const PersonalDataManagerAndroid&) =
      delete;

  // Trigger the destruction of the C++ object from Java.
  void Destroy();

  static jni_zero::ScopedJavaLocalRef<JPersonalDataManager_CreditCard>
  CreateJavaCreditCardFromNative(JNIEnv* env, const CreditCard& card);
  static void PopulateNativeCreditCardFromJava(
      jni_zero::JavaRef<JPersonalDataManager_CreditCard> jcard,
      JNIEnv* env,
      CreditCard* card);

  // Returns true if personal data manager has loaded the initial data.
  bool IsDataLoaded() const;

  // These functions act on "web profiles" aka "LOCAL_PROFILE" profiles.
  // -------------------------

  // Returns all profiles with their distinguishing labels populated. The labels
  // never contain the full name and include at least 2 fields. See
  // AddressDataManager::GetProfilesForSettings for ordering details.
  std::vector<jni_zero::ScopedJavaLocalRef<JAutofillProfile>>
  GetProfilesForSettings(JNIEnv* env);

  // Returns the profiles to suggest to the user with their distinguishing
  // labels populated. The labels never contain the name, the email address, or
  // phone numbers. See AddressDataManager::GetProfilesToSuggest for ordering
  // and filtering details.
  std::vector<jni_zero::ScopedJavaLocalRef<JAutofillProfile>>
  GetProfilesToSuggest(JNIEnv* env);

  // Returns the profile with the specified `guid`, or NULL if there is no
  // profile with the specified `guid`. Both web and auxiliary profiles may
  // be returned.
  jni_zero::ScopedJavaLocalRef<JAutofillProfile> GetProfileByGUID(
      const std::string& guid);

  // Determines whether the logged in user (if any) is eligible to store
  // Autofill address profiles to their account.
  bool IsEligibleForAddressAccountStorage();

  // Determines the country for for the newly created address profile.
  std::string GetDefaultCountryCodeForNewAddress() const;

  // Adds or modifies a profile.  If `guid` is an empty string, we are creating
  // a new profile.  Else we are updating an existing profile.  Always returns
  // the GUID for this profile; the GUID it may have just been created.
  std::string SetProfile(jni_zero::JavaRef<JAutofillProfile> jprofile,
                         const std::string& guid);
  // Adds or modifies a profile like SetProfile interface if `jprofile` is
  // local. Otherwise it creates a local copy of it.
  std::string SetProfileToLocal(jni_zero::JavaRef<JAutofillProfile> jprofile,
                                const std::string& guid);

  // Gets the summary of the profile which will be displayed in the editor.
  // This is currently used only for Home & Work profiles.
  std::u16string GetProfileDescriptionForEditor(const std::string& guid);

  // Returns the shipping label of the given profile for PaymentRequest. This
  // label does not contain the full name or the email address but will include
  // the country depending on the value of `include_country_in_label`. All other
  // fields are included in the label.
  std::u16string GetShippingAddressLabelForPaymentRequest(
      jni_zero::JavaRef<JAutofillProfile> jprofile,
      const std::string& guid,
      bool include_country_in_label);

  // These functions act on local credit cards.
  // --------------------

  // Returns all credit cards. See PaymentsDataManager::GetCreditCards for
  // ordering details.
  std::vector<jni_zero::ScopedJavaLocalRef<JPersonalDataManager_CreditCard>>
  GetCreditCardsForSettings(JNIEnv* env);

  // Returns the credit cards to suggest to the user. See
  // GetCreditCardsToSuggest in payments_suggestion_generator_util.h for
  // ordering and filtering details.
  std::vector<jni_zero::ScopedJavaLocalRef<JPersonalDataManager_CreditCard>>
  GetCreditCardsToSuggest(JNIEnv* env);

  // Returns the credit card with the specified `guid`, or NULL if there is
  // no credit card with the specified `guid`.
  jni_zero::ScopedJavaLocalRef<JPersonalDataManager_CreditCard>
  GetCreditCardByGUID(JNIEnv* env, const std::string& guid);

  // Returns a credit card with the specified `jcard_number`. This is used for
  // determining the card's obfuscated number, issuer icon, and type in one go.
  // This function does not interact with the autofill table on disk, so can be
  // used for cards that are not saved.
  jni_zero::ScopedJavaLocalRef<JPersonalDataManager_CreditCard>
  GetCreditCardForNumber(JNIEnv* env, const std::u16string& jcard_number);

  // Adds or modifies a local credit card.  If `guid` is an empty string, we
  // are creating a new card. Else we are updating an existing card. Always
  // returns the GUID for this card; the GUID it may have just been created.
  std::string SetCreditCard(
      JNIEnv* env,
      jni_zero::JavaRef<JPersonalDataManager_CreditCard> jcard);

  // Updates the billing address of a server credit card `jcard`.
  void UpdateServerCardBillingAddress(
      JNIEnv* env,
      jni_zero::JavaRef<JPersonalDataManager_CreditCard> jcard);

  // Removes the credit card or IBAN represented by `guid`.
  void RemoveByGUID(const std::string& guid);

  // Removes the profile represented by `guid`.
  void RemoveProfile(const std::string& guid);

  // Delete all local credit cards.
  void DeleteAllLocalCreditCards();

  // PersonalDataManagerObserver:
  void OnPersonalDataChanged() override;

  // These functions act on the usage stats of local profiles and credit cards.
  // --------------------

  // Records the use and log usage metrics for the profile associated with the
  // `guid`. Increments the use count of the profile and sets its use date to
  // the current time.
  void RecordAndLogProfileUse(const std::string& guid);

  // Records the use and log usage metrics for the credit card associated with
  // the `guid`. Increments the use count of the credit card and sets its use
  // date to the current time.
  void RecordAndLogCreditCardUse(const std::string& guid);

  static void PopulateNativeIbanFromJava(jni_zero::JavaRef<JIban> jiban,
                                         JNIEnv* env,
                                         Iban* iban);

  // Add a server IBAN. Used only in tests.
  void AddServerIbanForTest(JNIEnv* env, jni_zero::JavaRef<JIban> jiban);

  // Return IBAN with the specified `guid`, or nullptr if there is no IBAN with
  // the specified `guid`.
  const Iban* GetIbanByGuid(const std::string& guid);

  // Returns an array of all stored IBANs.
  std::vector<const Iban*> GetIbansForSettings();

  // Adds or modifies a local IBAN. If `jiban`'s GUID is an empty string we
  // create a new IBAN, otherwise we update the existing IBAN. Always returns
  // the GUID for this IBAN; the GUID may have just been created.
  std::string AddOrUpdateLocalIban(JNIEnv* env, jni_zero::JavaRef<JIban> jiban);

  // Checks if `jiban_value` is a valid IBAN.
  static bool IsValidIban(const std::u16string& jiban_value);

  // Returns whether the `Add IBAN` button should be shown on the payment
  // methods settings page.
  bool ShouldShowAddIbanButtonOnSettingsPage();

  // Returns whether the Autofill feature for profiles is managed.
  bool IsAutofillProfileManaged();

  // Returns whether the specified Autofill data category is disabled by the
  // AutofillSettings enterprise policy.
  bool IsAutofillTypeDisabledByEnterprisePolicy(int category);

  // Returns whether the Autofill feature for credit cards is managed.
  bool IsAutofillCreditCardManaged();

  // Returns an array of BankAccount objects retrieved from the
  // PersonalDataManager.
  jni_zero::ScopedJavaLocalRef<JArray<JBankAccount>> GetMaskedBankAccounts(
      JNIEnv* env);

  // Create an object of Java BankAccount from native BankAccount.
  static jni_zero::ScopedJavaLocalRef<JBankAccount>
  CreateJavaBankAccountFromNative(JNIEnv* env, const BankAccount& bank_account);

  // Create an object of native BankAccount from Java BankAccount.
  static BankAccount CreateNativeBankAccountFromJava(
      JNIEnv* env,
      jni_zero::JavaRef<JBankAccount> jbank_account);

  // Returns an array of Ewallet objects retrieved from the PersonalDataManager.
  base::span<const Ewallet> GetEwallets();

  // Returns whether a card with the specified `guid` is eligible for card
  // benefits.
  bool IsCardEligibleForBenefits(const std::string& guid);

  // Returns whether the BNPL preference should be shown on the settings page.
  bool ShouldShowBnplSettings();

  // Returns an array of BnplIssuerForSettings objects retrieved from the
  // PersonalDataManager to be shown on the settings page.
  jni_zero::ScopedJavaLocalRef<JArray<JBnplIssuerForSettings>>
  GetBnplIssuersForSettings(JNIEnv* env);

  // Returns whether the user has seen the Amount Extraction AI terms.
  bool IsAutofillAmountExtractionAiTermsSeenPrefEnabled();

  // Returns all email addresses that have email verification enabled.
  std::vector<std::string> GetEmailVerificationAddresses();

  // Returns the verification issuer for a given `email` address.
  std::string GetEmailVerificationIssuer(const std::string& email);

  // Removes the given `email` address from the user's email verification state.
  void RemoveEmailVerificationAddress(const std::string& email);

 private:
  ~PersonalDataManagerAndroid() override;

  // Returns the Java AutofillProfiles with their labels for the `profiles`
  // passed as parameter.
  std::vector<jni_zero::ScopedJavaLocalRef<JAutofillProfile>> GetProfiles(
      JNIEnv* env,
      bool address_only,
      base::span<const AutofillProfile* const> profiles);

  // Returns the Java CreditCards for the `credit_cards` passed as parameter.
  std::vector<jni_zero::ScopedJavaLocalRef<JPersonalDataManager_CreditCard>>
  GetCreditCards(JNIEnv* env, base::span<const CreditCard* const> credit_cards);

  // Gets the labels for the `profiles` passed as parameters. These labels are
  // useful for distinguishing the profiles from one another.
  //
  // The labels never contain the full name and include at least 2 fields.
  //
  // If `address_only` is true, then such fields as phone number, and email
  // address are also omitted, but all other fields are included in the label.
  std::vector<std::u16string> GetProfileLabels(
      bool address_only,
      base::span<const AutofillProfile* const> profiles);

  // Shared method used when creating Java PaymentInstrument.
  static std::vector<int32_t> GetPaymentRailsFromPaymentInstrument(
      const PaymentInstrument& payment_instrument);

  // Create an object of Java BnplIssuerForSettings from native BnplIssuer.
  static jni_zero::ScopedJavaLocalRef<JBnplIssuerForSettings>
  CreateBnplIssuerForSettingsFromNative(JNIEnv* env,
                                        const BnplIssuer& bnpl_issuer);

  AddressDataManager& address_data_manager() {
    return pdm_observation_.GetSource()->address_data_manager();
  }

  const AddressDataManager& address_data_manager() const {
    return const_cast<PersonalDataManagerAndroid*>(this)
        ->address_data_manager();
  }

  PaymentsDataManager& payments_data_manager() {
    return pdm_observation_.GetSource()->payments_data_manager();
  }

  // Pointer to the java counterpart.
  jni_zero::ScopedJavaGlobalWeakRef weak_java_obj_;

  base::ScopedObservation<PersonalDataManager, PersonalDataManagerObserver>
      pdm_observation_{this};

  const raw_ptr<PrefService> prefs_;
};

}  // namespace autofill

#endif  // CHROME_BROWSER_AUTOFILL_ANDROID_PERSONAL_DATA_MANAGER_ANDROID_H_
