// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/reporting/browser_histogram/browser_histogram_reporting_coordinator.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/functional/callback.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/metrics_hashes.h"
#include "base/test/bind.h"
#include "build/build_config.h"
#include "chrome/browser/enterprise/reporting/test/realtime_event_uploader_test_base.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/enterprise/browser/reporting/browser_histogram/browser_histogram_event_controller.h"
#include "components/enterprise/browser/reporting/common_pref_names.h"
#include "components/enterprise/common/proto/synced_from_google3/chrome_reporting_entity.pb.h"
#include "components/metrics/metrics_pref_names.h"
#include "components/policy/core/common/cloud/cloud_policy_client.h"
#include "components/prefs/pref_service.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/histogram_event.pb.h"

namespace enterprise_reporting {

namespace {

using ::testing::_;

constexpr std::string_view kTestAllowlist[] = {
    "Enterprise.Test.BrowserHistogram",
};

constexpr bool kBrowserReportingSupportedOnPlatform = !BUILDFLAG(IS_CHROMEOS);

}  // namespace

class BrowserHistogramReportingCoordinatorTest : public testing::Test {
 protected:
  void SetUp() override {
    profile_manager_ = std::make_unique<TestingProfileManager>(
        TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(profile_manager_->SetUp());
  }

  void TearDown() override {
    local_state()->SetBoolean(kCloudReportingEnabled, false);
    profile_manager_.reset();
  }

  PrefService* local_state() {
    return TestingBrowserProcess::GetGlobal()->local_state();
  }

  BrowserHistogramReportingCoordinator CreateCoordinator() {
    return BrowserHistogramReportingCoordinator(
        local_state(), profile_manager_->profile_manager(), kTestAllowlist);
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfileManager> profile_manager_;
};

// Verifies that toggling browser-level CloudReportingEnabled activates and
// deactivates the controller on non-ChromeOS platforms, and keeps it inactive
// on ChromeOS where browser-level uploads are unsupported.
TEST_F(BrowserHistogramReportingCoordinatorTest,
       BrowserReportingPolicyTogglesControllerState) {
  local_state()->SetBoolean(metrics::prefs::kMetricsReportingEnabled, false);

  BrowserHistogramReportingCoordinator coordinator = CreateCoordinator();
  BrowserHistogramEventController& controller =
      coordinator.controller_for_testing();
  EXPECT_FALSE(controller.IsActive());

  // Emit a test metric sample to verify whether the controller observes it.
  base::UmaHistogramBoolean(kTestAllowlist[0], true);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(controller.PendingHistogramCountForTesting(), 0u);

  local_state()->SetBoolean(kCloudReportingEnabled, true);
  EXPECT_EQ(controller.IsActive(), kBrowserReportingSupportedOnPlatform);

  base::UmaHistogramBoolean(kTestAllowlist[0], true);
  task_environment_.RunUntilIdle();
  EXPECT_EQ(controller.PendingHistogramCountForTesting(),
            kBrowserReportingSupportedOnPlatform ? 1u : 0u);

  local_state()->SetBoolean(kCloudReportingEnabled, false);
  EXPECT_FALSE(controller.IsActive());
  EXPECT_EQ(controller.PendingHistogramCountForTesting(), 0u);
}

// Verifies that when browser-level CloudReportingEnabled is already true at
// construction time, the coordinator immediately initializes the controller
// state accordingly.
TEST_F(BrowserHistogramReportingCoordinatorTest,
       PreEnabledBrowserReportingActivatesOnConstruction) {
  local_state()->SetBoolean(kCloudReportingEnabled, true);
  BrowserHistogramReportingCoordinator coordinator = CreateCoordinator();
  EXPECT_EQ(coordinator.controller_for_testing().IsActive(),
            kBrowserReportingSupportedOnPlatform);
}

// Verifies that profile-level CloudProfileReportingEnabled does not activate
// the browser-wide controller (to avoid capturing UMA samples from other
// profiles) and does not interfere with browser-level CloudReportingEnabled.
TEST_F(BrowserHistogramReportingCoordinatorTest,
       ProfileReportingPolicyDoesNotActivateController) {
  BrowserHistogramReportingCoordinator coordinator = CreateCoordinator();
  BrowserHistogramEventController& controller =
      coordinator.controller_for_testing();
  TestingProfile* profile = profile_manager_->CreateTestingProfile("user1");

  profile->GetPrefs()->SetBoolean(kCloudProfileReportingEnabled, true);
  EXPECT_FALSE(controller.IsActive());

  // Enabling browser reporting activates the controller independently of
  // profile reporting, and disabling it turns the controller back off even
  // while profile reporting remains enabled.
  local_state()->SetBoolean(kCloudReportingEnabled, true);
  EXPECT_EQ(controller.IsActive(), kBrowserReportingSupportedOnPlatform);

  local_state()->SetBoolean(kCloudReportingEnabled, false);
  EXPECT_FALSE(controller.IsActive());
}

// Verifies that null local_state and profile_manager pointers are handled
// safely without crashing.
TEST_F(BrowserHistogramReportingCoordinatorTest, NullInputsAreHandledSafely) {
  BrowserHistogramReportingCoordinator coordinator(nullptr, nullptr,
                                                   kTestAllowlist);
  EXPECT_FALSE(coordinator.controller_for_testing().IsActive());
}

#if !BUILDFLAG(IS_CHROMEOS)
class BrowserHistogramReportingCoordinatorUploadTest
    : public RealtimeEventUploaderTestBase {
 protected:
  void TearDown() override {
    TestingBrowserProcess::GetGlobal()->local_state()->SetBoolean(
        kCloudReportingEnabled, false);
    RealtimeEventUploaderTestBase::TearDown();
  }
};

TEST_F(BrowserHistogramReportingCoordinatorUploadTest,
       UploadsBrowserLevelViaMockRealtimeReportingClient) {
  static constexpr std::string_view kAllowlist[] = {
      "Enterprise.Test.BrowserHistogram.BrowserUpload",
  };

  SetBrowserManaged(true, "browser_dm_token");
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  local_state->SetBoolean(kCloudReportingEnabled, true);

  TestingProfile* profile =
      CreateProfile("default_profile", /*is_managed=*/false,
                    /*is_affiliated=*/false, /*create_reporting_client=*/true);

  BrowserHistogramReportingCoordinator coordinator(
      local_state, profile_manager_->profile_manager(), kAllowlist);
  BrowserHistogramEventController& controller =
      coordinator.controller_for_testing();

  base::UmaHistogramSparse(kAllowlist[0], 7);
  task_environment_.RunUntilIdle();

  EXPECT_CALL(*GetMockClient(profile),
              ReportBrowserHistogramEvent(_, /*per_profile=*/false,
                                          "browser_dm_token", _))
      .WillOnce([&](::chrome::cros::reporting::proto::Event event,
                    bool /*per_profile*/, const std::string& /*dm_token*/,
                    base::OnceCallback<void(policy::CloudPolicyClient::Result)>
                        callback) {
        ASSERT_TRUE(event.has_browser_histogram_event());
        ASSERT_EQ(event.browser_histogram_event().histograms_size(), 1);
        EXPECT_EQ(event.browser_histogram_event().histograms(0).name_hash(),
                  base::HashMetricName(kAllowlist[0]));
        EXPECT_EQ(event.browser_histogram_event().histograms(0).sum(), 7);
        std::move(callback).Run(
            policy::CloudPolicyClient::Result(policy::DM_STATUS_SUCCESS));
      });

  EXPECT_TRUE(controller.Flush());
  EXPECT_EQ(controller.PendingHistogramCountForTesting(), 0u);
}

TEST_F(BrowserHistogramReportingCoordinatorUploadTest,
       ReportsFailureWhenReportingClientUnavailable) {
  static constexpr std::string_view kAllowlist[] = {
      "Enterprise.Test.BrowserHistogram.UnavailableClient",
  };

  SetBrowserManaged(true, "browser_dm_token");
  PrefService* local_state = TestingBrowserProcess::GetGlobal()->local_state();
  local_state->SetBoolean(kCloudReportingEnabled, true);

  BrowserHistogramReportingCoordinator coordinator(
      local_state, profile_manager_->profile_manager(), kAllowlist);
  BrowserHistogramEventController& controller =
      coordinator.controller_for_testing();

  base::UmaHistogramSparse(kAllowlist[0], 11);
  task_environment_.RunUntilIdle();

  // No profile with a RealtimeReportingClient is loaded yet; flush reports a
  // failure and does not re-queue samples.
  policy::CloudPolicyClient::Result first_result(policy::DM_STATUS_SUCCESS);
  EXPECT_TRUE(controller.Flush(
      base::BindLambdaForTesting([&](policy::CloudPolicyClient::Result result) {
        first_result = result;
      })));
  EXPECT_FALSE(first_result.IsSuccess());
  EXPECT_EQ(controller.PendingHistogramCountForTesting(), 0u);
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // namespace enterprise_reporting
