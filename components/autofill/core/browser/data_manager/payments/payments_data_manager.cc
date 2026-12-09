// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/extend.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/timezone.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/metrics/histogram_macros.h"
#include "base/notreached.h"
#include "base/strings/utf_string_conversions.h"
#include "base/uuid.h"
#include "build/buildflag.h"
#include "components/autofill/core/browser/country_type.h"
#include "components/autofill/core/browser/data_model/payments/autofill_offer_data.h"
#include "components/autofill/core/browser/data_model/payments/autofill_wallet_usage_data.h"
#include "components/autofill/core/browser/data_model/payments/bank_account.h"
#include "components/autofill/core/browser/data_model/payments/bnpl_issuer.h"
#include "components/autofill/core/browser/data_model/payments/credit_card_benefit.h"
#include "components/autofill/core/browser/data_model/payments/credit_card_cloud_token_data.h"
#include "components/autofill/core/browser/data_model/payments/ewallet.h"
#include "components/autofill/core/browser/data_model/payments/payment_instrument.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/geo/autofill_country.h"
#include "components/autofill/core/browser/integrators/optimization_guide/autofill_optimization_guide_decider.h"
#include "components/autofill/core/browser/metrics/autofill_metrics.h"
#include "components/autofill/core/browser/metrics/autofill_settings_metrics.h"
#include "components/autofill/core/browser/metrics/payments/bnpl_metrics.h"
#include "components/autofill/core/browser/metrics/payments/card_metadata_metrics.h"
#include "components/autofill/core/browser/metrics/payments/cvc_storage_metrics.h"
#include "components/autofill/core/browser/metrics/payments/iban_metrics.h"
#include "components/autofill/core/browser/metrics/payments/mandatory_reauth_metrics.h"
#include "components/autofill/core/browser/metrics/payments/promo_code_metrics.h"
#include "components/autofill/core/browser/metrics/payments/wallet_usage_data_metrics.h"
#include "components/autofill/core/browser/payments/bnpl_manager.h"
#include "components/autofill/core/browser/payments/constants.h"
#include "components/autofill/core/browser/payments/payments_customer_data.h"
#include "components/autofill/core/browser/payments/payments_data_cleaner.h"
#include "components/autofill/core/browser/permissions/autofill_policy_service.h"
#include "components/autofill/core/browser/studies/autofill_experiments.h"
#include "components/autofill/core/browser/ui/autofill_image_fetcher_base.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service.h"
#include "components/autofill/core/common/autofill_clock.h"
#include "components/autofill/core/common/autofill_constants.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/autofill/core/common/credit_card_number_validation.h"
#include "components/autofill/core/common/dense_set.h"
#include "components/facilitated_payments/core/features/features.h"
#include "components/prefs/pref_service.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/user_selectable_type.h"
#include "components/sync/protocol/autofill_specifics.pb.h"
#include "components/sync/service/sync_user_settings.h"
#include "components/webdata/common/web_data_results.h"
#include "components/webdata/common/web_data_service_base.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/device_info.h"
#endif

namespace autofill {

using autofill_metrics::LogBnplIssuersSyncedCountAtStartup;
using autofill_metrics::LogBnplPrefToggled;
using autofill_metrics::LogMandatoryReauthOfferOptInDecision;
using autofill_metrics::MandatoryReauthOfferOptInDecision;

namespace {

// Receives the loaded profiles from the web data service and stores them in
// |*dest|. The pending handle is the address of the pending handle
// corresponding to this request type. This function is used to save both server
// and local profiles and credit cards.
template <typename ValueType>
void ReceiveLoadedDbValues(WebDataServiceBase::Handle h,
                           WDTypedResult* result,
                           WebDataServiceBase::Handle* pending_handle,
                           std::vector<ValueType>* dest) {
  DCHECK_EQ(*pending_handle, h);
  *pending_handle = 0;

  *dest = std::move(
      static_cast<WDResult<std::vector<ValueType>>*>(result)->GetValue());
}

template <typename T>
const T& Deref(T* x) {
  return *x;
}

template <typename T, base::RawPtrTraits Traits = base::RawPtrTraits::kEmpty>
const T& Deref(const raw_ptr<T, Traits>& x) {
  return *x;
}

template <typename T>
const T& Deref(const std::unique_ptr<T>& x) {
  return *x;
}

template <typename T>
const T& Deref(const T& x) {
  return x;
}

template <typename T>
typename std::vector<T>::const_iterator FindElementByGUID(
    const std::vector<T>& container,
    std::string_view guid) {
  return std::ranges::find(container, guid, [](const auto& element) {
    return Deref(element).guid();
  });
}

template <typename C>
bool FindByGUID(const C& container, std::string_view guid) {
  return FindElementByGUID(container, guid) != container.end();
}

template <typename C, typename T>
bool FindByContents(const C& container, const T& needle) {
  return std::ranges::any_of(container, [&needle](const auto& element) {
    return element->Compare(needle) == 0;
  });
}

}  // namespace

// Helper class to abstract the switching between account and profile storage
// for server cards away from the rest of PaymentsDataManager.
class PaymentsDatabaseHelper {
 public:
  PaymentsDatabaseHelper(PaymentsDataManager* payments_data_manager,
                         scoped_refptr<AutofillWebDataService> profile_database,
                         scoped_refptr<AutofillWebDataService> account_database)
      : profile_database_(profile_database),
        account_database_(account_database),
        payments_data_manager_(payments_data_manager) {
    if (!profile_database_) {
      // In some tests, there are no dbs.
      return;
    }

    // Start observing the profile database. Don't observe the account database
    // until we know that we should use it.
    profile_database_->AddObserver(payments_data_manager_);

    // If we don't have an account_database , we always use the profile database
    // for server data.
    if (!account_database_) {
      server_database_ = profile_database_;
    } else {
      // Wait for the call to SetUseAccountStorageForServerData to decide
      // which database to use for server data.
      server_database_ = nullptr;
    }
  }

  PaymentsDatabaseHelper(const PaymentsDatabaseHelper&) = delete;
  PaymentsDatabaseHelper& operator=(const PaymentsDatabaseHelper&) = delete;

  ~PaymentsDatabaseHelper() {
    if (profile_database_) {
      profile_database_->RemoveObserver(payments_data_manager_);
    }

    // If we have a different server database, also remove its observer.
    if (server_database_ && server_database_ != profile_database_) {
      server_database_->RemoveObserver(payments_data_manager_);
    }
  }

  // Returns the profile database (stores local data and synced server data
  // persisted across restarts).
  scoped_refptr<AutofillWebDataService> GetProfileDatabase() {
    return profile_database_;
  }

  // Returns the database that should be used for storing server data.
  scoped_refptr<AutofillWebDataService> GetServerDatabase() {
    return server_database_;
  }

  // Whether we're currently using the ephemeral account storage for saving
  // server data.
  bool IsUsingAccountStorageForServerData() {
    return server_database_ != profile_database_;
  }

  // Set whether this should use the passed in account storage for server
  // addresses. If false, this will use the profile_storage.
  // It's an error to call this if no account storage was passed in at
  // construction time.
  void SetUseAccountStorageForServerData(
      bool use_account_storage_for_server_cards) {
    if (!profile_database_) {
      // In some tests, there are no dbs.
      return;
    }
    scoped_refptr<AutofillWebDataService> new_server_database =
        use_account_storage_for_server_cards ? account_database_
                                             : profile_database_;
    DCHECK(new_server_database != nullptr)
        << "SetUseAccountStorageForServerData("
        << use_account_storage_for_server_cards << "): storage not available.";

    if (new_server_database == server_database_) {
      // Nothing to do :)
      return;
    }

    if (server_database_ != nullptr) {
      if (server_database_ != profile_database_) {
        // Remove the previous observer if we had any.
        server_database_->RemoveObserver(payments_data_manager_);
      }
      payments_data_manager_->CancelPendingServerQueries();
    }
    server_database_ = new_server_database;
    // We don't need to add an observer if server_database_ is equal to
    // profile_database_, because we're already observing that.
    if (server_database_ != profile_database_) {
      server_database_->AddObserver(payments_data_manager_);
    }
    // Notify the manager that the database changed.
    payments_data_manager_->Refresh();
  }

 private:
  scoped_refptr<AutofillWebDataService> profile_database_;
  scoped_refptr<AutofillWebDataService> account_database_;

  // The database that should be used for server data. This will always be equal
  // to either profile_database_, or account_database_.
  scoped_refptr<AutofillWebDataService> server_database_;

