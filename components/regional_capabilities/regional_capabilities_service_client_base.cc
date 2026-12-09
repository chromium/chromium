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
    : variations_service_(variations_service) {
  if (variations_service_) {
    variations_service_observation_.Observe(variations_service_);
  }
}

RegionalCapabilitiesServiceClientBase::
    ~RegionalCapabilitiesServiceClientBase() = default;

CountryId
RegionalCapabilitiesServiceClientBase::GetVariationsLatestCountryId() {
  return variations_service_
             ? CountryId(
                   base::ToUpperASCII(variations_service_->GetLatestCountry()))
             : CountryId();
}

CountryId RegionalCapabilitiesServiceClientBase::GetFallbackCountryId() {
  return country_codes::GetCurrentCountryID();
}

void RegionalCapabilitiesServiceClientBase::FetchCountryId(
    CountryIdCallback country_id_fetched_callback) {
  std::move(country_id_fetched_callback)
      .Run(country_codes::GetCurrentCountryID());
}

void RegionalCapabilitiesServiceClientBase::OnVariationsServiceDestroyed() {
  variations_service_observation_.Reset();
  variations_service_ = nullptr;
}

}  // namespace regional_capabilities
