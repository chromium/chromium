// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <jni.h>

#include <memory>

#include "base/check.h"
#include "chrome/browser/autofill/android/personal_data_manager_android.h"
#include "chrome/browser/autofill/personal_data_manager_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/autofill/core/browser/data_model/payments/bank_account.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/data_model/payments/ewallet.h"
#include "components/autofill/core/common/autofill_clock.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/autofill/test/jni_headers/AutofillTestHelper_jni.h"

namespace autofill {
namespace {

using ::jni_zero::JavaRef;

PersonalDataManager* GetPersonalDataManager(Profile* profile) {
  CHECK(profile);
  return PersonalDataManagerFactory::GetForBrowserContext(profile);
}

PersonalDataManager* GetPersonalDataManagerForLastUsedProfile() {
  return GetPersonalDataManager(ProfileManager::GetLastUsedProfile());
}

}  // anonymous namespace

// static
static int64_t JNI_AutofillTestHelper_GetDateNDaysAgo(int32_t days) {
  return (AutofillClock::Now() - base::Days(days)).ToTimeT();
}

// static
static void JNI_AutofillTestHelper_AddServerCreditCard(JNIEnv* env,
                                                       Profile* profile,
                                                       JavaRef<jobject> jcard) {
  std::unique_ptr<CreditCard> card = std::make_unique<CreditCard>();
  PersonalDataManagerAndroid::PopulateNativeCreditCardFromJava(jcard, env,
                                                               card.get());
  card->set_record_type(CreditCard::RecordType::kMaskedServerCard);
  PersonalDataManager* personal_data_manager = GetPersonalDataManager(profile);
  personal_data_manager->payments_data_manager().AddServerCreditCardForTest(
      std::move(card));
  personal_data_manager->NotifyPersonalDataObserver();
}

// static
static void JNI_AutofillTestHelper_AddServerCreditCardWithAdditionalFields(
    JNIEnv* env,
    Profile* profile,
    JavaRef<jobject> jcard,
    const std::u16string& nickname,
    int32_t jcard_issuer) {
  std::unique_ptr<CreditCard> card = std::make_unique<CreditCard>();
  PersonalDataManagerAndroid::PopulateNativeCreditCardFromJava(jcard, env,
                                                               card.get());
  card->set_record_type(CreditCard::RecordType::kMaskedServerCard);
  card->SetNickname(nickname);
  card->set_card_issuer(static_cast<CreditCard::Issuer>(jcard_issuer));
  PersonalDataManager* personal_data_manager = GetPersonalDataManager(profile);
  personal_data_manager->payments_data_manager().AddServerCreditCardForTest(
      std::move(card));
  personal_data_manager->NotifyPersonalDataObserver();
}

// static
static void JNI_AutofillTestHelper_SetProfileUseStats(
    Profile* profile,
    const std::string& guid,
    int32_t count,
    int32_t days_since_last_used) {
  DCHECK(count >= 0 && days_since_last_used >= 0);

  PersonalDataManager* personal_data_manager = GetPersonalDataManager(profile);
  AutofillProfile autofill_profile =
      *personal_data_manager->address_data_manager().GetProfileByGUID(guid);
  autofill_profile.usage_history().set_use_count(static_cast<size_t>(count));
  autofill_profile.usage_history().set_use_date(
      AutofillClock::Now() - base::Days(days_since_last_used));
  personal_data_manager->address_data_manager().UpdateProfile(autofill_profile);
}

// static
static int32_t JNI_AutofillTestHelper_GetProfileUseCount(
    Profile* profile,
    const std::string& guid) {
  PersonalDataManager* personal_data_manager = GetPersonalDataManager(profile);
  const AutofillProfile* autofill_profile =
      personal_data_manager->address_data_manager().GetProfileByGUID(guid);
  return autofill_profile->usage_history().use_count();
}

// static
static int64_t JNI_AutofillTestHelper_GetProfileUseDate(
    Profile* profile,
    const std::string& guid) {
  PersonalDataManager* personal_data_manager = GetPersonalDataManager(profile);
  const AutofillProfile* autofill_profile =
      personal_data_manager->address_data_manager().GetProfileByGUID(guid);
  return autofill_profile->usage_history().use_date().ToTimeT();
}

// static
static std::string JNI_AutofillTestHelper_AddCreditCardWithUseStats(
    JNIEnv* env,
    Profile* profile,
    JavaRef<jobject> jcard,
    int32_t count,
    int32_t days_since_last_used) {
  DCHECK(count >= 0 && days_since_last_used >= 0);

  CreditCard card;
  PersonalDataManagerAndroid::PopulateNativeCreditCardFromJava(jcard, env, &card);

  card.usage_history().set_use_count(static_cast<size_t>(count));
  card.usage_history().set_use_date(AutofillClock::Now() -
                                    base::Days(days_since_last_used));

  PersonalDataManager* personal_data_manager = GetPersonalDataManager(profile);
  personal_data_manager->payments_data_manager().AddCreditCard(card);
  personal_data_manager->NotifyPersonalDataObserver();

  return card.guid();
}

// static
static int32_t JNI_AutofillTestHelper_GetCreditCardUseCount(
    Profile* profile,
    const std::string& guid) {
  PersonalDataManager* personal_data_manager = GetPersonalDataManager(profile);
  const CreditCard* card =
      personal_data_manager->payments_data_manager().GetCreditCardByGUID(guid);
  return card->usage_history().use_count();
}

// static
static int64_t JNI_AutofillTestHelper_GetCreditCardUseDate(
    Profile* profile,
    const std::string& guid) {
  PersonalDataManager* personal_data_manager = GetPersonalDataManager(profile);
  const CreditCard* card =
      personal_data_manager->payments_data_manager().GetCreditCardByGUID(guid);
  return card->usage_history().use_date().ToTimeT();
}

// TODO(crbug.com/40477114): Use a mock clock for testing.
static int64_t JNI_AutofillTestHelper_GetCurrentDate() {
  return base::Time::Now().ToTimeT();
}

// static
static void JNI_AutofillTestHelper_ClearServerData(Profile* profile) {
  PersonalDataManager* personal_data_manager = GetPersonalDataManager(profile);
  personal_data_manager->payments_data_manager().ClearAllServerDataForTesting();
  personal_data_manager->NotifyPersonalDataObserver();
}

// static
static bool JNI_AutofillTestHelper_HasPendingPersonalDataManagerQueries(
    Profile* profile) {
  PersonalDataManager* personal_data_manager = GetPersonalDataManager(profile);
  return !personal_data_manager->IsDataLoaded() ||
         personal_data_manager->address_data_manager()
             .IsAwaitingPendingAddressChanges() ||
         personal_data_manager->payments_data_manager()
             .HasPendingPaymentQueries();
}

// static
static void JNI_AutofillTestHelper_SetSyncService(Profile* profile) {
  GetPersonalDataManager(profile)->payments_data_manager().SetSyncingForTest(
      true);
}

// static
static void JNI_AutofillTestHelper_AddMaskedBankAccount(
    JNIEnv* env,
    JavaRef<jobject> jbank_account) {
  BankAccount bank_account =
      PersonalDataManagerAndroid::CreateNativeBankAccountFromJava(
          env, jbank_account);
  PersonalDataManager* personal_data_manager =
      GetPersonalDataManagerForLastUsedProfile();
  personal_data_manager->payments_data_manager().AddMaskedBankAccountForTest(
      bank_account);
  personal_data_manager->NotifyPersonalDataObserver();
}

// static
static void JNI_AutofillTestHelper_AddEwallet(const Ewallet& ewallet) {
  PersonalDataManager* personal_data_manager =
      GetPersonalDataManagerForLastUsedProfile();
  personal_data_manager->payments_data_manager().AddEwalletForTest(ewallet);
  personal_data_manager->NotifyPersonalDataObserver();
}

}  // namespace autofill

DEFINE_JNI(AutofillTestHelper)