  raw_ptr<PaymentsDataManager> payments_data_manager_;
};

PaymentsDataManager::PaymentsDataManager(
    scoped_refptr<AutofillWebDataService> profile_database,
    scoped_refptr<AutofillWebDataService> account_database,
    AutofillImageFetcherBase* image_fetcher,
    PrefService* pref_service,
    syncer::SyncService* sync_service,
    signin::IdentityManager* identity_manager,
    GeoIpCountryCode variations_country_code,
    const base::i18n::LanguageTag& app_locale,
    AutofillOptimizationGuideDecider* autofill_optimization_guide_decider)
    : image_fetcher_(image_fetcher),
      autofill_optimization_guide_decider_(autofill_optimization_guide_decider),
      sync_service_(sync_service),
      identity_manager_(identity_manager),
      variations_country_code_(std::move(variations_country_code)),
      app_locale_(app_locale) {
  database_helper_ = std::make_unique<PaymentsDatabaseHelper>(
      this, profile_database, account_database);
  SetPrefService(pref_service);
  if (pref_service_) {
    autofill_metrics::LogIsAutofillPaymentMethodsEnabledAtStartup(
        IsAutofillPaymentMethodsEnabled());
    if (IsAutofillPaymentMethodsEnabled()) {
      autofill_metrics::LogIsAutofillPaymentsCvcStorageEnabledAtStartup(
          IsPaymentCvcStorageEnabled());
      if (IsCardBenefitsSyncEnabled()) {
        autofill_metrics::LogIsCreditCardBenefitsEnabledAtStartup(
            prefs::IsPaymentCardBenefitsEnabled(pref_service_));
      }
    } else {
      autofill_metrics::LogAutofillPaymentMethodsDisabledReasonAtStartup(
          *pref_service_);
    }
  }
  if (sync_service_) {
    sync_observer_.Observe(sync_service_);
  }
  OnStateChanged(sync_service_);
  if (identity_manager_) {
    identity_observer_.Observe(identity_manager_);
  }
}

PaymentsDataManager::~PaymentsDataManager() {
  CancelPendingLocalQuery(&pending_creditcards_query_);
  if (AreIbansSupported()) {
    CancelPendingLocalQuery(&pending_local_ibans_query_);
  }
  CancelPendingLocalQuery(&pending_offer_data_query_);
  CancelPendingServerQueries();
}

void PaymentsDataManager::Shutdown() {
  sync_observer_.Reset();
  identity_observer_.Reset();
}

void PaymentsDataManager::OnAutofillChangedBySync(syncer::DataType data_type) {
  if (data_type == syncer::AUTOFILL_VALUABLE ||
      data_type == syncer::AUTOFILL_WALLET_CREDENTIAL ||
      data_type == syncer::AUTOFILL_WALLET_DATA ||
      data_type == syncer::AUTOFILL_WALLET_METADATA ||
      data_type == syncer::AUTOFILL_WALLET_USAGE) {
    Refresh();
  }
}

// TODO(crbug.com/40100455): Consider splitting the function into lambdas
// specific to the callsites.
void PaymentsDataManager::OnWebDataServiceRequestDone(
    WebDataServiceBase::Handle h,
    std::unique_ptr<WDTypedResult> result) {
  DCHECK(HasPendingPaymentQueries());

  if (!result) {
    // Error from the web database.
    if (h == pending_creditcards_query_) {
      pending_creditcards_query_ = 0;
    } else if (h == pending_server_creditcards_query_) {
      pending_server_creditcards_query_ = 0;
    } else if (h == pending_server_creditcard_cloud_token_data_query_) {
      pending_server_creditcard_cloud_token_data_query_ = 0;
    } else if (h == pending_local_ibans_query_) {
      CHECK(AreIbansSupported());
      pending_local_ibans_query_ = 0;
    } else if (h == pending_server_ibans_query_) {
      CHECK(AreIbansSupported());
      pending_server_ibans_query_ = 0;
    } else if (h == pending_customer_data_query_) {
      pending_customer_data_query_ = 0;
    } else if (h == pending_offer_data_query_) {
      pending_offer_data_query_ = 0;
    } else if (h == pending_virtual_card_usage_data_query_) {
      pending_virtual_card_usage_data_query_ = 0;
    } else if (h == pending_credit_card_benefit_query_) {
      pending_credit_card_benefit_query_ = 0;
    } else if (h == pending_masked_bank_accounts_query_) {
      CHECK(AreBankAccountsSupported());
      pending_masked_bank_accounts_query_ = 0;
    } else if (h == pending_payment_instruments_query_) {
      CHECK(ArePaymentInstrumentsSupported());
      pending_payment_instruments_query_ = 0;
    } else if (h == pending_payment_instrument_creation_options_query_) {
      CHECK(ArePaymentInstrumentCreationOptionsSupported());
      pending_payment_instrument_creation_options_query_ = 0;
    }
  } else {
    switch (result->GetType()) {
      case AUTOFILL_CREDITCARDS_RESULT:
        if (h == pending_creditcards_query_) {
          ReceiveLoadedDbValues(h, result.get(), &pending_creditcards_query_,
                                &local_credit_cards_);
        } else {
          DCHECK_EQ(h, pending_server_creditcards_query_)
              << "received creditcards from invalid request.";
          ReceiveLoadedDbValues(h, result.get(),
                                &pending_server_creditcards_query_,
                                &server_credit_cards_);
          OnServerCreditCardsRefreshed();
        }
        break;
      case AUTOFILL_CLOUDTOKEN_RESULT:
        DCHECK_EQ(h, pending_server_creditcard_cloud_token_data_query_)
            << "received credit card cloud token data from invalid request.";
        ReceiveLoadedDbValues(
            h, result.get(), &pending_server_creditcard_cloud_token_data_query_,
            &server_credit_card_cloud_token_data_);
        break;
      case AUTOFILL_IBANS_RESULT:
        CHECK(AreIbansSupported());
        if (h == pending_local_ibans_query_) {
          ReceiveLoadedDbValues(h, result.get(), &pending_local_ibans_query_,
                                &local_ibans_);
        } else {
          DCHECK_EQ(h, pending_server_ibans_query_)
              << "received ibans from invalid request.";
          ReceiveLoadedDbValues(h, result.get(), &pending_server_ibans_query_,
                                &server_ibans_);
        }
        break;
      case AUTOFILL_CUSTOMERDATA_RESULT:
        DCHECK_EQ(h, pending_customer_data_query_)
            << "received customer data from invalid request.";
        pending_customer_data_query_ = 0;

        payments_customer_data_ =
            static_cast<WDResult<std::unique_ptr<PaymentsCustomerData>>*>(
                result.get())
                ->GetValue();
        break;
      case AUTOFILL_OFFER_DATA:
        DCHECK_EQ(h, pending_offer_data_query_)
            << "received autofill offer data from invalid request.";
        ReceiveLoadedDbValues(h, result.get(), &pending_offer_data_query_,
                              &autofill_offer_data_);
        break;
      case AUTOFILL_VIRTUAL_CARD_USAGE_DATA:
        DCHECK_EQ(h, pending_virtual_card_usage_data_query_)
            << "received autofill virtual card usage data from invalid "
               "request.";
        ReceiveLoadedDbValues(h, result.get(),
                              &pending_virtual_card_usage_data_query_,
                              &autofill_virtual_card_usage_data_);
        break;
      case CREDIT_CARD_BENEFIT_RESULT:
        DCHECK_EQ(h, pending_credit_card_benefit_query_)
            << "received credit card benefit from invalid request.";
        ReceiveLoadedDbValues(h, result.get(),
                              &pending_credit_card_benefit_query_,
                              &credit_card_benefits_);
        break;
      case MASKED_BANK_ACCOUNTS_RESULT:
        CHECK(AreBankAccountsSupported());
        DCHECK_EQ(h, pending_masked_bank_accounts_query_)
            << "received masked bank accounts from invalid request.";
        ReceiveLoadedDbValues(h, result.get(),
                              &pending_masked_bank_accounts_query_,
                              &masked_bank_accounts_);
        OnMaskedBankAccountsRefreshed();
        break;
      case PAYMENT_INSTRUMENT_RESULT: {
        CHECK(ArePaymentInstrumentsSupported());
        DCHECK_EQ(h, pending_payment_instruments_query_)
            << "received payment instruments from invalid request.";
        std::vector<sync_pb::PaymentInstrument> payment_instruments;
        ReceiveLoadedDbValues(h, result.get(),
                              &pending_payment_instruments_query_,
                              &payment_instruments);
        ewallet_accounts_.clear();
        linked_bnpl_issuers_.clear();
        for (sync_pb::PaymentInstrument& payment_instrument :
             payment_instruments) {
          if (AreEwalletAccountsSupported()) {
            CacheIfEwalletPaymentInstrument(payment_instrument);
          }
          if (AreBnplIssuersSupported()) {
            CacheIfLinkedBnplPaymentInstrument(payment_instrument);
          }
        }
        OnPaymentInstrumentsRefreshed(payment_instruments);
        break;
      }
      case PAYMENT_INSTRUMENT_CREATION_OPTION_RESULT: {
        CHECK(ArePaymentInstrumentCreationOptionsSupported());
        DCHECK_EQ(h, pending_payment_instrument_creation_options_query_)
            << "received payment instrument creation options from invalid "
               "request.";
        std::vector<sync_pb::PaymentInstrumentCreationOption>
            payment_instrument_creation_options;
        ReceiveLoadedDbValues(
            h, result.get(),
            &pending_payment_instrument_creation_options_query_,
            &payment_instrument_creation_options);
        OnPaymentInstrumentCreationOptionsRefreshed(
            payment_instrument_creation_options);
        break;
      }
      default:
        NOTREACHED();
    }
  }

  if (HasPendingPaymentQueries()) {
    return;
  }

  if (!database_helper_->GetServerDatabase()) {
    DLOG(WARNING) << "There are no pending queries but the server database "
                     "wasn't set yet, so some data might be missing. Maybe "
                     "SetSyncService() wasn't called yet.";
    return;
  }

  if (!is_payments_data_loaded_) {
    is_payments_data_loaded_ = true;
    LogStoredPaymentsDataMetrics();
    PaymentsDataCleaner(this).CleanupPaymentsData();
  }

  if (autofill_optimization_guide_decider_) {
    autofill_optimization_guide_decider_->OnPaymentsDataLoaded(*this);
  }

  NotifyObservers();

  std::vector<base::OnceClosure> callbacks =
      std::exchange(refresh_complete_callbacks_, {});
  for (base::OnceClosure& callback : callbacks) {
    std::move(callback).Run();
  }
}

bool PaymentsDataManager::ShouldShowBnplSettings() const {
  // Check `kAutofillEnableBuyNowPayLater` only if the user has seen a BNPL
  // suggestion before, or there are already linked issuers present, to avoid
  // unnecessary feature flag checks. The linked issuer check is due to the fact
  // that users can link BNPL issuers outside of Chrome - these users should be
  // considered as part of the experiment and be able to see the toggle and
  // their issuers on the settings page. Otherwise, users that navigate to the
  // settings page can enroll in the experiment, with very little guarantee they
  // will actually use the BNPL feature.
  return (IsAutofillHasSeenBnplPrefEnabled() ||
          !linked_bnpl_issuers_.empty()) &&
         base::FeatureList::IsEnabled(features::kAutofillEnableBuyNowPayLater);
}

CoreAccountInfo PaymentsDataManager::GetAccountInfoForPaymentsServer() const {
  // Return the account of the active signed-in user irrespective of whether
  // they enabled sync or not.
  return identity_manager_->GetPrimaryAccountInfo(
      signin::ConsentLevel::kSignin);
}

bool PaymentsDataManager::IsSyncFeatureEnabledForPaymentsServerMetrics() const {
  // TODO(crbug.com/40066949): Simplify once ConsentLevel::kSync and
  // SyncService::IsSyncFeatureEnabled() are deleted from the codebase.
  return sync_service_ && sync_service_->IsSyncFeatureEnabled();
}

void PaymentsDataManager::OnStateChanged(syncer::SyncService* sync_service) {
  DCHECK_EQ(sync_service_, sync_service);

  // Use the ephemeral account storage when the user didn't enable the sync
  // feature explicitly. `sync_service` is nullptr-checked because this
  // method can also be used (apart from the Sync service observer's calls) in
  // SetSyncService() where setting a nullptr is possible.
  // TODO(crbug.com/40066949): Simplify once ConsentLevel::kSync and
  // SyncService::IsSyncFeatureEnabled() are deleted from the codebase.
  database_helper_->SetUseAccountStorageForServerData(
      sync_service && !sync_service->IsSyncFeatureEnabled());
}

void PaymentsDataManager::OnSyncShutdown(syncer::SyncService*) {
  // Unreachable, since the service owning this instance is Shutdown() before
  // the SyncService.
  NOTREACHED();
}

void PaymentsDataManager::OnAccountsCookieDeletedByUserAction() {
  // Clear all the Sync Transport feature opt-ins.
  prefs::ClearSyncTransportOptIns(pref_service_);
}

void PaymentsDataManager::OnIdentityManagerShutdown(
    signin::IdentityManager* identity_manager) {
  CHECK_EQ(identity_manager, identity_manager_);
  identity_observer_.Reset();
}

void PaymentsDataManager::Refresh() {
  LoadCreditCards();
  LoadCreditCardCloudTokenData();
  if (AreIbansSupported()) {
    LoadIbans();
  }
  if (AreBankAccountsSupported()) {
    LoadMaskedBankAccounts();
  }
  if (ArePaymentInstrumentsSupported()) {
    LoadPaymentInstruments();
  }
  LoadPaymentsCustomerData();
  LoadAutofillOffers();
  LoadVirtualCardUsageData();
  if (IsCardBenefitsSyncEnabled() && IsCardBenefitsPrefEnabled()) {
    LoadCreditCardBenefits();
  }
  if (ArePaymentInstrumentCreationOptionsSupported()) {
    LoadPaymentInstrumentCreationOptions();
  }
}

void PaymentsDataManager::AddServerIbanForTest(std::unique_ptr<Iban> iban) {
  server_ibans_.push_back(std::move(iban));
}

const Iban* PaymentsDataManager::GetIbanByGUID(const std::string& guid) const {
  auto iter = FindElementByGUID(local_ibans_, guid);
  return iter != local_ibans_.end() ? iter->get() : nullptr;
}

const Iban* PaymentsDataManager::GetIbanByInstrumentId(
    int64_t instrument_id) const {
  for (const Iban* iban : GetServerIbans()) {
    if (iban->instrument_id() == instrument_id) {
      return iban;
    }
  }
  return nullptr;
}

const CreditCard* PaymentsDataManager::GetCreditCardByGUID(
    const std::string& guid) const {
  const std::vector<const CreditCard*>& credit_cards = GetCreditCards();
  auto iter = FindElementByGUID(credit_cards, guid);
  return iter != credit_cards.end() ? *iter : nullptr;
}

CreditCard* PaymentsDataManager::GetMutableCreditCardByGUID(
    const std::string& guid) {
  return const_cast<CreditCard*>(GetCreditCardByGUID(guid));
}

const CreditCard* PaymentsDataManager::GetCreditCardByNumber(
    const std::string& number) const {
  CreditCard numbered_card;
  numbered_card.SetNumber(base::ASCIIToUTF16(number));
  for (const CreditCard* credit_card : GetCreditCards()) {
    DCHECK(credit_card);
    if (credit_card->MatchingCardDetails(numbered_card)) {
      return credit_card;
    }
  }
  return nullptr;
}

const CreditCard* PaymentsDataManager::GetCreditCardByInstrumentId(
    int64_t instrument_id) const {
  const std::vector<const CreditCard*> credit_cards = GetCreditCards();
  for (const CreditCard* credit_card : credit_cards) {
    if (credit_card->instrument_id() == instrument_id) {
      return credit_card;
    }
  }
  return nullptr;
}

const CreditCard* PaymentsDataManager::GetCreditCardByServerId(
    const std::string& server_id) const {
  for (const CreditCard* credit_card : GetServerCreditCards()) {
    if (credit_card->server_id() == server_id) {
      return credit_card;
    }
  }
  return nullptr;
}

template <typename T>
std::optional<T> PaymentsDataManager::GetCreditCardBenefitByInstrumentId(
    CreditCardBenefitBase::LinkedCardInstrumentId instrument_id,
    base::FunctionRef<bool(const T&)> filter) const {
  if (!IsAutofillWalletImportEnabled() || !IsAutofillPaymentMethodsEnabled()) {
    return std::nullopt;
  }
  base::Time now = AutofillClock::Now();
  for (const CreditCardBenefit& benefit : credit_card_benefits_) {
    if (const auto* b = std::get_if<T>(&benefit);
        b && b->linked_card_instrument_id() == instrument_id &&
        b->start_time() <= now && now < b->expiry_time() && filter(*b)) {
      return *b;
    }
  }
  return std::nullopt;
}

std::optional<CreditCardFlatRateBenefit>
PaymentsDataManager::GetFlatRateBenefitByInstrumentId(
    const CreditCardBenefitBase::LinkedCardInstrumentId instrument_id) const {
  return GetCreditCardBenefitByInstrumentId<CreditCardFlatRateBenefit>(
      instrument_id);
}

std::optional<CreditCardCategoryBenefit>
PaymentsDataManager::GetCategoryBenefitByInstrumentIdAndCategory(
    const CreditCardBenefitBase::LinkedCardInstrumentId instrument_id,
    const CreditCardCategoryBenefit::BenefitCategory benefit_category) const {
  return GetCreditCardBenefitByInstrumentId<CreditCardCategoryBenefit>(
      instrument_id, [&benefit_category](const CreditCardCategoryBenefit& b) {
        return b.benefit_category() == benefit_category;
      });
}

std::optional<CreditCardMerchantBenefit>
PaymentsDataManager::GetMerchantBenefitByInstrumentIdAndOrigin(
    const CreditCardBenefitBase::LinkedCardInstrumentId instrument_id,
    const url::Origin& merchant_origin) const {
  return GetCreditCardBenefitByInstrumentId<CreditCardMerchantBenefit>(
      instrument_id, [&merchant_origin](const CreditCardMerchantBenefit& b) {
        return b.merchant_domains().contains(merchant_origin);
      });
}

std::optional<CreditCardBenefit>
PaymentsDataManager::GetApplicableBenefitForCardAndOrigin(
    const CreditCard& credit_card,
    const url::Origin& origin,
    const AutofillOptimizationGuideDecider* optimization_guide) const {
  // Ensures that benefit suggestions can be displayed.
  if (ShouldBlockCardBenefitSuggestionLabels()) {
    return std::nullopt;
  }

  CreditCardBenefitBase::LinkedCardInstrumentId benefit_instrument_id(
      credit_card.instrument_id());

  // 1. Check merchant benefit.
  std::optional<CreditCardMerchantBenefit> merchant_benefit =
      GetMerchantBenefitByInstrumentIdAndOrigin(benefit_instrument_id, origin);
  if (merchant_benefit && merchant_benefit->IsActiveBenefit()) {
    return *merchant_benefit;
  }

  // 2. Check category benefit.
  // TODO(crbug.com/331961211): Query PaymentsDataManager before Optimization
  // Guide for category benefits
  if (optimization_guide) {
    // Search for a matching subcategory type.
    // Note: Merchant URLs can match multiple category types. In such cases,
    // only the more specific category (subcategory) is returned. For example,
    // a hotel booking website qualifies as both "hotel" and "travel" at the
    // same time; the more specific "hotel" category will be returned here.
    CreditCardCategoryBenefit::BenefitCategory category_benefit_type =
        optimization_guide->AttemptToGetEligibleCreditCardBenefitCategory(
            credit_card.benefit_source(), origin.GetURL());
    if (category_benefit_type !=
        CreditCardCategoryBenefit::BenefitCategory::kUnknownBenefitCategory) {
      std::optional<CreditCardCategoryBenefit> category_benefit =
          GetCategoryBenefitByInstrumentIdAndCategory(benefit_instrument_id,
                                                      category_benefit_type);
      if (category_benefit && category_benefit->IsActiveBenefit()) {
        return *category_benefit;
      }

      // If no subcategory benefit was found for the current category, try
      // searching the parent category that the subcategory benefit is tied to.
      // For example, if the merchant is identified as hotel category, but no
      // benefits are found for this category, then we try to search for a
      // general travel category benefit.
      if (CreditCardCategoryBenefit::IsTravelSubcategory(
              category_benefit_type) &&
          base::FeatureList::IsEnabled(
              features::
                  kAutofillEnableTravelCategoryAndMerchantBenefitsFromCurinos)) {
        std::optional<CreditCardCategoryBenefit> travel_category_benefit =
            GetCategoryBenefitByInstrumentIdAndCategory(
                benefit_instrument_id,
                CreditCardCategoryBenefit::BenefitCategory::kTravel);
        if (travel_category_benefit &&
            travel_category_benefit->IsActiveBenefit()) {
          return *travel_category_benefit;
        }
      }
    }
  }

  // 3. Check flat rate benefit.
  std::optional<CreditCardFlatRateBenefit> flat_rate_benefit =
      GetFlatRateBenefitByInstrumentId(benefit_instrument_id);
  if (flat_rate_benefit && flat_rate_benefit->IsActiveBenefit()) {
    // Return `nullopt` if flat rate benefit is blocked on the current merchant.
    if (base::FeatureList::IsEnabled(
            features::kAutofillEnableFlatRateCardBenefitsBlocklist) &&
        optimization_guide &&
        optimization_guide->ShouldBlockFlatRateBenefitSuggestionLabelsForUrl(
            origin.GetURL())) {
      return std::nullopt;
    }
    return *flat_rate_benefit;
  }

  // No eligible benefit to display.
  return std::nullopt;
}

std::vector<const CreditCard*> PaymentsDataManager::GetLocalCreditCards()
    const {
  return base::ToVector<const CreditCard*>(local_credit_cards_,
                                           &std::unique_ptr<CreditCard>::get);
}

std::vector<const CreditCard*> PaymentsDataManager::GetServerCreditCards()
    const {
  if (!IsAutofillWalletImportEnabled()) {
    return {};
  }
  return base::ToVector<const CreditCard*>(server_credit_cards_,
                                           &std::unique_ptr<CreditCard>::get);
}

std::vector<const CreditCard*> PaymentsDataManager::GetCreditCards() const {
  std::vector<const CreditCard*> result;
  result.reserve(local_credit_cards_.size() + server_credit_cards_.size());
  for (const auto& card : local_credit_cards_) {
    result.push_back(card.get());
  }
  if (IsAutofillWalletImportEnabled()) {
    for (const auto& card : server_credit_cards_) {
      result.push_back(card.get());
    }
  }
  return result;
}

std::vector<const Iban*> PaymentsDataManager::GetLocalIbans() const {
  return base::ToVector<const Iban*>(local_ibans_, &std::unique_ptr<Iban>::get);
}

std::vector<const Iban*> PaymentsDataManager::GetServerIbans() const {
  if (!IsAutofillWalletImportEnabled()) {
    return {};
  }
  return base::ToVector<const Iban*>(server_ibans_,
                                     &std::unique_ptr<Iban>::get);
}

std::vector<const Iban*> PaymentsDataManager::GetIbans() const {
  std::vector<const Iban*> result;
  result.reserve(local_ibans_.size() + server_ibans_.size());
  if (IsAutofillWalletImportEnabled()) {
    for (const std::unique_ptr<Iban>& iban : server_ibans_) {
      result.push_back(iban.get());
    }
  }

  for (const std::unique_ptr<Iban>& iban : local_ibans_) {
    result.push_back(iban.get());
  }
  return result;
}

std::vector<Iban> PaymentsDataManager::GetOrderedIbansToSuggest() const {
  std::vector<const Iban*> available_ibans =
      ShouldSuggestServerPaymentMethods() ? GetIbans() : GetLocalIbans();
  // Remove any IBAN from the returned list if it's a local IBAN and its
  // prefix, suffix, and length matches any existing server IBAN.
  std::erase_if(available_ibans, [this](const Iban* iban) {
    return iban->record_type() == Iban::kLocalIban &&
           std::ranges::any_of(
               server_ibans_, [&](const std::unique_ptr<Iban>& server_iban) {
                 return server_iban->MatchesPrefixAndSuffix(*iban);
               });
  });

  std::ranges::sort(available_ibans, [comparison_time = AutofillClock::Now()](
                                         const Iban* iban0, const Iban* iban1) {
    return iban0->usage_history().HasGreaterRankingThan(iban1->usage_history(),
                                                        comparison_time);
  });

  return base::ToVector(available_ibans,
                        [](const Iban* iban) { return *iban; });
}

bool PaymentsDataManager::HasMaskedBankAccounts() const {
  if (!IsAutofillPaymentMethodsEnabled()) {
    return false;
  }
  return !masked_bank_accounts_.empty();
}

base::span<const BnplIssuer> PaymentsDataManager::GetLinkedBnplIssuers() const {
  if (!IsAutofillPaymentMethodsEnabled() || !IsAutofillBnplPrefEnabled() ||
      !AreBnplIssuersSupported()) {
    return {};
  }
  return linked_bnpl_issuers_;
}

bool PaymentsDataManager::HasEwalletAccounts() const {
  if (!IsAutofillPaymentMethodsEnabled()) {
    return false;
  }
  return !ewallet_accounts_.empty();
}

base::span<const BankAccount> PaymentsDataManager::GetMaskedBankAccounts()
    const {
  if (!HasMaskedBankAccounts()) {
    return {};
  }
  return masked_bank_accounts_;
}

base::span<const Ewallet> PaymentsDataManager::GetEwalletAccounts() const {
  if (!HasEwalletAccounts()) {
    return {};
  }
  return ewallet_accounts_;
}

base::span<const Ewallet> PaymentsDataManager::GetEwalletCreationOptions()
    const {
  if (!IsAutofillPaymentMethodsEnabled() ||
      !AreEwalletCreationOptionsSupported()) {
    return {};
  }
  return ewallet_creation_options_;
}

PaymentsCustomerData* PaymentsDataManager::GetPaymentsCustomerData() const {
  return payments_customer_data_ ? payments_customer_data_.get() : nullptr;
}

std::vector<CreditCardCloudTokenData*>
PaymentsDataManager::GetCreditCardCloudTokenData() const {
  if (!IsAutofillWalletImportEnabled()) {
    return {};
  }
  return base::ToVector(server_credit_card_cloud_token_data_,
                        &std::unique_ptr<CreditCardCloudTokenData>::get);
}

std::vector<const AutofillOfferData*> PaymentsDataManager::GetAutofillOffers()
    const {
  if (!IsAutofillWalletImportEnabled() || !IsAutofillOffersEnabled()) {
    return {};
  }
  return base::ToVector<const AutofillOfferData*>(
      autofill_offer_data_, &std::unique_ptr<AutofillOfferData>::get);
}

std::vector<const AutofillOfferData*>
PaymentsDataManager::GetActiveAutofillPromoCodeOffers() const {
  if (!base::FeatureList::IsEnabled(
          features::kAutofillEnableWalletDirectOffers)) {
    return {};
  }
  const bool skip_locale_and_country_check = base::FeatureList::IsEnabled(
      features::kAutofillDisableWalletDirectOffersLocaleCountryCheckForTesting);
  if (!skip_locale_and_country_check &&
      ((app_locale_ != base::i18n::GetKnownLanguageTag("en-US") &&
        app_locale_ != base::i18n::GetKnownLanguageTag("en-CA") &&
        app_locale_ != base::i18n::GetKnownLanguageTag("en-GB")) ||
       GetCountryCodeForExperimentGroup() != "US")) {
    return {};
  }
  std::vector<const AutofillOfferData*> active_promo_code_offers =
      GetAutofillOffers();
  // TODO(crbug.com/546252995): Drop empty promo codes at the sync
  // bridge / disk loading level instead of filtering them here.
  std::erase_if(active_promo_code_offers, [](const AutofillOfferData* offer) {
    return !offer->IsActive() || offer->GetPromoCode().empty();
  });
  return active_promo_code_offers;
}

std::vector<const AutofillOfferData*>
PaymentsDataManager::GetAutofillOffersForSettings() const {
  if (!base::FeatureList::IsEnabled(
          features::kAutofillEnableWalletDirectOffers)) {
    return {};
  }
  // All offers stored on the client are returned, including expired ones and
  // ones that can't be used for filling, e.g. because of the locale or country,
  // so that users can see all of them.
  return base::ToVector<const AutofillOfferData*>(
      autofill_offer_data_, &std::unique_ptr<AutofillOfferData>::get);
}

std::vector<const AutofillOfferData*>
PaymentsDataManager::GetActiveAutofillPromoCodeOffersForOrigin(
    GURL origin) const {
  std::vector<const AutofillOfferData*> promo_code_offers_for_origin =
      GetActiveAutofillPromoCodeOffers();
  std::erase_if(promo_code_offers_for_origin,
                [&origin](const AutofillOfferData* offer) {
                  return !offer->IsEligibleForOrigin(origin);
                });
  // `GetAutofillOffers()` only checks global policy rules, so check
  // site-specific ones for `origin` here.
  if (!promo_code_offers_for_origin.empty() && pref_service_ &&
      AutofillPolicyService::IsAutofillTypeBlockedByPolicyFromPref(
          *pref_service_, origin,
          AutofillPolicyService::
              GetOffersAndLoyaltyCardsPolicyDataCategory())) {
    return {};
  }
  return promo_code_offers_for_origin;
}

GURL PaymentsDataManager::GetCardArtURL(const CreditCard& credit_card) const {
  if (credit_card.card_art_url().is_valid()) {
    return credit_card.card_art_url();
  }

  if (credit_card.record_type() == CreditCard::RecordType::kLocalCard) {
    const CreditCard* server_duplicate_card =
        GetServerCardForLocalCard(&credit_card);
    if (server_duplicate_card) {
      return server_duplicate_card->card_art_url();
    }
  }

  return GURL();
}

const gfx::Image* PaymentsDataManager::GetCreditCardArtImageForUrl(
    const GURL& card_art_url) const {
  if (!card_art_url.is_valid()) {
    return nullptr;
  }

  if (const gfx::Image* cached_image =
          GetCachedCardArtImageForUrl(card_art_url)) {
    return cached_image;
  }

  // The sizes are used on Android, but ignored on desktop.
  if (image_fetcher_) {
    image_fetcher_->FetchCreditCardArtImagesForURLs(
        base::span_from_ref(card_art_url),
        {AutofillImageFetcherBase::ImageSize::kSmall,
         AutofillImageFetcherBase::ImageSize::kLarge});
  }
  return nullptr;
}

const gfx::Image* PaymentsDataManager::GetCachedCardArtImageForUrl(
    const GURL& card_art_url) const {
  if (!IsAutofillWalletImportEnabled()) {
    return nullptr;
  }
  if (!card_art_url.is_valid()) {
    return nullptr;
  }
  if (!image_fetcher_) {
    return nullptr;
  }
  return image_fetcher_->GetCachedImageForUrl(
      card_art_url, AutofillImageFetcherBase::ImageType::kCreditCardArtImage);
}

base::span<const BnplIssuer> PaymentsDataManager::GetUnlinkedBnplIssuers()
    const {
  if (!IsAutofillPaymentMethodsEnabled() || !IsAutofillBnplPrefEnabled() ||
      !AreBnplIssuersSupported()) {
    return {};
  }
  return unlinked_bnpl_issuers_;
}

std::vector<BnplIssuer> PaymentsDataManager::GetBnplIssuers() const {
  if (!IsAutofillPaymentMethodsEnabled() || !IsAutofillBnplPrefEnabled() ||
      !AreBnplIssuersSupported()) {
    return {};
  }

  std::vector<BnplIssuer> result;
  result.reserve(linked_bnpl_issuers_.size() + unlinked_bnpl_issuers_.size());
  base::Extend(result, linked_bnpl_issuers_);
  base::Extend(result, unlinked_bnpl_issuers_);
  return result;
}

void PaymentsDataManager::SetPrefService(PrefService* pref_service) {
  pref_registrar_.Reset();
  pref_service_ = pref_service;
  // `pref_service_` can be nullptr in tests.
  if (!pref_service_) {
    return;
  }
  pref_registrar_.Init(pref_service);
  pref_registrar_.Add(prefs::kAutofillCreditCardEnabled,
                      base::BindRepeating(&PaymentsDataManager::Refresh,
                                          base::Unretained(this)));
  pref_registrar_.Add(
      prefs::kAutofillPaymentCardBenefits,
      base::BindRepeating(
          &PaymentsDataManager::OnAutofillPaymentsCardBenefitsPrefChange,
          base::Unretained(this)));
  pref_registrar_.Add(
      prefs::kAutofillBnplEnabled,
      base::BindRepeating(&PaymentsDataManager::OnBnplEnabledPrefChange,
                          base::Unretained(this)));
  // `GetAutofillOffers()` depends on this pref, so observers must be notified
  // when it changes.
  pref_registrar_.Add(prefs::kAutofillOffersAndLoyaltyCardsEnabled,
                      base::BindRepeating(&PaymentsDataManager::NotifyObservers,
                                          base::Unretained(this)));
  // The `AutofillSettings` policy can block payments data and offers, so
  // observers must be notified when it changes.
  pref_registrar_.Add(prefs::kAutofillTypesBlocked,
                      base::BindRepeating(&PaymentsDataManager::NotifyObservers,
                                          base::Unretained(this)));
}

bool PaymentsDataManager::IsAutofillBnplPrefEnabled() const {
  return prefs::IsAutofillBnplEnabled(pref_service_);
}

void PaymentsDataManager::NotifyObservers() {
  if (!HasPendingPaymentQueries()) {
    for (Observer& o : observers_) {
      o.OnPaymentsDataChanged();
    }
  }
}

bool PaymentsDataManager::IsCardEligibleForBenefits(
    const CreditCard& card) const {
#if !BUILDFLAG(IS_IOS)
  const std::string& benefit_source = card.benefit_source();
  // Benefits sourced from American Express of Bank of Montreal are always
  // eligible.
  if (benefit_source == kAmexCardBenefitSource ||
      benefit_source == kBmoCardBenefitSource) {
    return true;
  }

  if (benefit_source == kCurinosCardBenefitSource) {
    CreditCardBenefitBase::LinkedCardInstrumentId instrument_id(
        card.instrument_id());
    // Flat rate benefits sourced from Curinos are always eligible.
    if (GetFlatRateBenefitByInstrumentId(instrument_id)) {
      return true;
    }
    // Travel category, subcategory, and merchant benefits sourced from Curinos
    // are currently restricted by an experiment.
    if (GetCreditCardBenefitByInstrumentId<CreditCardCategoryBenefit>(
            instrument_id,
            [](const CreditCardCategoryBenefit& benefit) {
              return benefit.benefit_category() ==
                         CreditCardCategoryBenefit::BenefitCategory::kTravel ||
                     CreditCardCategoryBenefit::IsTravelSubcategory(
                         benefit.benefit_category());
            }) ||
        GetCreditCardBenefitByInstrumentId<CreditCardMerchantBenefit>(
            instrument_id,
            [](const CreditCardMerchantBenefit&) { return true; })) {
      return base::FeatureList::IsEnabled(
          features::
              kAutofillEnableTravelCategoryAndMerchantBenefitsFromCurinos);
    }
  }
  return false;
#else
  return false;
#endif  // !BUILDFLAG(IS_IOS)
}

bool PaymentsDataManager::ShouldBlockCardBenefitSuggestionLabels() const {
  // Benefits are only supported for app locale set to U.S. English or Great
  // Britain English.
  return app_locale_ != base::i18n::GetKnownLanguageTag("en-US") &&
         app_locale_ != base::i18n::GetKnownLanguageTag("en-GB");
}

bool PaymentsDataManager::IsCardBenefitsPrefEnabled() const {
  return prefs::IsPaymentCardBenefitsEnabled(pref_service_);
}

bool PaymentsDataManager::IsCardBenefitsSyncEnabled() const {
  return base::FeatureList::IsEnabled(
      features::kAutofillEnableCardBenefitsSync);
}

bool PaymentsDataManager::IsAutofillPaymentMethodsEnabled() const {
  if (!pref_service_) {
    return false;
  }
  return !AutofillPolicyService::IsAutofillTypeBlockedByPolicyFromPref(
      *pref_service_, GURL(),
      AutofillClient::AutofillPolicyDataCategory::kPayments);
}

bool PaymentsDataManager::IsAutofillOffersEnabled() const {
  const AutofillClient::AutofillPolicyDataCategory category =
      AutofillPolicyService::GetOffersAndLoyaltyCardsPolicyDataCategory();
  if (category == AutofillClient::AutofillPolicyDataCategory::kPayments) {
    return IsAutofillPaymentMethodsEnabled();
  }
  return pref_service_ &&
         !AutofillPolicyService::IsAutofillTypeBlockedByPolicyFromPref(
             *pref_service_, GURL(), category);
}

bool PaymentsDataManager::IsAutofillHasSeenIbanPrefEnabled() const {
  return prefs::HasSeenIban(pref_service_);
}

void PaymentsDataManager::SetAutofillHasSeenIban() {
  prefs::SetAutofillHasSeenIban(pref_service_);
}

bool PaymentsDataManager::IsAutofillHasSeenBnplPrefEnabled() const {
  return prefs::HasSeenBnpl(pref_service_);
}

void PaymentsDataManager::SetAutofillHasSeenBnpl() {
  prefs::SetAutofillHasSeenBnpl(pref_service_);
}

bool PaymentsDataManager::IsAutofillAmountExtractionAiTermsSeenPrefEnabled()
    const {
  // The testing flag acts as a testing override to force the "AI terms not
  // seen" flow.
  if (base::FeatureList::IsEnabled(
          features::
              kAutofillAiBasedAmountExtractionIgnoreSeenTermsForTesting)) {
    return false;
  }

  return base::FeatureList::IsEnabled(
             features::kAutofillEnableAiBasedAmountExtraction) &&
         prefs::AmountExtractionAiTermsSeen(pref_service_);
}

void PaymentsDataManager::SetAutofillAmountExtractionAiTermsSeen() {
  if (base::FeatureList::IsEnabled(
          features::kAutofillEnableAiBasedAmountExtraction)) {
    prefs::SetAutofillAmountExtractionAiTermsSeen(pref_service_);
  }
}

bool PaymentsDataManager::IsAutofillWalletImportEnabled() const {
  if (is_syncing_for_test_) {
    return true;
  }

  if (!sync_service_) {
    // Without `sync_service_`, namely in off-the-record profiles, wallet import
    // is effectively disabled.
    return false;
  }

  return sync_service_->GetUserSettings()->GetSelectedTypes().Has(
      syncer::UserSelectableType::kPayments);
}

bool PaymentsDataManager::IsPaymentsWalletSyncTransportEnabled() const {
  if (!sync_service_ || !identity_manager_ ||
      sync_service_->GetAccountInfo().IsEmpty() ||
      sync_service_->GetTransportState() ==
          syncer::SyncService::TransportState::PAUSED) {
    return false;
  }
  // TODO(crbug.com/40066949): Simplify (merge with IsPaymentsDownloadActive())
  // once ConsentLevel::kSync and SyncService::IsSyncFeatureEnabled() are
  // deleted from the codebase.
  return !sync_service_->IsSyncFeatureEnabled() &&
         sync_service_->GetActiveDataTypes().Has(syncer::AUTOFILL_WALLET_DATA);
}

bool PaymentsDataManager::IsPaymentsDownloadActive() const {
  if (!sync_service_ || !identity_manager_ ||
      sync_service_->GetAccountInfo().IsEmpty() ||
      sync_service_->GetTransportState() ==
          syncer::SyncService::TransportState::PAUSED) {
    return false;
  }
  // TODO(crbug.com/40066949): Simplify (merge with
  // IsPaymentsWalletSyncTransportEnabled()) once ConsentLevel::kSync and
  // SyncService::IsSyncFeatureEnabled() are deleted from the codebase.
  return sync_service_->IsSyncFeatureEnabled() ||
         sync_service_->GetActiveDataTypes().Has(syncer::AUTOFILL_WALLET_DATA);
}

AutofillMetrics::PaymentsSigninState
PaymentsDataManager::GetPaymentsSigninStateForMetrics() const {
  using PaymentsSigninState = AutofillMetrics::PaymentsSigninState;

  // Check if the user is signed out.
  if (!sync_service_ || !identity_manager_ ||
      sync_service_->GetAccountInfo().IsEmpty()) {
    return PaymentsSigninState::kSignedOut;
  }

  if (sync_service_->GetTransportState() ==
      syncer::SyncService::TransportState::PAUSED) {
    return PaymentsSigninState::kSyncPaused;
  }

  // Check if the user has turned on sync.
  // TODO(crbug.com/40066949): Simplify once ConsentLevel::kSync and
  // SyncService::IsSyncFeatureEnabled() are deleted from the codebase.
  if (sync_service_->IsSyncFeatureEnabled()) {
    return PaymentsSigninState::kSignedInAndSyncFeatureEnabled;
  }

  // Check if Wallet data types are supported.
  if (sync_service_->GetActiveDataTypes().Has(syncer::AUTOFILL_WALLET_DATA)) {
    return PaymentsSigninState::kSignedInAndWalletSyncTransportEnabled;
  }

  return PaymentsSigninState::kSignedIn;
}

bool PaymentsDataManager::IsCardPresentAsBothLocalAndServerCards(
    const CreditCard& credit_card) {
  for (const CreditCard* card_from_list : GetCreditCards()) {
    if (credit_card.IsLocalOrServerDuplicateOf(*card_from_list)) {
      return true;
    }
  }
  return false;
}

const CreditCard* PaymentsDataManager::GetServerCardForLocalCard(
    const CreditCard* local_card) const {
  DCHECK(local_card);
  if (local_card->record_type() != CreditCard::RecordType::kLocalCard) {
    return nullptr;
  }

  std::vector<const CreditCard*> server_cards = GetServerCreditCards();
  auto it =
      std::ranges::find_if(server_cards, [&](const CreditCard* server_card) {
        return local_card->IsLocalOrServerDuplicateOf(*server_card);
      });
  return it != server_cards.end() ? *it : nullptr;
}

std::string PaymentsDataManager::OnAcceptedLocalCreditCardSave(
    const CreditCard& imported_card) {
  DCHECK(!imported_card.number().empty());
  return SaveImportedCreditCard(imported_card);
}

std::string PaymentsDataManager::OnAcceptedLocalIbanSave(Iban imported_iban) {
  DCHECK(!imported_iban.value().empty());
  // If an existing IBAN is found, call `UpdateIban()`, otherwise,
  // `AddAsLocalIban()`. `local_ibans_` will be in sync with the local web
  // database as of `Refresh()` which will be called by both `UpdateIban()` and
  // `AddAsLocalIban()`.
  for (auto& iban : local_ibans_) {
    if (iban->value() == imported_iban.value()) {
      // Set the GUID of the IBAN to the one that matches it in
      // `local_ibans_` so that UpdateIban() will be able to update the
      // specific IBAN.
      imported_iban.set_identifier(Iban::Guid(iban->guid()));
      return UpdateIban(imported_iban);
    }
  }
  return AddAsLocalIban(std::move(imported_iban));
}

bool PaymentsDataManager::IsKnownCard(const CreditCard& credit_card) const {
  const auto stripped_pan =
      StripSeparatorsAndNormalizeDigits(credit_card.number());
  for (const auto& card : local_credit_cards_) {
    if (stripped_pan == StripSeparatorsAndNormalizeDigits(card->number())) {
      return true;
    }
  }

  const auto masked_info = credit_card.NetworkAndLastFourDigits();
  for (const auto& card : server_credit_cards_) {
    if (masked_info == card->NetworkAndLastFourDigits()) {
      return true;
    }
  }

  return false;
}

bool PaymentsDataManager::IsServerCard(const CreditCard* credit_card) const {
  // Check whether the current card itself is a server card.
  if (credit_card->record_type() != CreditCard::RecordType::kLocalCard) {
    return true;
  }

  // Check whether the current card is already uploaded.
  for (const CreditCard* server_card : GetServerCreditCards()) {
    if (credit_card->MatchingCardDetails(*server_card)) {
      return true;
    }
  }
  return false;
}

void PaymentsDataManager::OnUserAcceptedUpstreamOffer() {
  // If the user is in sync transport mode for Wallet, record an opt-in.
  if (IsPaymentsWalletSyncTransportEnabled()) {
    SetUserOptedInWalletSyncTransport(
        pref_service_, sync_service_->GetAccountInfo().account_id,
        /*opted_in=*/true);
  }
}

void PaymentsDataManager::SetPaymentMethodsMandatoryReauthEnabled(
    bool enabled) {
  prefs::SetPaymentMethodsMandatoryReauthEnabled(pref_service_, enabled);
}

bool PaymentsDataManager::IsPaymentMethodsMandatoryReauthEnabled() {
  return prefs::IsPaymentMethodsMandatoryReauthEnabled(pref_service_);
}

bool PaymentsDataManager::ShouldShowPaymentMethodsMandatoryReauthPromo() {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID) || \
    BUILDFLAG(IS_CHROMEOS)
  // There is no need to show the promo if the feature is already enabled.
  if (prefs::IsPaymentMethodsMandatoryReauthEnabled(pref_service_)) {
#if BUILDFLAG(IS_ANDROID)
    // The mandatory reauth feature is always enabled on automotive, there
    // is/was no opt-in. As such, there is no need to log anything here on
    // automotive.
    if (!base::android::device_info::is_automotive()) {
      LogMandatoryReauthOfferOptInDecision(
          MandatoryReauthOfferOptInDecision::kAlreadyOptedIn);
    }
#else
    LogMandatoryReauthOfferOptInDecision(
        MandatoryReauthOfferOptInDecision::kAlreadyOptedIn);
#endif  // BUILDFLAG(IS_ANDROID)
    return false;
  }

