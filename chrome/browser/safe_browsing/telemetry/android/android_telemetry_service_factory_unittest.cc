// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/safe_browsing/telemetry/android/android_telemetry_service_factory.h"

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/safe_browsing/telemetry/android/android_telemetry_service.h"
#include "chrome/browser/safe_browsing/test_safe_browsing_service.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace safe_browsing {

class AndroidTelemetryServiceFactoryTest : public testing::Test {
 protected:
  AndroidTelemetryServiceFactoryTest() = default;
  ~AndroidTelemetryServiceFactoryTest() override = default;

  void SetUp() override {
    profile_manager_ = std::make_unique<TestingProfileManager>(
        TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(profile_manager_->SetUp());
    ASSERT_TRUE(g_browser_process->profile_manager());

    sb_service_ =
        base::MakeRefCounted<safe_browsing::TestSafeBrowsingService>();
    TestingBrowserProcess::GetGlobal()->SetSafeBrowsingService(
        sb_service_.get());
    g_browser_process->safe_browsing_service()->Initialize();
  }

  void TearDown() override {
    if (TestingBrowserProcess::GetGlobal()->safe_browsing_service()) {
      TestingBrowserProcess::GetGlobal()->safe_browsing_service()->ShutDown();
      TestingBrowserProcess::GetGlobal()->SetSafeBrowsingService(nullptr);
    }
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfileManager> profile_manager_;

 private:
  scoped_refptr<safe_browsing::SafeBrowsingService> sb_service_;
};

TEST_F(AndroidTelemetryServiceFactoryTest, EnabledForRegularProfile) {
  TestingProfile* profile =
      profile_manager_->CreateTestingProfile("testing_profile");
  AndroidTelemetryService* service =
      AndroidTelemetryServiceFactory::GetForProfile(profile);
  ASSERT_NE(nullptr, service);
  EXPECT_EQ(profile, service->profile());
}

TEST_F(AndroidTelemetryServiceFactoryTest,
       MultipleRegularProfilesHaveDistinctServices) {
  TestingProfile* profile1 = profile_manager_->CreateTestingProfile("profile1");
  TestingProfile* profile2 = profile_manager_->CreateTestingProfile("profile2");
  AndroidTelemetryService* service1 =
      AndroidTelemetryServiceFactory::GetForProfile(profile1);
  AndroidTelemetryService* service2 =
      AndroidTelemetryServiceFactory::GetForProfile(profile2);
  ASSERT_NE(nullptr, service1);
  ASSERT_NE(nullptr, service2);
  EXPECT_NE(service1, service2);
  EXPECT_EQ(profile1, service1->profile());
  EXPECT_EQ(profile2, service2->profile());
}

TEST_F(AndroidTelemetryServiceFactoryTest, DisabledForIncognitoMode) {
  TestingProfile* profile = TestingProfile::Builder().BuildIncognito(
      profile_manager_->CreateTestingProfile("testing_profile"));
  EXPECT_EQ(nullptr, AndroidTelemetryServiceFactory::GetForProfile(profile));
}

TEST_F(AndroidTelemetryServiceFactoryTest, DisabledForGuestMode) {
  TestingProfile* guest_profile = profile_manager_->CreateGuestProfile();
  EXPECT_EQ(nullptr,
            AndroidTelemetryServiceFactory::GetForProfile(guest_profile));
  Profile* guest_otr_profile =
      guest_profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  EXPECT_EQ(nullptr,
            AndroidTelemetryServiceFactory::GetForProfile(guest_otr_profile));
}

TEST_F(AndroidTelemetryServiceFactoryTest, DisabledWithoutSafeBrowsingService) {
  TestingBrowserProcess::GetGlobal()->safe_browsing_service()->ShutDown();
  TestingBrowserProcess::GetGlobal()->SetSafeBrowsingService(nullptr);

  TestingProfile* profile =
      profile_manager_->CreateTestingProfile("testing_profile");
  EXPECT_EQ(nullptr, AndroidTelemetryServiceFactory::GetForProfile(profile));
}

}  // namespace safe_browsing
