// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_REGIONAL_CAPABILITIES_REGIONAL_CAPABILITIES_SERVICE_CLIENT_BASE_H_
#define COMPONENTS_REGIONAL_CAPABILITIES_REGIONAL_CAPABILITIES_SERVICE_CLIENT_BASE_H_

#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "components/country_codes/country_codes.h"
#include "components/regional_capabilities/regional_capabilities_service.h"
#include "components/variations/service/variations_service.h"

namespace regional_capabilities {

// Base implementation of `RegionalCapabilitiesService::Client` shared across
// `//chrome` and `//ios`.
class RegionalCapabilitiesServiceClientBase
    : public RegionalCapabilitiesService::Client,
      public variations::VariationsService::Observer {
 public:
  // `variations_service` may be `nullptr`. If non-null, it is retained and
  // observed, and cleared automatically if `VariationsService` is destroyed
  // before `this`.
  explicit RegionalCapabilitiesServiceClientBase(
      variations::VariationsService* variations_service);

  ~RegionalCapabilitiesServiceClientBase() override;

  // RegionalCapabilitiesService::Client:
  country_codes::CountryId GetVariationsLatestCountryId() override;
  country_codes::CountryId GetFallbackCountryId() override;
  void FetchCountryId(CountryIdCallback country_id_fetched_callback) override;

 private:
  // variations::VariationsService::Observer:
  void OnVariationsServiceDestroyed() override;

  raw_ptr<variations::VariationsService> variations_service_;
  base::ScopedObservation<variations::VariationsService,
                          variations::VariationsService::Observer>
      variations_service_observation_{this};
};

}  // namespace regional_capabilities

#endif  // COMPONENTS_REGIONAL_CAPABILITIES_REGIONAL_CAPABILITIES_SERVICE_CLIENT_BASE_H_