  // If the user has explicitly opted out of this feature previously, then we
  // should not show the opt-in promo.
  if (prefs::IsPaymentMethodsMandatoryReauthSetExplicitly(pref_service_)) {
    LogMandatoryReauthOfferOptInDecision(
        MandatoryReauthOfferOptInDecision::kAlreadyOptedOut);
    return false;
  }

  // We should only show the opt-in promo if we have not reached the maximum
  // number of shows for the promo.
  bool allowed_by_strike_database =
      prefs::IsPaymentMethodsMandatoryReauthPromoShownCounterBelowMaxCap(
          pref_service_);
  if (!allowed_by_strike_database) {
    LogMandatoryReauthOfferOptInDecision(
        MandatoryReauthOfferOptInDecision::kBlockedByStrikeDatabase);
  }
  return allowed_by_strike_database;
#else
  return false;
#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID) ||
        // BUILDFLAG(IS_CHROMEOS)
}

void PaymentsDataManager::
    IncrementPaymentMethodsMandatoryReauthPromoShownCounter() {
  prefs::IncrementPaymentMethodsMandatoryReauthPromoShownCounter(pref_service_);
}

bool PaymentsDataManager::IsPaymentCvcStorageEnabled() const {
  return prefs::IsPaymentCvcStorageEnabled(pref_service_);
}

