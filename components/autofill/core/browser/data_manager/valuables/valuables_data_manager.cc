// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/data_manager/valuables/valuables_data_manager.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/metrics/histogram_macros.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "components/autofill/core/browser/data_model/valuables/loyalty_card.h"
#include "components/autofill/core/browser/data_model/valuables/valuable_types.h"
#include "components/autofill/core/browser/permissions/autofill_policy_service.h"
#include "components/autofill/core/browser/ui/autofill_image_fetcher_base.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service.h"
#include "components/autofill/core/common/autofill_prefs.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/sync/base/data_type.h"
#include "components/webdata/common/web_data_results.h"
#include "components/webdata/common/web_data_service_base.h"
#include "url/gurl.h"

namespace autofill {

ValuablesDataManager::ValuablesDataManager(
    scoped_refptr<AutofillWebDataService> webdata_service,
    PrefService* pref_service,
    AutofillImageFetcherBase* image_fetcher)
    : image_fetcher_(image_fetcher),
      webdata_service_(std::move(webdata_service)),
      pref_service_(pref_service) {
  if (pref_service_) {
    // `IsAutofillLoyaltyCardsAndOffersEnabled()` depends on these prefs, so
    // observers must be notified when they change.
    pref_registrar_.Init(pref_service_);
    pref_registrar_.AddMultiple(
        {prefs::kAutofillOffersAndLoyaltyCardsEnabled,
         prefs::kAutofillCreditCardEnabled, prefs::kAutofillTypesBlocked},
        base::BindRepeating(&ValuablesDataManager::NotifyObservers,
                            base::Unretained(this)));
  }
  if (!webdata_service_) {
    // In some tests, there are no dbs.
    return;
  }
  webdata_service_observer_.Observe(webdata_service_.get());
  LoadLoyaltyCards();
}

ValuablesDataManager::~ValuablesDataManager() = default;

std::vector<LoyaltyCard> ValuablesDataManager::GetLoyaltyCards() const {
  if (!IsAutofillLoyaltyCardsAndOffersEnabled()) {
    return {};
  }
  return loyalty_cards_;
}

std::vector<LoyaltyCard> ValuablesDataManager::GetLoyaltyCardsForSettings()
    const {
  return loyalty_cards_;
}

std::vector<LoyaltyCard> ValuablesDataManager::GetLoyaltyCardsToSuggestForUrl(
    const GURL& url) const {
  std::vector<LoyaltyCard> loyalty_cards = GetLoyaltyCards();
  // `GetLoyaltyCards()` only checks global policy rules, so check
  // site-specific ones for `url` here.
  if (pref_service_ &&
      AutofillPolicyService::IsAutofillTypeBlockedByPolicyFromPref(
          *pref_service_, url,
          AutofillPolicyService::
              GetOffersAndLoyaltyCardsPolicyDataCategory())) {
    return {};
  }
  // Compare function used when sorting loyalty cards by merchant name.
  const auto CompareByMerchantName = [](const LoyaltyCard& a,
                                        const LoyaltyCard& b) {
    if (a.merchant_name() != b.merchant_name()) {
      return a.merchant_name() < b.merchant_name();
    }
    return a.loyalty_card_number() < b.loyalty_card_number();
  };
  std::ranges::sort(loyalty_cards, CompareByMerchantName);
  return loyalty_cards;
}

std::optional<LoyaltyCard> ValuablesDataManager::GetLoyaltyCardById(
    const ValuableId& id) const {
  if (!IsAutofillLoyaltyCardsAndOffersEnabled()) {
    return std::nullopt;
  }
  auto it = std::ranges::find(loyalty_cards_, id, &LoyaltyCard::id);
  if (it != loyalty_cards_.end()) {
    return *it;
  }
  return std::nullopt;
}

void ValuablesDataManager::RecordLoyaltyCardUsed(const ValuableId& id,
                                                 base::Time use_date) {
  base::optional_ref<LoyaltyCard> loyalty_card = GetMutableLoyaltyCardById(id);
  if (!loyalty_card) {
    return;
  }
  loyalty_card->RecordLoyaltyCardUsed(use_date);
  if (webdata_service_) {
    webdata_service_->UpdateValuableMetadata(loyalty_card->metadata());
  }
}

const gfx::Image* ValuablesDataManager::GetCachedValuableImageForUrl(
    const GURL& image_url) const {
  if (!image_url.is_valid()) {
    return nullptr;
  }
  if (!image_fetcher_) {
    return nullptr;
  }
  return image_fetcher_->GetCachedImageForUrl(
      image_url, AutofillImageFetcherBase::ImageType::kValuableImage);
}

bool ValuablesDataManager::IsAutofillLoyaltyCardsAndOffersEnabled() const {
  if (!pref_service_) {
    return false;
  }
  return !AutofillPolicyService::IsAutofillTypeBlockedByPolicyFromPref(
      *pref_service_, GURL(),
      AutofillPolicyService::GetOffersAndLoyaltyCardsPolicyDataCategory());
}

base::optional_ref<LoyaltyCard> ValuablesDataManager::GetMutableLoyaltyCardById(
    const ValuableId& id) {
  if (!IsAutofillLoyaltyCardsAndOffersEnabled()) {
    return std::nullopt;
  }
  auto it = std::ranges::find(loyalty_cards_, id, &LoyaltyCard::id);
  if (it != loyalty_cards_.end()) {
    return *it;
  }
  return std::nullopt;
}

void ValuablesDataManager::OnDataRetrieved(
    WebDataServiceBase::Handle handle,
    std::unique_ptr<WDTypedResult> result) {
  CHECK_EQ(handle, pending_query_);
  pending_query_ = {};
  if (result) {
    CHECK_EQ(result->GetType(), AUTOFILL_LOYALTY_CARD_RESULT);
    OnLoyaltyCardsLoaded(
        static_cast<WDResult<std::vector<LoyaltyCard>>*>(result.get())
            ->GetValue());
  }
}

void ValuablesDataManager::LoadLoyaltyCards() {
  if (!webdata_service_) {
    return;
  }
  if (pending_query_) {
    webdata_service_->CancelRequest(pending_query_);
  }
  pending_query_ = webdata_service_->GetLoyaltyCards(base::BindOnce(
      &ValuablesDataManager::OnDataRetrieved, weak_ptr_factory_.GetWeakPtr()));
}

void ValuablesDataManager::OnLoyaltyCardsLoaded(
    const std::vector<LoyaltyCard>& loyalty_cards) {
  loyalty_cards_ = loyalty_cards;
  // Loyalty cards are coming from sync. A non-empty list of loyalty cards
  // implies that the user is syncing payment methods, which is a prerequisite
  // for caching loyalty card icons.
  ProcessLoyaltyCardIconUrlChanges();
  NotifyObservers();

  // Log the overall counts.
  UMA_HISTOGRAM_COUNTS_1000("Autofill.LoyaltyCard.StoredCardsCount",
                            loyalty_cards_.size());
}

void ValuablesDataManager::ProcessLoyaltyCardIconUrlChanges() {
  if (!image_fetcher_) {
    return;
  }
  std::vector<GURL> updated_urls;
  for (const auto& loyalty_card : loyalty_cards_) {
    if (!loyalty_card.program_logo().is_valid()) {
      continue;
    }
    updated_urls.emplace_back(loyalty_card.program_logo());
  }
  image_fetcher_->FetchValuableImagesForURLs(updated_urls);
}

bool ValuablesDataManager::HasPendingQueries() const {
  return pending_query_ != 0;
}

void ValuablesDataManager::OnAutofillChangedBySync(syncer::DataType data_type) {
  if (data_type == syncer::DataType::AUTOFILL_VALUABLE ||
      data_type == syncer::DataType::AUTOFILL_VALUABLE_METADATA) {
    LoadLoyaltyCards();
  }
}

void ValuablesDataManager::NotifyObservers() {
  for (Observer& observer : observers_) {
    observer.OnValuablesDataChanged();
  }
}

}  // namespace autofill
