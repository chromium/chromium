// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_REGIONAL_CAPABILITIES_REGIONAL_CAPABILITIES_SERVICE_CLIENT_BASE_H_
#define COMPONENTS_REGIONAL_CAPABILITIES_REGIONAL_CAPABILITIES_SERVICE_CLIENT_BASE_H_

#include "components/country_codes/country_codes.h"
#include "components/regional_capabilities/regional_capabilities_service.h"

namespace variations {
class VariationsService;
}

namespace regional_capabilities {

// Base implementation of `RegionalCapabilitiesService::Client` shared across
// `//chrome` and `//ios`.
class RegionalCapabilitiesServiceClientBase
    : public RegionalCapabilitiesService::Client {
 public:
  explicit RegionalCapabilitiesServiceClientBase(
      variations::VariationsService* variations_service);

  ~RegionalCapabilitiesServiceClientBase() override;

  // RegionalCapabilitiesService::Client:
  country_codes::CountryId GetVariationsLatestCountryId() override;
  country_codes::CountryId GetFallbackCountryId() override;
  void FetchCountryId(CountryIdCallback country_id_fetched_callback) override;

 private:
  const country_codes::CountryId variations_latest_country_id_;
};

}  // namespace regional_capabilities

#endif  // COMPONENTS_REGIONAL_CAPABILITIES_REGIONAL_CAPABILITIES_SERVICE_CLIENT_BASE_H_
