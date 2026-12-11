// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/media/router/media_router_feature.h"

#include <memory>
#include <optional>

#include "base/command_line.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_profile.h"
#include "components/media_router/common/pref_names.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/testing_pref_service.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/test/browser_task_environment.h"
#include "net/base/ip_address.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace media_router {

TEST(MediaRouterFeatureTest, GetCastAllowAllIPsPref) {
  auto pref_service = std::make_unique<TestingPrefServiceSimple>();
  pref_service->registry()->RegisterBooleanPref(
      prefs::kMediaRouterCastAllowAllIPs, false);
  EXPECT_FALSE(GetCastAllowAllIPsPref(pref_service.get()));

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kCastAllowAllIPsFeature);
  EXPECT_TRUE(GetCastAllowAllIPsPref(pref_service.get()));

  pref_service->SetManagedPref(prefs::kMediaRouterCastAllowAllIPs,
                               std::make_unique<base::Value>(true));
  EXPECT_TRUE(GetCastAllowAllIPsPref(pref_service.get()));

  pref_service->SetManagedPref(prefs::kMediaRouterCastAllowAllIPs,
                               std::make_unique<base::Value>(false));
  EXPECT_FALSE(GetCastAllowAllIPsPref(pref_service.get()));
}

namespace {

bool IsCastDeviceIPLiteralAllowed(const char* literal, bool allow_all_ips) {
  std::optional<net::IPAddress> address =
      net::IPAddress::FromIPLiteral(literal);
  CHECK(address);
  return IsCastDeviceIPAddressAllowed(*address, allow_all_ips);
}

}  // namespace

TEST(MediaRouterFeatureTest, IsCastDeviceIPAddressAllowed) {
  // Private network addresses are always allowed.
  for (const char* literal :
       {"192.168.1.10", "10.0.0.1", "172.16.0.5", "169.254.1.1", "fe80::1",
        "fd00::1", "::ffff:192.168.1.10"}) {
    SCOPED_TRACE(literal);
    EXPECT_TRUE(IsCastDeviceIPLiteralAllowed(literal, false));
    EXPECT_TRUE(IsCastDeviceIPLiteralAllowed(literal, true));
  }

  // Publicly routable addresses are allowed only by the policy.
  for (const char* literal : {"8.8.8.8", "2001:db8::1", "::ffff:8.8.8.8"}) {
    SCOPED_TRACE(literal);
    EXPECT_FALSE(IsCastDeviceIPLiteralAllowed(literal, false));
    EXPECT_TRUE(IsCastDeviceIPLiteralAllowed(literal, true));
  }

  // Loopback and unspecified addresses are not allowed, even by the policy.
  for (const char* literal :
       {"127.0.0.1", "127.1.2.3", "::1", "::ffff:127.0.0.1", "0.0.0.0",
        "0.1.2.3", "::", "::ffff:0.0.0.0", "::ffff:0.1.2.3"}) {
    SCOPED_TRACE(literal);
    EXPECT_FALSE(IsCastDeviceIPLiteralAllowed(literal, false));
    EXPECT_FALSE(IsCastDeviceIPLiteralAllowed(literal, true));
  }

  EXPECT_FALSE(IsCastDeviceIPAddressAllowed(net::IPAddress(), true));
}

TEST(MediaRouterFeatureTest, IsCastDeviceIPAddressAllowedWithLoopbackSwitch) {
  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->AppendSwitch(
      kCastAllowLoopbackDevices);

  // Loopback and unspecified addresses are allowed by the switch alone.
  for (const char* literal :
       {"127.0.0.1", "127.1.2.3", "::1", "::ffff:127.0.0.1", "0.0.0.0",
        "0.1.2.3", "::", "::ffff:0.0.0.0"}) {
    SCOPED_TRACE(literal);
    EXPECT_TRUE(IsCastDeviceIPLiteralAllowed(literal, false));
    EXPECT_TRUE(IsCastDeviceIPLiteralAllowed(literal, true));
  }

  // The switch does not allow publicly routable addresses.
  EXPECT_FALSE(IsCastDeviceIPLiteralAllowed("8.8.8.8", false));
  EXPECT_TRUE(IsCastDeviceIPLiteralAllowed("192.168.1.10", false));
  EXPECT_FALSE(IsCastDeviceIPAddressAllowed(net::IPAddress(), true));
}