void PaymentsDataManager::SetPaymentsCvcStorageEnabled(bool enabled) {
  prefs::SetPaymentCvcStorage(pref_service_, enabled);
}

base::span<const VirtualCardUsageData>
PaymentsDataManager::GetVirtualCardUsageData() const {
  if (!IsAutofillWalletImportEnabled() || !IsAutofillPaymentMethodsEnabled()) {
    return {};
  }
  return autofill_virtual_card_usage_data_;
}

std::string PaymentsDataManager::AddAsLocalIban(Iban iban) {
  CHECK_EQ(iban.record_type(), Iban::kUnknown);
  // IBAN shares the same pref with payment methods enablement toggle.
  if (!AreIbansSupported() || !IsAutofillPaymentMethodsEnabled()) {
    return std::string();
  }

  // Sets the `kAutofillHasSeenIban` pref to true indicating that the user has
  // added an IBAN via Chrome payment settings page or accepted the save-IBAN
  // prompt, which indicates that the user is familiar with IBANs as a concept.
  // We set the pref so that even if the user travels to a country where IBAN
  // functionality is not typically used, they will still be able to save new
  // IBANs from the settings page using this pref.
  SetAutofillHasSeenIban();

  if (!GetProfileDatabase()) {
    return std::string();
  }

  // Set the GUID as this IBAN will be saved locally.
  iban.set_identifier(
      Iban::Guid(base::Uuid::GenerateRandomV4().AsLowercaseString()));
  iban.set_record_type(Iban::kLocalIban);
  // Search through `local_ibans_` to ensure no IBAN that already saved has the
  // same value and nickname as `iban`, because we do not want to add two IBANs
  // with the exact same data.
  if (std::ranges::any_of(local_ibans_,
                          [&iban](const std::unique_ptr<Iban>& local_iban) {
                            return iban.value() == local_iban->value() &&
                                   iban.nickname() == local_iban->nickname();
                          })) {
    return std::string();
  }

  // Add the new IBAN to the web database.
  GetProfileDatabase()->AddLocalIban(iban);

  // Refresh our local cache and send notifications to observers.
  Refresh();
  return iban.guid();
}

