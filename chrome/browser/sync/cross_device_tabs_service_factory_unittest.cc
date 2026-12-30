// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/sync/cross_device_tabs_service_factory.h"

#include <memory>

#include "base/functional/bind.h"
#include "base/scoped_observation.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/sync/sync_service_factory.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/sync/test/test_sync_service.h"
#include "components/sync_sessions/cross_device_tabs_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using ::sync_sessions::CrossDeviceTabsService;
using ::syncer::TestSyncService;
using ::testing::StrictMock;
using ::testing::Test;

class MockCrossDeviceTabsObserver : public CrossDeviceTabsService::Observer {
 public:
  MOCK_METHOD(void, OnCrossDeviceTabsChanged, (), (override));
  MOCK_METHOD(void, OnCrossDeviceTabsServiceShutdown, (), (override));
};

std::unique_ptr<TestingProfile> BuildProfileWithTestSyncService(
    bool local_sync_enabled = false) {
  TestingProfile::Builder builder;
  builder.AddTestingFactory(
      SyncServiceFactory::GetInstance(),
      base::BindRepeating(
          [](bool local_sync_enabled,
             content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            auto sync_service = std::make_unique<TestSyncService>();
            sync_service->SetLocalSyncEnabled(local_sync_enabled);
            return sync_service;
          },
          local_sync_enabled));
  return builder.Build();
}

class CrossDeviceTabsServiceFactoryTest : public Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
};

// Verifies that `CrossDeviceTabsServiceFactory::GetForProfile()` builds a
// service for regular profiles and returns `nullptr` for off-the-record
// profiles, and that tearing down a profile with an active observer notifies
// shutdown cleanly.
TEST_F(CrossDeviceTabsServiceFactoryTest,
       BuildsForRegularProfileAndReturnsNullForOffTheRecord) {
  std::unique_ptr<TestingProfile> profile = BuildProfileWithTestSyncService();
  CrossDeviceTabsService* service =
      CrossDeviceTabsServiceFactory::GetForProfile(profile.get());
  ASSERT_NE(service, nullptr);

  // Hold an active observer across profile destruction to verify `DependsOn()`
  // ordering and `OnCrossDeviceTabsServiceShutdown()` cleanup.
  StrictMock<MockCrossDeviceTabsObserver> observer;
  base::ScopedObservation<CrossDeviceTabsService,
                          CrossDeviceTabsService::Observer>
      observation(&observer);
  observation.Observe(service);

  Profile* otr_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_EQ(CrossDeviceTabsServiceFactory::GetForProfile(otr_profile), nullptr);

  EXPECT_CALL(observer, OnCrossDeviceTabsServiceShutdown()).WillOnce([&] {
    observation.Reset();
  });
  profile.reset();
}

// Verifies that `CrossDeviceTabsServiceFactory::GetForProfile()` returns
// `nullptr` for Guest profiles.
TEST_F(CrossDeviceTabsServiceFactoryTest, ReturnsNullForGuestProfile) {
  TestingProfile::Builder guest_builder;
  guest_builder.SetGuestSession();
  guest_builder.AddTestingFactory(
      CrossDeviceTabsServiceFactory::GetInstance(),
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            ADD_FAILURE() << "Guest profiles should not build a service.";
            return nullptr;
          }));
  std::unique_ptr<TestingProfile> guest_profile = guest_builder.Build();

  EXPECT_EQ(CrossDeviceTabsServiceFactory::GetForProfile(guest_profile.get()),
            nullptr);
}

// Verifies that `CrossDeviceTabsServiceFactory::GetForProfile()` returns
// `nullptr` when `SyncServiceFactory::GetForProfile()` is null (for example,
// under `--disable-sync` or in a `TestingProfile` without a `SyncService`).
TEST_F(CrossDeviceTabsServiceFactoryTest, ReturnsNullWhenSyncServiceIsNull) {
  std::unique_ptr<TestingProfile> profile = TestingProfile::Builder().Build();
  ASSERT_EQ(SyncServiceFactory::GetForProfile(profile.get()), nullptr);

  EXPECT_EQ(CrossDeviceTabsServiceFactory::GetForProfile(profile.get()),
            nullptr);
}

// Verifies that `CrossDeviceTabsServiceFactory::GetForProfile()` returns
// `nullptr` when local sync is enabled on `SyncService`.
TEST_F(CrossDeviceTabsServiceFactoryTest, ReturnsNullWhenLocalSyncIsEnabled) {
  std::unique_ptr<TestingProfile> profile =
      BuildProfileWithTestSyncService(/*local_sync_enabled=*/true);

  EXPECT_EQ(CrossDeviceTabsServiceFactory::GetForProfile(profile.get()),
            nullptr);
}

}  // namespace