TEST(MediaRouterFeatureTest, GetReceiverIdHashToken) {
  auto pref_service = std::make_unique<TestingPrefServiceSimple>();
  pref_service->registry()->RegisterStringPref(
      prefs::kMediaRouterReceiverIdHashToken, "");

  std::string token = GetReceiverIdHashToken(pref_service.get());
  EXPECT_FALSE(token.empty());

  // Token stays the same on subsequent invocation.
  EXPECT_EQ(token, GetReceiverIdHashToken(pref_service.get()));
}

TEST(MediaRouterFeatureTest, GetCastMirroringPlayoutDelayCommandLine) {
  base::test::ScopedFeatureList feature_list;
  // Test that an invalid switch is not returned.
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
  command_line->AppendSwitchASCII(switches::kCastMirroringTargetPlayoutDelay,
                                  "foo");
  EXPECT_FALSE(GetCastMirroringPlayoutDelay().has_value());

  base::TimeDelta expected_delay = base::Milliseconds(150);

  // Test that valid values are passed.
  command_line->AppendSwitchASCII(switches::kCastMirroringTargetPlayoutDelay,
                                  "150");
  EXPECT_EQ(GetCastMirroringPlayoutDelay().value(), expected_delay);
}

class MediaRouterEnabledTest : public ::testing::Test {
 public:
  MediaRouterEnabledTest() = default;
  MediaRouterEnabledTest(const MediaRouterEnabledTest&) = delete;
  ~MediaRouterEnabledTest() override = default;
  MediaRouterEnabledTest& operator=(const MediaRouterEnabledTest&) = delete;
  void SetUp() override { ClearMediaRouterStoredPrefsForTesting(); }
  void TearDown() override { ClearMediaRouterStoredPrefsForTesting(); }

 protected:
  content::BrowserTaskEnvironment test_environment;
  TestingProfile enabled_profile;
  TestingProfile disabled_profile;
};

TEST_F(MediaRouterEnabledTest, TestEnabledByPolicy) {
  enabled_profile.GetTestingPrefService()->SetManagedPref(
      ::prefs::kEnableMediaRouter, std::make_unique<base::Value>(true));
  EXPECT_TRUE(MediaRouterEnabled(&enabled_profile));

  TestingProfile* incognito_profile =
      TestingProfile::Builder().BuildIncognito(&enabled_profile);
  EXPECT_TRUE(MediaRouterEnabled(incognito_profile));

  enabled_profile.GetTestingPrefService()->SetManagedPref(
      ::prefs::kEnableMediaRouter, std::make_unique<base::Value>(false));
  // Runtime changes are not supported.
  EXPECT_TRUE(MediaRouterEnabled(&enabled_profile));
  // Should remain enabled for incognito too.
  EXPECT_TRUE(MediaRouterEnabled(incognito_profile));
}

TEST_F(MediaRouterEnabledTest, TestDisabledByPolicy) {
  disabled_profile.GetTestingPrefService()->SetManagedPref(
      ::prefs::kEnableMediaRouter, std::make_unique<base::Value>(false));
  EXPECT_FALSE(MediaRouterEnabled(&disabled_profile));

  TestingProfile* incognito_profile =
      TestingProfile::Builder().BuildIncognito(&disabled_profile);
  EXPECT_FALSE(MediaRouterEnabled(incognito_profile));

  disabled_profile.GetTestingPrefService()->SetManagedPref(
      ::prefs::kEnableMediaRouter, std::make_unique<base::Value>(true));
  // Runtime changes are not supported.
  EXPECT_FALSE(MediaRouterEnabled(&disabled_profile));
  // Should remain disabled for incognito too.
  EXPECT_FALSE(MediaRouterEnabled(incognito_profile));
}

}  // namespace media_router