std::string PaymentsDataManager::UpdateIban(const Iban& iban) {
  if (!AreIbansSupported() || !GetProfileDatabase()) {
    return std::string();
  }

  // Make the update.
  GetProfileDatabase()->UpdateLocalIban(iban);

  // Refresh our local cache and send notifications to observers.
  Refresh();
  return iban.guid();
}

void PaymentsDataManager::AddCreditCard(const CreditCard& credit_card) {
  if (!IsAutofillPaymentMethodsEnabled()) {
    return;
  }

  if (credit_card.IsEmpty(app_locale_)) {
    return;
  }

  if (FindByGUID(local_credit_cards_, credit_card.guid())) {
    return;
  }

  if (!GetProfileDatabase()) {
    return;
  }

  // Don't add a duplicate.
  if (FindByContents(local_credit_cards_, credit_card)) {
    return;
  }

  UMA_HISTOGRAM_BOOLEAN("Autofill.PaymentsDataManager.LocalCardAdded", true);

  // Add the new credit card to the web database.
  GetProfileDatabase()->AddCreditCard(credit_card);

  // Refresh our local cache and send notifications to observers.
  Refresh();
}

void PaymentsDataManager::DeleteLocalCreditCards(
    const std::vector<CreditCard>& cards) {
  DCHECK(database_helper_);
  DCHECK(GetProfileDatabase()) << "Use of local card without local storage.";

  for (const auto& card : cards) {
    GetProfileDatabase()->RemoveCreditCard(card.guid());
  }

  // Refresh the database, so latest state is reflected in all consumers.
  if (!cards.empty()) {
    Refresh();
  }
}

void PaymentsDataManager::DeleteAllLocalCreditCards() {
  DeleteLocalCreditCards(base::ToVector(
      local_credit_cards_,
      [](const std::unique_ptr<CreditCard>& card) { return *card; }));
}

bool PaymentsDataManager::HasAllLocalCreditCards() const {
  return server_credit_cards_.empty();
}

void PaymentsDataManager::UpdateCreditCard(const CreditCard& credit_card) {
  DCHECK_EQ(CreditCard::RecordType::kLocalCard, credit_card.record_type());
  CreditCard* existing_credit_card =
      GetMutableCreditCardByGUID(credit_card.guid());

  if (!existing_credit_card) {
    return;
  }

  // Don't overwrite the origin for a credit card that is already stored.
  if (existing_credit_card->Compare(credit_card) == 0) {
    return;
  }

  if (credit_card.IsEmpty(app_locale_)) {
    RemoveByGUID(credit_card.guid());
    return;
  }

  // Update the cached version.
  *existing_credit_card = credit_card;

  if (!GetProfileDatabase()) {
    return;
  }

  // Make the update.
  GetProfileDatabase()->UpdateCreditCard(credit_card);

  // Refresh our local cache and send notifications to observers.
  Refresh();
}

void PaymentsDataManager::UpdateLocalCvc(const std::string& guid,
                                         const std::u16string& cvc) {
  if (!GetProfileDatabase()) {
    return;
  }

  const CreditCard* existing_credit_card = GetCreditCardByGUID(guid);
  if (!existing_credit_card) {
    return;
  }

  GetProfileDatabase()->UpdateLocalCvc(guid, cvc);
  Refresh();
}

void PaymentsDataManager::UpdateServerCardsMetadata(
    const std::vector<CreditCard>& credit_cards) {
  DCHECK(GetServerDatabase())
      << "Updating server card metadata without server storage.";

  for (const auto& credit_card : credit_cards) {
    DCHECK_NE(CreditCard::RecordType::kLocalCard, credit_card.record_type());
    GetServerDatabase()->UpdateServerCardMetadata(credit_card);
  }

  Refresh();
}

void PaymentsDataManager::AddServerCvc(int64_t instrument_id,
                                       const std::u16string& cvc) {
  // We don't check the validity of the instrument_id.
  // When a user saves a new card along with the CVC, we first save the card and
  // wait for the instrument id passed back from the UploadResponse. Then this
  // function is triggered to save server cvc. At this time, a new card should
  // theoretically be synced down via Chrome Sync but it can be delayed. As a
  // result, this Chrome client does not have the instrument id yet in the card
  // table but it should invoke the AddServerCvc.
  CHECK(!cvc.empty());
  CHECK(GetServerDatabase()) << "Adding Server cvc without server storage.";

  // Add the new server cvc to the web database.
  GetServerDatabase()->AddServerCvc(instrument_id, cvc);

  // Refresh our local cache and send notifications to observers.
  Refresh();
}

