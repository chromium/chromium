// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/metrics/chrome_metrics_services_manager_client.h"

#include <memory>
#include <utility>

#include "base/base_switches.h"
#include "base/command_line.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/metrics/chrome_metrics_service_accessor.h"
#include "chrome/browser/metrics/chrome_metrics_service_client.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/test/base/testing_browser_process.h"
#include "components/metrics/enabled_state_provider.h"
#include "components/metrics/metrics_pref_names.h"
#include "components/metrics/metrics_state_manager.h"
#include "components/metrics/startup_visibility.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/variations/service/variations_service.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
#include <optional>
#include <string>

#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/test/test_future.h"
#include "components/variations/metrics.h"
#include "components/variations/pref_names.h"
#include "components/variations/seed_reader_writer.h"
#include "components/variations/seed_response.h"
#include "components/variations/variations_seed_store.h"
#include "content/public/test/browser_task_environment.h"
#endif

using ::testing::NotNull;

class ChromeMetricsServicesManagerClientTest : public testing::Test {
 public:
  ChromeMetricsServicesManagerClientTest() = default;

  ChromeMetricsServicesManagerClientTest(
      const ChromeMetricsServicesManagerClientTest&) = delete;
  ChromeMetricsServicesManagerClientTest& operator=(
      const ChromeMetricsServicesManagerClientTest&) = delete;

  ~ChromeMetricsServicesManagerClientTest() override = default;

  PrefService* local_state() {
    return TestingBrowserProcess::GetGlobal()->local_state();
  }
};

using IsClientInSampleTest = ChromeMetricsServicesManagerClientTest;

TEST_F(ChromeMetricsServicesManagerClientTest, ForceTrialsDisablesReporting) {
  // First, test with UMA reporting setting defaulting to off.
  local_state()->SetBoolean(metrics::prefs::kMetricsReportingEnabled, false);
  // Force the pref to be used, even in unofficial builds.
  ChromeMetricsServiceAccessor::SetForceIsMetricsReportingEnabledPrefLookup(
      true);

  ChromeMetricsServicesManagerClient client(local_state());
  const metrics::EnabledStateProvider& provider =
      client.GetEnabledStateProvider();

  // Both consent and reporting should be false.
  EXPECT_FALSE(provider.IsConsentGiven());
  EXPECT_FALSE(provider.IsReportingEnabled());

  // Set the pref to true.
  local_state()->SetBoolean(metrics::prefs::kMetricsReportingEnabled, true);

  // Both consent and reporting should be true.
  EXPECT_TRUE(provider.IsConsentGiven());
  EXPECT_TRUE(provider.IsReportingEnabled());

  // Set --force-fieldtrials= command-line flag, which should disable reporting
  // but not consent.
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      switches::kForceFieldTrials, "Foo/Bar");

  // Consent should be true but reporting should be false.
  EXPECT_TRUE(provider.IsConsentGiven());
  EXPECT_FALSE(provider.IsReportingEnabled());
}

TEST_F(ChromeMetricsServicesManagerClientTest, PopulateStartupVisibility) {
  // Register the kMetricsReportingEnabled pref.
  local_state()->SetBoolean(metrics::prefs::kMetricsReportingEnabled, false);

  ChromeMetricsServicesManagerClient client(local_state());
  metrics::MetricsStateManager* metrics_state_manager =
      client.GetMetricsStateManagerForTesting();

  // Verify that the MetricsStateManager's StartupVisibility is not unknown.
  EXPECT_TRUE(metrics_state_manager->is_foreground_session() ||
              metrics_state_manager->is_background_session());
}

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
TEST_F(ChromeMetricsServicesManagerClientTest,
       CreateVariationsServiceForwardsInitialSeed) {
  base::ScopedPathOverride user_data_dir_override(chrome::DIR_USER_DATA);
  content::BrowserTaskEnvironment task_environment;
  local_state()->SetBoolean(metrics::prefs::kMetricsReportingEnabled, false);

  {
    auto initial_seed = std::make_unique<variations::SeedResponse>();
    initial_seed->data =
        base::ToVector(base::byte_span_from_cstring("invalid-seed-data"));
    initial_seed->date = base::Time::Now();
    initial_seed->is_gzip_compressed = true;

    ChromeMetricsServicesManagerClient client(local_state(),
                                              std::move(initial_seed));
    {
      base::HistogramTester histogram_tester;
      std::unique_ptr<variations::VariationsService> variations_service =
          client.CreateVariationsService();
      EXPECT_NE(variations_service, nullptr);
      histogram_tester.ExpectTotalCount("Variations.FirstRunResult", 1);
    }
    {
      base::HistogramTester histogram_tester;
      std::unique_ptr<variations::VariationsService> second_variations_service =
          client.CreateVariationsService();
      EXPECT_NE(second_variations_service, nullptr);
      histogram_tester.ExpectTotalCount("Variations.FirstRunResult", 0);
    }
  }

  std::optional<std::string> compressed_existing_seed =
      variations::VariationsSeedStore::SeedBytesToCompressedBase64Seed(
          "existing-seed");
  ASSERT_TRUE(compressed_existing_seed.has_value());
  local_state()->SetTime(variations::prefs::kVariationsSeedDate,
                         base::Time::Now());
  local_state()->SetString(variations::prefs::kVariationsCompressedSeed,
                           *compressed_existing_seed);
  auto unconsumed_seed = std::make_unique<variations::SeedResponse>();
  unconsumed_seed->data =
      base::ToVector(base::byte_span_from_cstring("unconsumed-seed-data"));
  unconsumed_seed->date = base::Time::Now();
  unconsumed_seed->is_gzip_compressed = true;

  ChromeMetricsServicesManagerClient client_with_existing_seed(
      local_state(), std::move(unconsumed_seed));
  {
    base::HistogramTester histogram_tester;
    std::unique_ptr<variations::VariationsService> variations_service =
        client_with_existing_seed.CreateVariationsService();
    ASSERT_NE(variations_service, nullptr);
    histogram_tester.ExpectTotalCount("Variations.FirstRunResult", 0);
    variations::SeedReaderWriter* seed_reader_writer =
        variations_service->GetSeedStoreForTesting()
            ->GetSeedReaderWriterForTesting();
    base::test::TestFuture<void> write_complete;
    seed_reader_writer->RunOrScheduleOnSuccessfulWrite(
        write_complete.GetCallback());
    ASSERT_TRUE(write_complete.Wait());
    base::test::TestFuture<variations::SeedReaderWriter::ReadSeedDataResult>
        seed_result;
    seed_reader_writer->ReadSeedData(seed_result.GetCallback());
    EXPECT_EQ(seed_result.Get().result, variations::LoadSeedResult::kSuccess);
    EXPECT_EQ(seed_result.Get().seed_data, "existing-seed");
  }
  local_state()->ClearPref(variations::prefs::kVariationsSeedDate);
  {
    base::HistogramTester histogram_tester;
    std::unique_ptr<variations::VariationsService> variations_service =
        client_with_existing_seed.CreateVariationsService();
    EXPECT_NE(variations_service, nullptr);
    histogram_tester.ExpectTotalCount("Variations.FirstRunResult", 0);
  }
}
#endif  // !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)

