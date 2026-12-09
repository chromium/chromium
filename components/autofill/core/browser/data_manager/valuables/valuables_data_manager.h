// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_DATA_MANAGER_VALUABLES_VALUABLES_DATA_MANAGER_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_DATA_MANAGER_VALUABLES_VALUABLES_DATA_MANAGER_H_

#include <memory>
#include <optional>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/observer_list_types.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "components/autofill/core/browser/data_model/valuables/loyalty_card.h"
#include "components/autofill/core/browser/data_model/valuables/valuable_types.h"
#include "components/autofill/core/browser/ui/autofill_image_fetcher_base.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service.h"
#include "components/autofill/core/browser/webdata/autofill_webdata_service_observer.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/sync/base/data_type.h"
#include "components/webdata/common/web_data_results.h"
#include "components/webdata/common/web_data_service_base.h"
#include "ui/gfx/image/image.h"
#include "url/gurl.h"

namespace autofill {

// Loads non-payments data types coming from the Google Wallet like loyalty
// cards.
//
// A shared instance of this service is created for regular and off-the-record
// profiles. Future modifications to this service must make sure that no data is
// persisted for the off-the-record profile.
class ValuablesDataManager : public KeyedService,
                             public AutofillWebDataServiceObserverOnUISequence {
 public:
  class Observer : public base::CheckedObserver {
   public:
    // Triggered after all pending read operations have finished, and when a
    // pref or policy that affects which loyalty cards are returned changes.
    virtual void OnValuablesDataChanged() = 0;
  };

  ValuablesDataManager(scoped_refptr<AutofillWebDataService> webdata_service,
                       PrefService* pref_service,
                       AutofillImageFetcherBase* image_fetcher);
  ValuablesDataManager(const ValuablesDataManager&) = delete;
  ValuablesDataManager& operator=(const ValuablesDataManager&) = delete;
  ~ValuablesDataManager() override;

  void AddObserver(Observer* obs) { observers_.AddObserver(obs); }
  void RemoveObserver(Observer* obs) { observers_.RemoveObserver(obs); }

  // Returns the cached loyalty cards from the database.
  //
  // The cache is populated asynchronously after the construction of this
  // `ValuablesDataManager`. Returns an empty vector until the population is
  // finished.
  //
  // The returned vector may be invalidated asynchronously.
  std::vector<LoyaltyCard> GetLoyaltyCards() const;

  // Like `GetLoyaltyCards()`, but also returns the loyalty cards if
  // `IsAutofillLoyaltyCardsAndOffersEnabled()` is false. Use this only to show
  // the user's loyalty cards in settings, never to fill or suggest them.
  std::vector<LoyaltyCard> GetLoyaltyCardsForSettings() const;

  // Returns the cached loyalty cards to suggest on the page at `url`, sorted by
  // merchant name. Returns no cards if loyalty cards are blocked by policy for
  // `url`.
  std::vector<LoyaltyCard> GetLoyaltyCardsToSuggestForUrl(
      const GURL& url) const;

  // Returns the loyalty card with the specified `id`, or `nullopt` if there is
  // no such loyaty card.
  std::optional<LoyaltyCard> GetLoyaltyCardById(const ValuableId& id) const;

  // Records the date a loyalty card was used and also increments the number of
  // times it was used.
  void RecordLoyaltyCardUsed(const ValuableId& id, base::Time use_date);

  // Returns if there are any pending queries to the web database.
  bool HasPendingQueries() const;

  // Returns the cached image for the `image_url` if it was synced locally to
  // the client. The image is extracted from the local cache in
  // `AutofillImageFetcher`. If the card art image is not present in the cache,
  // this function will return a nullptr.
  const gfx::Image* GetCachedValuableImageForUrl(const GURL& image_url) const;

  // Returns whether loyalty cards are enabled, i.e. whether the offers and
  // loyalty cards category (or the payments category, if
  // `kAutofillEnableOffersAndLoyaltyCardsSettings` is disabled) is not blocked
  // by user settings or enterprise policy.
  virtual bool IsAutofillLoyaltyCardsAndOffersEnabled() const;

  // AutofillWebDataServiceObserverOnUISequence:
  void OnAutofillChangedBySync(syncer::DataType data_type) override;

  base::WeakPtr<const ValuablesDataManager> GetWeakPtr() const {
    return weak_ptr_factory_.GetWeakPtr();
  }

 protected:
  // The image fetcher to fetch customized images for Autofill data.
  raw_ptr<AutofillImageFetcherBase> image_fetcher_ = nullptr;

 private:
  friend class ValuablesDataManagerTestApi;

  base::optional_ref<LoyaltyCard> GetMutableLoyaltyCardById(
      const ValuableId& id);

  // Handler method called when `pending_query_` finishes.
  void OnDataRetrieved(WebDataServiceBase::Handle handle,
                       std::unique_ptr<WDTypedResult> result);

  // Starts a query to retrieve all loyalty cards.
  void LoadLoyaltyCards();

  // Handler method called with newly received loyalty cards.
  void OnLoyaltyCardsLoaded(const std::vector<LoyaltyCard>& loyalty_cards);

  // Fetches missing loyalty card icons.
  void ProcessLoyaltyCardIconUrlChanges();

  // Notify all observers that a change has occurred.
  void NotifyObservers();

  const scoped_refptr<AutofillWebDataService> webdata_service_;

  base::ScopedObservation<AutofillWebDataService,
                          AutofillWebDataServiceObserverOnUISequence>
      webdata_service_observer_{this};

  // The ongoing `LoadLoyaltyCards()` query.
  WebDataServiceBase::Handle pending_query_{};

  base::ObserverList<Observer> observers_;

  // The result of the last successful `LoadLoyaltyCards()` query.
  std::vector<LoyaltyCard> loyalty_cards_;

  // The PrefService that this instance uses to read preferences.
  // Must outlive this instance.
  raw_ptr<PrefService> pref_service_ = nullptr;

  // Observes the prefs that `IsAutofillLoyaltyCardsAndOffersEnabled()` depends
  // on.
  PrefChangeRegistrar pref_registrar_;

  base::WeakPtrFactory<ValuablesDataManager> weak_ptr_factory_{this};
};

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_DATA_MANAGER_VALUABLES_VALUABLES_DATA_MANAGER_H_