void PaymentsDataManager::UpdateServerCvc(int64_t instrument_id,
                                          const std::u16string& cvc) {
  CHECK(GetCreditCardByInstrumentId(instrument_id));
  CHECK(!cvc.empty());
  CHECK(GetServerDatabase()) << "Updating Server cvc without server storage.";

  // Update the new server cvc to the web database.
  GetServerDatabase()->UpdateServerCvc(instrument_id, cvc);

  // Refresh our local cache and send notifications to observers.
  Refresh();
}

void PaymentsDataManager::RemoveServerCvc(int64_t instrument_id) {
  // We don't check the validity of the instrument_id.
  // This is only called in cvc sync bridge's ApplyIncrementalSyncChanges()
  // call. If the card sync finishes before cvc sync, the card is gone before
  // removing cvc.
  CHECK(GetServerDatabase()) << "Removing Server cvc without server storage.";

  // Remove the server cvc in the web database.
  GetServerDatabase()->RemoveServerCvc(instrument_id);

  // Refresh our local cache and send notifications to observers.
  Refresh();
}

void PaymentsDataManager::ClearServerCvcs() {
  CHECK(GetServerDatabase()) << "Removing Server cvc without server storage.";

  // Clear the server cvc in the web database.
  GetServerDatabase()->ClearServerCvcs();

  // Refresh our local cache and send notifications to observers.
  Refresh();
}

void PaymentsDataManager::ClearLocalCvcs() {
  CHECK(GetProfileDatabase()) << "Removing Local cvcs without local storage.";

  // Clear the local CVCs in the web database.
  GetProfileDatabase()->ClearLocalCvcs();

  // Refresh our local cache and send notifications to observers.
  Refresh();
}

#if BUILDFLAG(IS_IOS)
void PaymentsDataManager::CleanupForCrbug445879524() {
  if (!GetProfileDatabase()) {
    return;
  }

  GetProfileDatabase()->CleanupForCrbug445879524();

  // Refresh our local cache and send notifications to observers.
  Refresh();
}
#endif  // BUILDFLAG(IS_IOS)

void PaymentsDataManager::ClearAllServerDataForTesting() {
  // This could theoretically be called before we get the data back from the
  // database on startup, and it could get called when the wallet pref is
  // off (meaning this class won't even query for the server data) so don't
  // check the server_credit_cards_/profiles_ before posting to the DB.

  // TODO(crbug.com/40585321): Move this null check logic to the database
  // helper. The server database can be null for a limited amount of time before
  // the sync service gets initialized. Not clearing it does not matter in that
  // case since it will not have been created yet (nothing to clear).
  if (GetServerDatabase()) {
    GetServerDatabase()->ClearAllServerData();
  }

  // The above call will eventually clear our server data by notifying us
  // that the data changed and then this class will re-fetch. Preemptively
  // clear so that tests can synchronously verify that this data was cleared.
  server_credit_cards_.clear();
  server_ibans_.clear();
  payments_customer_data_.reset();
  server_credit_card_cloud_token_data_.clear();
  autofill_offer_data_.clear();
  masked_bank_accounts_.clear();
  ewallet_accounts_.clear();
  linked_bnpl_issuers_.clear();
  unlinked_bnpl_issuers_.clear();
  ewallet_creation_options_.clear();
}

bool PaymentsDataManager::SaveCardLocallyIfNew(
    const CreditCard& imported_card) {
  CHECK(!imported_card.number().empty());

  for (auto& card : local_credit_cards_) {
    if (card->MatchingCardDetails(imported_card)) {
      return false;
    }
  }

  CreditCard imported_card_copy = imported_card;
  if (!IsPaymentCvcStorageEnabled()) {
    imported_card_copy.clear_cvc();
  }
  AddCreditCard(imported_card_copy);
  return true;
}

void PaymentsDataManager::RemoveByGUID(const std::string& guid) {
  if (!GetProfileDatabase()) {
    return;
  }

  if (FindByGUID(local_credit_cards_, guid)) {
    GetProfileDatabase()->RemoveCreditCard(guid);
    // Refresh our local cache and send notifications to observers.
    Refresh();
  } else if (FindByGUID(local_ibans_, guid)) {
    GetProfileDatabase()->RemoveLocalIban(guid);
    // Refresh our local cache and send notifications to observers.
    Refresh();
  }
}

void PaymentsDataManager::RemoveLocalDataModifiedBetween(base::Time begin,
                                                         base::Time end) {
  if (end.is_null()) {
    end = base::Time::Max();
  }
  for (const CreditCard* card : GetLocalCreditCards()) {
    if (card->usage_history().modification_date() >= begin &&
        card->usage_history().modification_date() < end) {
      RemoveByGUID(card->guid());
    } else if (card->cvc_modification_date() >= begin &&
               card->cvc_modification_date() < end) {
      UpdateLocalCvc(card->guid(), u"");
    }
  }
}

void PaymentsDataManager::RecordUseOfCard(const CreditCard& card) {
  CreditCard* credit_card = GetMutableCreditCardByGUID(card.guid());

  // This early return is necessary because this is called at filling time,
  // where a credit card might be filled even though it is not in the CC
  // storage. An example would be filling a scanned credit card.
  if (!credit_card) {
    return;
  }

  credit_card->RecordAndLogUse();

  if (credit_card->record_type() == CreditCard::RecordType::kLocalCard) {
    // Fail silently if there's no local database, because we need to
    // support this for tests.
    if (GetProfileDatabase()) {
      GetProfileDatabase()->UpdateCreditCard(*credit_card);
    }
  } else {
    DCHECK(GetServerDatabase())
        << "Recording use of server card without server storage.";
    GetServerDatabase()->UpdateServerCardMetadata(*credit_card);
  }

  Refresh();
}

void PaymentsDataManager::RecordUseOfIban(Iban& iban) {
  if (!AreIbansSupported()) {
    return;
  }
  iban.RecordAndLogUse();

  if (iban.record_type() == Iban::RecordType::kServerIban) {
    CHECK(GetServerDatabase())
        << "Recording use of server IBAN metadata without server storage.";
    GetServerDatabase()->UpdateServerIbanMetadata(iban);
  } else {
    if (GetProfileDatabase()) {
      GetProfileDatabase()->UpdateLocalIban(iban);
    }
  }

  Refresh();
}

scoped_refptr<AutofillWebDataService>
PaymentsDataManager::GetProfileDatabase() {
  return database_helper_->GetProfileDatabase();
}
scoped_refptr<AutofillWebDataService> PaymentsDataManager::GetServerDatabase() {
  return database_helper_->GetServerDatabase();
}
bool PaymentsDataManager::IsUsingAccountStorageForServerDataForTest() {
  return database_helper_->IsUsingAccountStorageForServerData();
}

void PaymentsDataManager::CancelPendingServerQueries() {
  CancelPendingServerQuery(&pending_server_creditcards_query_);
  CancelPendingServerQuery(&pending_customer_data_query_);
  CancelPendingServerQuery(&pending_server_creditcard_cloud_token_data_query_);
  if (AreIbansSupported()) {
    CancelPendingServerQuery(&pending_server_ibans_query_);
  }
  CancelPendingServerQuery(&pending_virtual_card_usage_data_query_);
  CancelPendingServerQuery(&pending_credit_card_benefit_query_);
  if (AreBankAccountsSupported()) {
    CancelPendingServerQuery(&pending_masked_bank_accounts_query_);
  }
  if (ArePaymentInstrumentsSupported()) {
    CancelPendingServerQuery(&pending_payment_instruments_query_);
  }
  CancelPendingServerQuery(&pending_payment_instrument_creation_options_query_);
}

bool PaymentsDataManager::ShouldSuggestServerPaymentMethods() const {
  if (!IsAutofillWalletImportEnabled()) {
    return false;
  }

  if (is_syncing_for_test_) {
    return true;
  }

  CHECK(sync_service_);

  // Server payment methods should be suggested if the sync service is active.
  return sync_service_->GetActiveDataTypes().Has(syncer::AUTOFILL_WALLET_DATA);
}

void PaymentsDataManager::AddCallbackAfterRefreshCompleted(
    base::OnceClosure callback) {
  if (!HasPendingPaymentQueries()) {
    std::move(callback).Run();
    return;
  }

  refresh_complete_callbacks_.push_back(std::move(callback));
}

base::WeakPtr<PaymentsDataManager> PaymentsDataManager::GetWeakPtr() {
  return weak_ptr_factory_.GetWeakPtr();
}

void PaymentsDataManager::LoadCreditCards() {
  if (!database_helper_->GetProfileDatabase()) {
    NOTREACHED();
  }

  CancelPendingLocalQuery(&pending_creditcards_query_);
  CancelPendingServerQuery(&pending_server_creditcards_query_);

  pending_creditcards_query_ =
      database_helper_->GetProfileDatabase()->GetCreditCards(
          base::BindOnce(&PaymentsDataManager::OnWebDataServiceRequestDone,
                         weak_ptr_factory_.GetWeakPtr()));
  if (database_helper_->GetServerDatabase()) {
    pending_server_creditcards_query_ =
        database_helper_->GetServerDatabase()->GetServerCreditCards(
            base::BindOnce(&PaymentsDataManager::OnWebDataServiceRequestDone,
                           weak_ptr_factory_.GetWeakPtr()));
  }
}

void PaymentsDataManager::LoadCreditCardCloudTokenData() {
  if (!database_helper_->GetServerDatabase()) {
    return;
  }

  CancelPendingServerQuery(&pending_server_creditcard_cloud_token_data_query_);

  pending_server_creditcard_cloud_token_data_query_ =
      database_helper_->GetServerDatabase()->GetCreditCardCloudTokenData(
          base::BindOnce(&PaymentsDataManager::OnWebDataServiceRequestDone,
                         weak_ptr_factory_.GetWeakPtr()));
}

void PaymentsDataManager::LoadIbans() {
  CHECK(AreIbansSupported());
  if (!database_helper_->GetProfileDatabase()) {
    NOTREACHED();
  }
  CancelPendingLocalQuery(&pending_local_ibans_query_);
  CancelPendingServerQuery(&pending_server_ibans_query_);

  pending_local_ibans_query_ =
      database_helper_->GetProfileDatabase()->GetLocalIbans(
          base::BindOnce(&PaymentsDataManager::OnWebDataServiceRequestDone,
                         weak_ptr_factory_.GetWeakPtr()));
  if (database_helper_->GetServerDatabase()) {
    pending_server_ibans_query_ =
        database_helper_->GetServerDatabase()->GetServerIbans(
            base::BindOnce(&PaymentsDataManager::OnWebDataServiceRequestDone,
                           weak_ptr_factory_.GetWeakPtr()));
  }
}

void PaymentsDataManager::LoadMaskedBankAccounts() {
  if (!database_helper_->GetServerDatabase()) {
    return;
  }

  CancelPendingServerQuery(&pending_masked_bank_accounts_query_);

  pending_masked_bank_accounts_query_ =
      database_helper_->GetServerDatabase()->GetMaskedBankAccounts(
          base::BindOnce(&PaymentsDataManager::OnWebDataServiceRequestDone,
                         weak_ptr_factory_.GetWeakPtr()));
}

void PaymentsDataManager::LoadPaymentInstruments() {
  if (!database_helper_->GetServerDatabase()) {
    return;
  }

  CancelPendingServerQuery(&pending_payment_instruments_query_);

  pending_payment_instruments_query_ =
      database_helper_->GetServerDatabase()->GetPaymentInstruments(
          base::BindOnce(&PaymentsDataManager::OnWebDataServiceRequestDone,
                         weak_ptr_factory_.GetWeakPtr()));
}

void PaymentsDataManager::LoadAutofillOffers() {
  // Offers are Wallet direct offers, which are synced through the
  // `AUTOFILL_VALUABLE` data type. Its `ValuableSyncBridge` is attached to the
  // profile (local) database in both full sync and transport mode, so the
  // offers are read from there. Reading them from the server database would
  // miss them entirely for users who didn't enable the sync feature, since in
  // that case the server database is the ephemeral account storage.
  if (!database_helper_->GetProfileDatabase()) {
    return;
  }

  CancelPendingLocalQuery(&pending_offer_data_query_);

  pending_offer_data_query_ =
      database_helper_->GetProfileDatabase()->GetAutofillOffers(
          base::BindOnce(&PaymentsDataManager::OnWebDataServiceRequestDone,
                         weak_ptr_factory_.GetWeakPtr()));
}

