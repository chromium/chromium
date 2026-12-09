// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <optional>

#include "components/regional_capabilities/regional_capabilities_service_client_base.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/regional_capabilities/regional_capabilities_service_client_android.h"
#endif

#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "chrome/browser/regional_capabilities/regional_capabilities_test_environment.h"
#include "components/country_codes/country_codes.h"
#include "components/variations/pref_names.h"
#include "components/variations/service/test_variations_service.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace regional_capabilities {
namespace {

using ::country_codes::CountryId;

class RegionalCapabilitiesServiceClientTest : public testing::Test {
 protected:
  ~RegionalCapabilitiesServiceClientTest() override = default;

  base::test::TaskEnvironment task_environment_;

  // Wrapped in `std::optional` so tests can destroy the test environment (and
  // its `VariationsService`) while the client is still alive. A local instance
  // cannot be created in individual tests because `MetricsStateManager` allows
  // at most one live instance at a time.
  std::optional<RegionalCapabilitiesTestEnvironment> rcaps_env_{std::in_place};
};

#if BUILDFLAG(IS_ANDROID)
// `RegionalCapabilitiesServiceClientBase` has outstanding Android-specific
// virtual functions that are not implemented; they are available in the
// `RegionalCapabilitiesServiceClientAndroid` class. Allows testing common
// functionality for Android specific and general clients.
using RegionalCapabilitiesServiceClient =
    RegionalCapabilitiesServiceClientAndroid;
#else
using RegionalCapabilitiesServiceClient = RegionalCapabilitiesServiceClientBase;
#endif

TEST_F(RegionalCapabilitiesServiceClientTest, GetVariationsLatestCountryId) {
  RegionalCapabilitiesServiceClient client(&rcaps_env_->variations_service());
  EXPECT_EQ(client.GetVariationsLatestCountryId(), CountryId());

  // Set up `VariationsService::GetLatestCountry()` after client construction
  // to verify the value is queried dynamically and not cached.
  rcaps_env_->pref_service().SetString(variations::prefs::kVariationsCountry,
                                       "fr");
  EXPECT_EQ(client.GetVariationsLatestCountryId(), CountryId("FR"));

  rcaps_env_->pref_service().SetString(variations::prefs::kVariationsCountry,
                                       "de");
  EXPECT_EQ(client.GetVariationsLatestCountryId(), CountryId("DE"));
}

TEST_F(RegionalCapabilitiesServiceClientTest,
       GetVariationsLatestCountryIdWithoutVariationsService) {
  RegionalCapabilitiesServiceClient client(/*variations_service=*/nullptr);

  EXPECT_EQ(client.GetVariationsLatestCountryId(), CountryId());
}

TEST_F(RegionalCapabilitiesServiceClientTest,
       GetVariationsLatestCountryIdAfterVariationsServiceDestroyed) {
  rcaps_env_->pref_service().SetString(variations::prefs::kVariationsCountry,
                                       "fr");

  RegionalCapabilitiesServiceClient client(&rcaps_env_->variations_service());
  EXPECT_EQ(client.GetVariationsLatestCountryId(), CountryId("FR"));

  rcaps_env_.reset();
  EXPECT_EQ(client.GetVariationsLatestCountryId(), CountryId());
}

TEST_F(RegionalCapabilitiesServiceClientTest, GetFallbackCountryId) {
  RegionalCapabilitiesServiceClient client(&rcaps_env_->variations_service());

  EXPECT_EQ(client.GetFallbackCountryId(),
            country_codes::GetCurrentCountryID());
}

TEST_F(RegionalCapabilitiesServiceClientTest,
       GetFallbackCountryIdWithoutVariationsService) {
  RegionalCapabilitiesServiceClient client(/*variations_service=*/nullptr);

  EXPECT_EQ(client.GetFallbackCountryId(),
            country_codes::GetCurrentCountryID());
}

TEST_F(RegionalCapabilitiesServiceClientTest, FetchCountryId) {
  RegionalCapabilitiesServiceClient client(&rcaps_env_->variations_service());

  base::test::TestFuture<CountryId> future;
  client.FetchCountryId(future.GetCallback());
  EXPECT_EQ(future.Get(), country_codes::GetCurrentCountryID());
}

TEST_F(RegionalCapabilitiesServiceClientTest,
       FetchCountryIdWithoutVariationsService) {
  RegionalCapabilitiesServiceClient client(/*variations_service=*/nullptr);

  base::test::TestFuture<CountryId> future;
  client.FetchCountryId(future.GetCallback());
  EXPECT_EQ(future.Get(), country_codes::GetCurrentCountryID());
}
}  // namespace
}  // namespace regional_capabilities
