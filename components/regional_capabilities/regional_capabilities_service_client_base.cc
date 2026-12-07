// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/regional_capabilities/regional_capabilities_service_client_base.h"

#include <utility>

#include "base/functional/callback.h"
#include "base/strings/string_util.h"
#include "components/country_codes/country_codes.h"
#include "components/variations/service/variations_service.h"

namespace regional_capabilities {

using ::country_codes::CountryId;

RegionalCapabilitiesServiceClientBase::RegionalCapabilitiesServiceClientBase(
    variations::VariationsService* variations_service)
    : variations_latest_country_id_(
          variations_service ? CountryId(base::ToUpperASCII(
                                   variations_service->GetLatestCountry()))
                             : CountryId()) {}

RegionalCapabilitiesServiceClientBase::
    ~RegionalCapabilitiesServiceClientBase() = default;

CountryId
RegionalCapabilitiesServiceClientBase::GetVariationsLatestCountryId() {
  return variations_latest_country_id_;
}

CountryId RegionalCapabilitiesServiceClientBase::GetFallbackCountryId() {
  return country_codes::GetCurrentCountryID();
}

void RegionalCapabilitiesServiceClientBase::FetchCountryId(
    CountryIdCallback country_id_fetched_callback) {
  std::move(country_id_fetched_callback)
      .Run(country_codes::GetCurrentCountryID());
}

}  // namespace regional_capabilities