void PaymentsDataManager::LoadVirtualCardUsageData() {
  if (!database_helper_->GetServerDatabase()) {
    return;
  }

  CancelPendingServerQuery(&pending_virtual_card_usage_data_query_);

  pending_virtual_card_usage_data_query_ =
      database_helper_->GetServerDatabase()->GetVirtualCardUsageData(
          base::BindOnce(&PaymentsDataManager::OnWebDataServiceRequestDone,
                         weak_ptr_factory_.GetWeakPtr()));
}

void PaymentsDataManager::LoadCreditCardBenefits() {
  if (!database_helper_->GetServerDatabase()) {
    return;
  }

  CancelPendingServerQuery(&pending_credit_card_benefit_query_);

  pending_credit_card_benefit_query_ =
      database_helper_->GetServerDatabase()->GetCreditCardBenefits(
          base::BindOnce(&PaymentsDataManager::OnWebDataServiceRequestDone,
                         weak_ptr_factory_.GetWeakPtr()));
}

void PaymentsDataManager::LoadPaymentInstrumentCreationOptions() {
  if (!database_helper_->GetServerDatabase()) {
    return;
  }

  CancelPendingServerQuery(&pending_payment_instrument_creation_options_query_);

  pending_payment_instrument_creation_options_query_ =
      database_helper_->GetServerDatabase()
          ->GetPaymentInstrumentCreationOptions(
              base::BindOnce(&PaymentsDataManager::OnWebDataServiceRequestDone,
                             weak_ptr_factory_.GetWeakPtr()));
}

void PaymentsDataManager::CancelPendingLocalQuery(
    WebDataServiceBase::Handle* handle) {
  if (*handle) {
    if (!database_helper_->GetProfileDatabase()) {
      NOTREACHED();
    }
    database_helper_->GetProfileDatabase()->CancelRequest(*handle);
  }
  *handle = 0;
}

void PaymentsDataManager::CancelPendingServerQuery(
    WebDataServiceBase::Handle* handle) {
  if (*handle) {
    if (!database_helper_->GetServerDatabase()) {
      NOTREACHED();
    }
    database_helper_->GetServerDatabase()->CancelRequest(*handle);
  }
  *handle = 0;
}

void PaymentsDataManager::LoadPaymentsCustomerData() {
  if (!database_helper_->GetServerDatabase()) {
    return;
  }

  CancelPendingServerQuery(&pending_customer_data_query_);

  pending_customer_data_query_ =
      database_helper_->GetServerDatabase()->GetPaymentsCustomerData(
          base::BindOnce(&PaymentsDataManager::OnWebDataServiceRequestDone,
                         weak_ptr_factory_.GetWeakPtr()));
}

void PaymentsDataManager::LogStoredPaymentsDataMetrics() const {
  AutofillMetrics::LogStoredCreditCardMetrics(
      local_credit_cards_, server_credit_cards_,
      GetServerCardWithArtImageCount(), kDisusedDataModelTimeDelta);
  if (AreIbansSupported()) {
    autofill_metrics::LogStoredIbanMetrics(local_ibans_, server_ibans_,
                                           kDisusedDataModelTimeDelta);
  }
  autofill_metrics::LogStoredVirtualCardUsageCount(
      autofill_virtual_card_usage_data_.size());
  LogBnplIssuersSyncedCountAtStartup(GetBnplIssuers().size());
  if (base::FeatureList::IsEnabled(
          features::kAutofillEnableWalletDirectOffers)) {
    autofill_metrics::LogStoredPromoCodeMetrics(GetAutofillOffers());
  }
}

void PaymentsDataManager::LogServerCardLinkClicked() const {
  AutofillMetrics::LogServerCardLinkClicked(GetPaymentsSigninStateForMetrics());
}

void PaymentsDataManager::LogServerIbanLinkClicked() const {
  autofill_metrics::LogServerIbanLinkClicked(
      GetPaymentsSigninStateForMetrics());
}

const std::string& PaymentsDataManager::GetCountryCodeForExperimentGroup()
    const {
  // Set to |variations_country_code_| if it exists.
  if (experiment_country_code_.empty()) {
    experiment_country_code_ = variations_country_code_.value();
  }

  // Failing that, guess based on system timezone.
  if (experiment_country_code_.empty()) {
    experiment_country_code_ = base::CountryCodeForCurrentTimezone();
  }

  // Failing that, guess based on locale. This returns "US" if there is no good
  // guess.
  if (experiment_country_code_.empty()) {
    experiment_country_code_ =
        AutofillCountry::CountryCodeForLocale(app_locale_);
  }

  return experiment_country_code_;
}

void PaymentsDataManager::SetSyncServiceForTest(
    syncer::SyncService* sync_service) {
  sync_service_ = sync_service;
  sync_observer_.Reset();
  if (sync_service_) {
    sync_observer_.Observe(sync_service_);
  }
  OnStateChanged(sync_service_);
}

void PaymentsDataManager::AddMaskedBankAccountForTest(
    const BankAccount& bank_account) {
  masked_bank_accounts_.push_back(bank_account);
}

void PaymentsDataManager::AddEwalletForTest(const Ewallet& ewallet) {
  ewallet_accounts_.push_back(ewallet);
}

void PaymentsDataManager::AddEwalletCreationOptionForTest(Ewallet ewallet) {
  ewallet_creation_options_.push_back(std::move(ewallet));
}

void PaymentsDataManager::AddServerCreditCardForTest(
    std::unique_ptr<CreditCard> credit_card) {
  server_credit_cards_.push_back(std::move(credit_card));
}

void PaymentsDataManager::AddCreditCardBenefitForTest(
    CreditCardBenefit benefit) {
  credit_card_benefits_.push_back(std::move(benefit));
}

bool PaymentsDataManager::IsFacilitatedPaymentsPixUserPrefEnabled() const {
  return prefs::IsFacilitatedPaymentsPixEnabled(pref_service_);
}

void PaymentsDataManager::SetFacilitatedPaymentsPixAccountLinkingUserPref(
    bool enabled) {
  prefs::SetFacilitatedPaymentsPixAccountLinking(pref_service_, enabled);
}

bool PaymentsDataManager::
    IsFacilitatedPaymentsPixAccountLinkingUserPrefEnabled() const {
  return prefs::IsFacilitatedPaymentsPixAccountLinkingEnabled(pref_service_);
}

bool PaymentsDataManager::IsFacilitatedPaymentsEwalletUserPrefEnabled() const {
  return prefs::IsFacilitatedPaymentsEwalletEnabled(pref_service_);
}

void PaymentsDataManager::SetFacilitatedPaymentsEwalletAccountLinkingUserPref(
    bool enabled) {
  prefs::SetFacilitatedPaymentsEwalletAccountLinking(pref_service_, enabled);
}

bool PaymentsDataManager::
    IsFacilitatedPaymentsEwalletAccountLinkingUserPrefEnabled() const {
  return prefs::IsFacilitatedPaymentsEwalletAccountLinkingEnabled(
      pref_service_);
}

bool PaymentsDataManager::IsFacilitatedPaymentsA2AUserPrefEnabled() const {
  return prefs::IsFacilitatedPaymentsA2AEnabled(pref_service_);
}

void PaymentsDataManager::SetFacilitatedPaymentsA2ATriggeredOnce(bool enabled) {
  prefs::SetFacilitatedPaymentsA2ATriggeredOnce(pref_service_, enabled);
}

bool PaymentsDataManager::HasPendingPaymentQueries() const {
  return pending_creditcards_query_ != 0 ||
         pending_server_creditcards_query_ != 0 ||
         pending_server_creditcard_cloud_token_data_query_ != 0 ||
         pending_customer_data_query_ != 0 || pending_offer_data_query_ != 0 ||
         pending_virtual_card_usage_data_query_ != 0 ||
         pending_credit_card_benefit_query_ != 0 ||
         (AreIbansSupported() && (pending_local_ibans_query_ != 0 ||
                                  pending_server_ibans_query_ != 0)) ||
         (AreBankAccountsSupported() &&
          pending_masked_bank_accounts_query_ != 0) ||
         (ArePaymentInstrumentsSupported() &&
          pending_payment_instruments_query_ != 0) ||
         pending_payment_instrument_creation_options_query_ != 0;
}

bool PaymentsDataManager::AreIbansSupported() const {
#if BUILDFLAG(IS_IOS)
  return false;
#else
  return true;
#endif  // BUILDFLAG(IS_IOS)
}

bool PaymentsDataManager::AreBankAccountsSupported() const {
#if BUILDFLAG(IS_ANDROID)
  return true;
#else
  return false;
#endif  // BUILDFLAG(IS_ANDROID)
}

bool PaymentsDataManager::AreEwalletAccountsSupported() const {
#if BUILDFLAG(IS_ANDROID)
  return base::FeatureList::IsEnabled(features::kAutofillSyncEwalletAccounts);
#else
  return false;
#endif  // BUILDFLAG(IS_ANDROID)
}

bool PaymentsDataManager::AreEwalletCreationOptionsSupported() const {
#if BUILDFLAG(IS_ANDROID)
  return base::FeatureList::IsEnabled(
      ::payments::facilitated::kEnableEwalletNewAccountLinking);
#else
  return false;
#endif  // BUILDFLAG(IS_ANDROID)
}

bool PaymentsDataManager::AreBnplIssuersSupported() const {
  if (!base::FeatureList::IsEnabled(
          features::kAutofillEnableBuyNowPayLaterSyncing)) {
    return false;
  }

  if (base::FeatureList::IsEnabled(
          features::kAutofillEnableBnplAffirmInternationalization) ||
      base::FeatureList::IsEnabled(
          features::kAutofillEnableBnplKlarnaInternationalization)) {
    return true;
  }

  return app_locale_ == base::i18n::GetKnownLanguageTag("en-US") &&
         (GetCountryCodeForExperimentGroup() == "US" ||
          base::FeatureList::IsEnabled(
              features::kAutofillDisableBnplCountryCheckForTesting));
}

bool PaymentsDataManager::ArePaymentInstrumentsSupported() const {
  // Currently only eWallet accounts and linked BNPL issuers are using generic
  // payment instrument proto for read from table.
  return AreEwalletAccountsSupported() || AreBnplIssuersSupported();
}

bool PaymentsDataManager::ArePaymentInstrumentCreationOptionsSupported() const {
  // Currently only BNPL issuers and eWallet creation options are using the
  // payment instrument creation option proto for read from table.
  return AreBnplIssuersSupported() || AreEwalletCreationOptionsSupported();
}

void PaymentsDataManager::OnAutofillPaymentsCardBenefitsPrefChange() {
  prefs::IsPaymentCardBenefitsEnabled(pref_service_)
      ? LoadCreditCardBenefits()
      : ClearAllCreditCardBenefits();
}

void PaymentsDataManager::ClearAllCreditCardBenefits() {
  credit_card_benefits_.clear();
}

void PaymentsDataManager::OnBnplEnabledPrefChange() {
  // On pref change to `false`, clearing BNPL issuers is implicitly handled by
  // `GetBnplIssuers()`, since it returns an empty vector when
  // `IsAutofillBnplPrefEnabled()` is `false`. We still need to load payment
  // instruments to notify the settings page to update the payments list.
  if (ArePaymentInstrumentsSupported()) {
    LoadPaymentInstruments();
  }
  if (ArePaymentInstrumentCreationOptionsSupported()) {
    LoadPaymentInstrumentCreationOptions();
  }

  LogBnplPrefToggled(IsAutofillBnplPrefEnabled());
}

void PaymentsDataManager::ProcessCardArtUrlChanges() {
  if (!image_fetcher_) {
    return;
  }
  std::vector<GURL> updated_urls;
  for (auto& card : server_credit_cards_) {
    if (!card->card_art_url().is_valid()) {
      continue;
    }
    updated_urls.emplace_back(card->card_art_url());
  }
  if (!updated_urls.empty()) {
    image_fetcher_->FetchCreditCardArtImagesForURLs(
        base::flat_set<GURL>(std::move(updated_urls)).extract(),
        {AutofillImageFetcherBase::ImageSize::kSmall,
         AutofillImageFetcherBase::ImageSize::kLarge});
  }
}