// Verifies that IsClientInSampleForMetrics() uses the "MetricsReporting"
// feature to determine sampling if the |kUsePostFREFixSamplingTrial| pref is
// not set. This is the case if 1) this is a non-Android platform, or 2) this is
// an Android client that is not using the new sampling trial.
TEST_F(IsClientInSampleTest, UsesMetricsReportingFeature) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        metrics::internal::kMetricsReportingFeature);
    // The client should not be considered sampled in.
    EXPECT_FALSE(
        ChromeMetricsServicesManagerClient::IsClientInSampleForMetrics());
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        metrics::internal::kMetricsReportingFeature);
    // The client should be considered sampled in.
    EXPECT_TRUE(
        ChromeMetricsServicesManagerClient::IsClientInSampleForMetrics());
  }
}

#if BUILDFLAG(IS_ANDROID)
// Verifies that IsClientInSampleForMetrics() uses the post-FRE-fix sampling
// feature to determine sampling if the |kUsePostFREFixSamplingTrial| pref is
// set.
TEST_F(IsClientInSampleTest, UsesPostFREFixFeatureWhenPrefSet) {
  // Set the |kUsePostFREFixSamplingTrial| pref to true.
  local_state()->SetBoolean(metrics::prefs::kUsePostFREFixSamplingTrial, true);

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(
        metrics::internal::kPostFREFixMetricsReportingFeature);
    // The client should not be considered sampled in.
    EXPECT_FALSE(
        ChromeMetricsServicesManagerClient::IsClientInSampleForMetrics());
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        metrics::internal::kPostFREFixMetricsReportingFeature);
    // The client should be considered sampled in.
    EXPECT_TRUE(
        ChromeMetricsServicesManagerClient::IsClientInSampleForMetrics());
  }
}
#endif  // BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)
TEST_F(IsClientInSampleTest, IsClientInSampleForCrashesTest) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        metrics::internal::kMetricsReportingFeature);
    EXPECT_TRUE(
        ChromeMetricsServicesManagerClient::IsClientInSampleForCrashes());
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        metrics::internal::kMetricsReportingFeature,
        {{"disable_crashes", "true"}});
    EXPECT_FALSE(
        ChromeMetricsServicesManagerClient::IsClientInSampleForCrashes());
  }

#if BUILDFLAG(IS_ANDROID)
  // Set the |kUsePostFREFixSamplingTrial| pref to true.
  local_state()->SetBoolean(metrics::prefs::kUsePostFREFixSamplingTrial, true);

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(
        metrics::internal::kPostFREFixMetricsReportingFeature);
    EXPECT_TRUE(
        ChromeMetricsServicesManagerClient::IsClientInSampleForCrashes());
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        metrics::internal::kPostFREFixMetricsReportingFeature,
        {{"disable_crashes", "true"}});
    EXPECT_FALSE(
        ChromeMetricsServicesManagerClient::IsClientInSampleForCrashes());
  }
#endif  // BUILDFLAG(IS_ANDROID)
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)
