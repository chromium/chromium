// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/metrics/install_date_provider.h"

#include <cstdint>

#include "components/metrics/metrics_pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/system_profile.pb.h"

namespace metrics {
namespace {

class InstallDateProviderTest : public testing::Test {
 public:
  InstallDateProviderTest() {
    prefs_.registry()->RegisterInt64Pref(prefs::kInstallDate, 0);
  }

  InstallDateProviderTest(const InstallDateProviderTest&) = delete;
  InstallDateProviderTest& operator=(const InstallDateProviderTest&) = delete;

 protected:
  TestingPrefServiceSimple prefs_;
};

TEST_F(InstallDateProviderTest, RoundsDownToHour) {
  InstallDateProvider provider(&prefs_,
                               InstallDateProvider::Granularity::kHour);

  {
    prefs_.SetInt64(prefs::kInstallDate, 123456);
    SystemProfileProto system_profile;
    provider.ProvideSystemProfileMetrics(&system_profile);
    EXPECT_TRUE(system_profile.has_install_date());
    EXPECT_EQ(122400, system_profile.install_date());
  }

  {
    prefs_.SetInt64(prefs::kInstallDate, 7200);
    SystemProfileProto system_profile;
    provider.ProvideSystemProfileMetrics(&system_profile);
    EXPECT_TRUE(system_profile.has_install_date());
    EXPECT_EQ(7200, system_profile.install_date());
  }

  {
    prefs_.SetInt64(prefs::kInstallDate, 0);
    SystemProfileProto system_profile;
    provider.ProvideSystemProfileMetrics(&system_profile);
    EXPECT_TRUE(system_profile.has_install_date());
    EXPECT_EQ(0, system_profile.install_date());
  }
}

TEST_F(InstallDateProviderTest, RoundsDownToUtcDay) {
  InstallDateProvider provider(&prefs_, InstallDateProvider::Granularity::kDay);

  {
    prefs_.SetInt64(prefs::kInstallDate, 123456);
    SystemProfileProto system_profile;
    provider.ProvideSystemProfileMetrics(&system_profile);
    EXPECT_TRUE(system_profile.has_install_date());
    EXPECT_EQ(86400, system_profile.install_date());
  }

  {
    // One second before the next UTC day boundary.
    prefs_.SetInt64(prefs::kInstallDate, 172799);
    SystemProfileProto system_profile;
    provider.ProvideSystemProfileMetrics(&system_profile);
    EXPECT_TRUE(system_profile.has_install_date());
    EXPECT_EQ(86400, system_profile.install_date());
  }

  {
    // Exact UTC day boundary.
    prefs_.SetInt64(prefs::kInstallDate, 172800);
    SystemProfileProto system_profile;
    provider.ProvideSystemProfileMetrics(&system_profile);
    EXPECT_TRUE(system_profile.has_install_date());
    EXPECT_EQ(172800, system_profile.install_date());
  }

  {
    prefs_.SetInt64(prefs::kInstallDate, 0);
    SystemProfileProto system_profile;
    provider.ProvideSystemProfileMetrics(&system_profile);
    EXPECT_TRUE(system_profile.has_install_date());
    EXPECT_EQ(0, system_profile.install_date());
  }
}

TEST_F(InstallDateProviderTest, OmitsNegativeTimestamp) {
  for (auto granularity : {InstallDateProvider::Granularity::kHour,
                           InstallDateProvider::Granularity::kDay}) {
    InstallDateProvider provider(&prefs_, granularity);
    for (int64_t negative_timestamp : {-1, -3600, -86400}) {
      prefs_.SetInt64(prefs::kInstallDate, negative_timestamp);
      SystemProfileProto system_profile;
      provider.ProvideSystemProfileMetrics(&system_profile);
      EXPECT_FALSE(system_profile.has_install_date());
    }
  }
}

}  // namespace
}  // namespace metrics