void PaymentsDataManager::OnServerCreditCardsRefreshed() {
  ProcessCardArtUrlChanges();
}

size_t PaymentsDataManager::GetServerCardWithArtImageCount() const {
  return std::ranges::count_if(
      server_credit_cards_.begin(), server_credit_cards_.end(),
      [](const auto& card) { return card->card_art_url().is_valid(); });
}

std::string PaymentsDataManager::SaveImportedCreditCard(
    const CreditCard& imported_card) {
  // Potentially merge the card with an existing card.
  for (std::unique_ptr<CreditCard>& card : local_credit_cards_) {
    if (card->UpdateFromImportedCard(imported_card, app_locale_)) {
      GetProfileDatabase()->UpdateCreditCard(*card);
      Refresh();
      return card->guid();
    }
  }

  // If the card was not merged, insert it as a new card.
  AddCreditCard(imported_card);
  return imported_card.guid();
}

void PaymentsDataManager::OnMaskedBankAccountsRefreshed() {
  std::vector<GURL> updated_urls;
  for (const BankAccount& bank_account : masked_bank_accounts_) {
    const GURL& display_icon_url =
        bank_account.payment_instrument().display_icon_url();
    if (!display_icon_url.is_valid()) {
      continue;
    }
    updated_urls.emplace_back(display_icon_url);
  }
  if (!updated_urls.empty() && image_fetcher_) {
    image_fetcher_->FetchPixAccountImagesForURLs(
        base::flat_set<GURL>(std::move(updated_urls)).extract());
  }
}

void PaymentsDataManager::OnPaymentInstrumentsRefreshed(
    const std::vector<sync_pb::PaymentInstrument>& payment_instruments) {
  if (!image_fetcher_) {
    return;
  }
  std::vector<GURL> updated_urls;
  for (const sync_pb::PaymentInstrument& payment_instrument :
       payment_instruments) {
    // This check ensures only the display_icon_url of an eWallet account will
    // be cached. Expand to other kinds of payment instruments when needed.
    if (!payment_instrument.has_ewallet_details()) {
      continue;
    }
    const GURL display_icon_url(payment_instrument.display_icon_url());
    if (!display_icon_url.is_valid()) {
      continue;
    }
    updated_urls.emplace_back(display_icon_url);
  }
  if (!updated_urls.empty()) {
    image_fetcher_->FetchCreditCardArtImagesForURLs(
        base::flat_set<GURL>(std::move(updated_urls)).extract(),
        base::span_from_ref(AutofillImageFetcherBase::ImageSize::kLarge));
  }
}

void PaymentsDataManager::CacheIfLinkedBnplPaymentInstrument(
    sync_pb::PaymentInstrument& payment_instrument) {
  if (!payment_instrument.has_bnpl_issuer_details()) {
    return;
  }

  sync_pb::BnplIssuerDetails bnpl_issuer_details =
      payment_instrument.bnpl_issuer_details();

  // If `payment_instrument` has an unsupported issuer ID, do not cache it.
  if (!payments::BnplManager::IsBnplIssuerSupported(
          bnpl_issuer_details.issuer_id())) {
    return;
  }

  // `IsBnplIssuerSupported` is already called to filter out any unknown
  // issuer IDs that might be returned by the payment server. This ensures that
  // only issuer IDs with a corresponding BnplIssuer::IssuerId enum value are
  // processed, thus guaranteeing that `ConvertToBnplIssuerIdEnum` will not
  // encounter an unknown value and hit the `NOTREACHED()`.
  BnplIssuer::IssuerId issuer_id =
      ConvertToBnplIssuerIdEnum(bnpl_issuer_details.issuer_id());

  // Ensures the server does not return any duplicate issuers. Should never
  // happen, but servers should never be trusted and responses must be handled
  // gracefully.
  if (std::ranges::contains(linked_bnpl_issuers_, issuer_id,
                            &BnplIssuer::issuer_id)) {
    return;
  }

  // Ensures the current app locale setting is supported by this BNPL issuer.
  if (!BnplIssuer::IsAppLocaleSupportedByBnplIssuer(app_locale_, issuer_id)) {
    return;
  }

  std::vector<BnplIssuer::EligiblePriceRange> eligible_price_ranges;
  eligible_price_ranges.reserve(
      bnpl_issuer_details.eligible_price_range_size());
  for (const auto& eligible_price_range :
       bnpl_issuer_details.eligible_price_range()) {
    eligible_price_ranges.emplace_back(
        eligible_price_range.currency(),
        eligible_price_range.min_price_in_micros(),
        eligible_price_range.max_price_in_micros());
  }

  // A linked BNPL issuer is only valid if there is at least one eligible price
  // range specifies 'USD' as the currency.
  if (!HasEligibleCurrencyPriceRangeForBnplIssuer(eligible_price_ranges,
                                                  "USD")) {
    return;
  }

  DenseSet<PaymentInstrument::ActionRequired> action_required =
      DenseSet<PaymentInstrument::ActionRequired>();

  // Sets values for `BnplIssuer::action_required` when the list is not empty
  // and flag 'kAutofillEnableBuyNowPayLaterForExternallyLinked` is enabled.
  // Note: `action_required_size()` is checked first so that the experiment
  // groups only contain users having nonempty`action_required` info.
  if (payment_instrument.action_required_size() > 0) {
    // Issuers with `action_required` are not supported when flag
    // `kAutofillEnableBuyNowPayLaterForExternallyLinked` is disabled. Skip
    // adding the current issuer.
    if (!base::FeatureList::IsEnabled(
            features::kAutofillEnableBuyNowPayLaterForExternallyLinked)) {
      return;
    }
    for (int action_required_sync : payment_instrument.action_required()) {
      switch (action_required_sync) {
        case sync_pb::PaymentInstrument_ActionRequired_ACTION_REQUIRED_UNKNOWN:
          action_required.insert(PaymentInstrument::ActionRequired::kUnknown);
          break;
        case sync_pb::PaymentInstrument_ActionRequired_ACCEPT_TOS:
          action_required.insert(PaymentInstrument::ActionRequired::kAcceptTos);
          break;
      }
    }
  }

  linked_bnpl_issuers_.emplace_back(payment_instrument.instrument_id(),
                                    issuer_id, std::move(eligible_price_ranges),
                                    std::move(action_required));
}

void PaymentsDataManager::CacheIfEwalletPaymentInstrument(
    sync_pb::PaymentInstrument& payment_instrument) {
  if (!payment_instrument.has_ewallet_details()) {
    return;
  }
  std::vector<std::u16string> supported_payment_link_uris;
  for (const std::string& uri :
       payment_instrument.ewallet_details().supported_payment_link_uris()) {
    supported_payment_link_uris.push_back(base::UTF8ToUTF16(uri));
  }
  ewallet_accounts_.emplace_back(
      payment_instrument.instrument_id(),
      base::UTF8ToUTF16(payment_instrument.nickname()),
      GURL(payment_instrument.display_icon_url()),
      base::UTF8ToUTF16(payment_instrument.ewallet_details().ewallet_name()),
      base::UTF8ToUTF16(
          payment_instrument.ewallet_details().account_display_name()),
      supported_payment_link_uris,
      payment_instrument.device_details().is_fido_enrolled());
}

void PaymentsDataManager::OnPaymentInstrumentCreationOptionsRefreshed(
    const std::vector<sync_pb::PaymentInstrumentCreationOption>&
        payment_instrument_creation_options) {
  // Clear all payment instrument creation options.
  unlinked_bnpl_issuers_.clear();
  ewallet_creation_options_.clear();

  for (const sync_pb::PaymentInstrumentCreationOption&
           payment_instrument_creation_option :
       payment_instrument_creation_options) {
    if (AreBnplIssuersSupported()) {
      CacheIfBnplPaymentInstrumentCreationOption(
          payment_instrument_creation_option);
    }
    if (AreEwalletCreationOptionsSupported()) {
      CacheIfEwalletCreationOption(payment_instrument_creation_option);
    }
  }
}

void PaymentsDataManager::CacheIfBnplPaymentInstrumentCreationOption(
    const sync_pb::PaymentInstrumentCreationOption&
        payment_instrument_creation_option) {
  if (!payment_instrument_creation_option.has_buy_now_pay_later_option()) {
    return;
  }

  const sync_pb::BnplCreationOption& bnpl_issuer =
      payment_instrument_creation_option.buy_now_pay_later_option();

  // If `payment_instrument_creation_option` has an unsupported issuer ID, do
  // not cache it.
  if (!payments::BnplManager::IsBnplIssuerSupported(bnpl_issuer.issuer_id())) {
    return;
  }

  // `IsBnplIssuerSupported` is already called to filter out any unknown
  // issuer IDs that might be returned by the payment server. This ensures that
  // only issuer IDs with a corresponding BnplIssuer::IssuerId enum value are
  // processed, thus guaranteeing that `ConvertToBnplIssuerIdEnum` will not
  // encounter an unknown value and hit the `NOTREACHED()`.
  BnplIssuer::IssuerId issuer_id =
      ConvertToBnplIssuerIdEnum(bnpl_issuer.issuer_id());

  // Ensures the server does not return any duplicate issuers. Should never
  // happen, but servers should never be trusted and responses must be handled
  // gracefully.
  if (std::ranges::contains(unlinked_bnpl_issuers_, issuer_id,
                            &BnplIssuer::issuer_id)) {
    return;
  }

  // Ensures the current app locale setting is supported by this BNPL issuer.
  if (!BnplIssuer::IsAppLocaleSupportedByBnplIssuer(app_locale_, issuer_id)) {
    return;
  }

  std::vector<BnplIssuer::EligiblePriceRange> eligible_price_ranges;
  eligible_price_ranges.reserve(bnpl_issuer.eligible_price_range_size());
  for (const sync_pb::EligiblePriceRange& eligible_price_range :
       bnpl_issuer.eligible_price_range()) {
    eligible_price_ranges.emplace_back(
        eligible_price_range.currency(),
        eligible_price_range.min_price_in_micros(),
        eligible_price_range.max_price_in_micros());
  }

  // An unlinked BNPL issuer is only valid if there is at least one eligible
  // price range specifies 'USD' as the currency.
  if (!HasEligibleCurrencyPriceRangeForBnplIssuer(eligible_price_ranges,
                                                  "USD")) {
    return;
  }

  unlinked_bnpl_issuers_.emplace_back(std::nullopt, issuer_id,
                                      std::move(eligible_price_ranges));
}

// If `payment_instrument_creation_option` contains eWallet options, constructs
// and caches an Ewallet object representing the unlinked creation option.
// Fields specific to linked accounts (e.g., instrument ID, nickname) are
// initialized with placeholder values.
void PaymentsDataManager::CacheIfEwalletCreationOption(
    const sync_pb::PaymentInstrumentCreationOption&
        payment_instrument_creation_option) {
  if (!payment_instrument_creation_option.has_ewallet_creation_option()) {
    return;
  }

  const sync_pb::EwalletCreationOption& ewallet_creation_option =
      payment_instrument_creation_option.ewallet_creation_option();

  std::u16string ewallet_issuer_id =
      base::UTF8ToUTF16(ewallet_creation_option.issuer_id());
  if (std::ranges::contains(ewallet_creation_options_, ewallet_issuer_id,
                            &Ewallet::ewallet_name)) {
    return;
  }

  std::u16string ewallet_issuer_display_name =
      base::UTF8ToUTF16(ewallet_creation_option.issuer_display_name());

  std::vector<std::u16string> supported_payment_link_uris = base::ToVector(
      ewallet_creation_option.supported_payment_link_uris(),
      [](const std::string& uri) { return base::UTF8ToUTF16(uri); });

  ewallet_creation_options_.emplace_back(
      0,                            // instrument_id = 0
      u"",                          // nickname
      GURL(),                       // display_icon_url
      ewallet_issuer_id,            // ewallet_name
      ewallet_issuer_display_name,  // account_display_name
      supported_payment_link_uris,
      false  // is_fido_enrolled
  );
}

bool PaymentsDataManager::HasEligibleCurrencyPriceRangeForBnplIssuer(
    const std::vector<BnplIssuer::EligiblePriceRange>& eligible_price_ranges,
    const std::string& currency_code) const {
  return std::any_of(
      eligible_price_ranges.begin(), eligible_price_ranges.end(),
      [&currency_code](
          const BnplIssuer::EligiblePriceRange& eligible_price_range) {
        return eligible_price_range.currency == currency_code;
      });
}

}  // namespace autofill
