// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/optimization_guide/core/delivery/prediction_model_download_manager.h"

#include <optional>

#include "base/command_line.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/path_service.h"
#include "base/sequence_checker.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/gmock_move_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_command_line.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/uuid.h"
#include "build/branding_buildflags.h"
#include "build/build_config.h"
#include "components/component_updater/component_updater_service.h"
#include "components/component_updater/pref_names.h"
#include "components/download/public/background_service/test/mock_download_service.h"
#include "components/optimization_guide/core/delivery/model_util.h"
#include "components/optimization_guide/core/delivery/prediction_model_download_observer.h"
#include "components/optimization_guide/core/optimization_guide_features.h"
#include "components/optimization_guide/core/optimization_guide_permissions_util.h"
#include "components/optimization_guide/core/optimization_guide_util.h"
#include "components/prefs/testing_pref_service.h"
#include "components/services/unzip/in_process_unzipper.h"
#include "google_apis/api_key_cache.h"
#include "google_apis/default_api_keys.h"
#include "google_apis/google_api_keys.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/zlib/google/zip.h"

namespace {
#include "google_apis/default_api_keys-inc.cc"
}  // namespace

namespace optimization_guide {

using ::testing::_;
using ::testing::Eq;

class TestPredictionModelDownloadObserver
    : public PredictionModelDownloadObserver {
 public:
  TestPredictionModelDownloadObserver() = default;
  ~TestPredictionModelDownloadObserver() override = default;

  void OnModelReady(const base::FilePath& base_model_dir,
                    const proto::PredictionModel& model) override {
    last_ready_model_ = model;
  }

  void OnModelDownloadStarted(
      proto::OptimizationTarget optimization_target) override {}
  void OnModelDownloadFailed(
      proto::OptimizationTarget optimization_target) override {}

  std::optional<proto::PredictionModel> last_ready_model() const {
    return last_ready_model_;
  }

 private:
  std::optional<proto::PredictionModel> last_ready_model_;
};

class TestProfileDownloadServiceTracker : public ProfileDownloadServiceTracker {
 public:
  explicit TestProfileDownloadServiceTracker(
      download::BackgroundDownloadService* download_service)
      : download_service_(download_service) {}
  ~TestProfileDownloadServiceTracker() override = default;

  download::BackgroundDownloadService* GetBackgroundDownloadService() override {
    return download_service_;
  }

 private:
  raw_ptr<download::BackgroundDownloadService> download_service_;
};

enum class PredictionModelDownloadFileStatus {
  kVerifiedCrxWithGoodModelFiles,
  kVerifiedCrxWithAdditionalFiles,
  kVerifiedCrxWithNoFiles,
  kVerifiedCrxWithInvalidPublisher,
  kVerifiedCrxWithBadModelInfoFile,
  kVerifiedCrxWithInvalidModelInfo,
  kVerfiedCrxWithValidModelInfoNoModelFile,
  kUnverifiedFile,
};

class PredictionModelDownloadManagerTest : public testing::Test {
 public:
  PredictionModelDownloadManagerTest() = default;
  ~PredictionModelDownloadManagerTest() override = default;

  void SetUp() override {
    ASSERT_TRUE(temp_download_dir_.CreateUniqueTempDir());
    ASSERT_TRUE(temp_models_dir_.CreateUniqueTempDir());
    local_state_prefs_ = std::make_unique<TestingPrefServiceSimple>();
    component_updater::RegisterComponentUpdateServicePrefs(
        local_state_prefs_->registry());
    mock_download_service_ =
        std::make_unique<download::test::MockDownloadService>();
    profile_download_service_tracker_ =
        std::make_unique<TestProfileDownloadServiceTracker>(
            mock_download_service_.get());
    download_manager_ = std::make_unique<PredictionModelDownloadManager>(
        local_state_prefs_.get(), *profile_download_service_tracker_,
        base::BindRepeating(
            [](const base::FilePath& models_dir_path,
               proto::OptimizationTarget optimization_target) {
              return models_dir_path.AppendASCII(
                  base::Uuid::GenerateRandomV4().AsLowercaseString());
            },
            temp_models_dir_.GetPath()),
        base::BindRepeating(&unzip::LaunchInProcessUnzipper),
        task_environment_.GetMainThreadTaskRunner());
  }

  void TearDown() override {
    download_manager_.reset();
    profile_download_service_tracker_.reset();
    mock_download_service_ = nullptr;
  }

  PredictionModelDownloadManager* download_manager() {
    return download_manager_.get();
  }

  download::test::MockDownloadService* download_service() {
    return mock_download_service_.get();
  }

  base::FilePath models_dir() const { return temp_models_dir_.GetPath(); }

 protected:
  void SetDownloadServiceReady(
      const std::set<std::string>& pending_guids,
      const std::map<std::string, PredictionModelDownloadFileStatus>&
          successful_guids) {
    std::map<std::string, base::FilePath> success_map;
    for (const auto& guid_and_status : successful_guids) {
      success_map.emplace(
          guid_and_status.first,
          GetFilePathForDownloadFileStatus(guid_and_status.second));
    }
    download_manager()->OnDownloadServiceReady(pending_guids, success_map);
  }

  void SetDownloadServiceUnavailable() {
    download_manager()->OnDownloadServiceUnavailable();
  }

  void SetDownloadSucceeded(const std::string& guid,
                            PredictionModelDownloadFileStatus file_status) {
    WriteFileForStatus(file_status);
    download_manager()->OnDownloadSucceeded(
        proto::OptimizationTarget::OPTIMIZATION_TARGET_PAINFUL_PAGE_LOAD, guid,
        GetFilePathForDownloadFileStatus(file_status));
  }

  void SetDownloadFailed(const std::string& guid) {
    download_manager()->OnDownloadFailed(
        proto::OptimizationTarget::OPTIMIZATION_TARGET_PAINFUL_PAGE_LOAD, guid);
  }

  void SetComponentUpdatesEnabled(bool enabled) {
    local_state_prefs_->SetBoolean(::prefs::kComponentUpdatesEnabled, enabled);
  }

  void RunUntilIdle() { task_environment_.RunUntilIdle(); }

  base::FilePath GetFilePathForDownloadFileStatus(
      PredictionModelDownloadFileStatus file_status) {
    base::FilePath path;
    base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &path);
    switch (file_status) {
      case PredictionModelDownloadFileStatus::kUnverifiedFile:
        return temp_download_dir_.GetPath().AppendASCII("unverified.crx3");
      case PredictionModelDownloadFileStatus::kVerifiedCrxWithInvalidPublisher:
        return temp_download_dir_.GetPath().AppendASCII(
            "invalidpublisher.crx3");
      case PredictionModelDownloadFileStatus::kVerifiedCrxWithNoFiles:
        return temp_download_dir_.GetPath().AppendASCII("nofiles.crx3");
      case PredictionModelDownloadFileStatus::kVerifiedCrxWithBadModelInfoFile:
        return temp_download_dir_.GetPath().AppendASCII("badmodelinfo.crx3");
      case PredictionModelDownloadFileStatus::kVerifiedCrxWithInvalidModelInfo:
        return temp_download_dir_.GetPath().AppendASCII(
            "invalidmodelinfo.crx3");
      case PredictionModelDownloadFileStatus::
          kVerfiedCrxWithValidModelInfoNoModelFile:
        return temp_download_dir_.GetPath().AppendASCII("nomodel.crx3");
      case PredictionModelDownloadFileStatus::kVerifiedCrxWithGoodModelFiles:
        return temp_download_dir_.GetPath().AppendASCII("good.crx3");
      case PredictionModelDownloadFileStatus::kVerifiedCrxWithAdditionalFiles:
        return temp_download_dir_.GetPath().AppendASCII(
            "good_with_additional.crx3");
    }
  }

  void TurnOffDownloadVerification() {
    base::CommandLine::ForCurrentProcess()->AppendSwitch(
        kDisableModelDownloadVerificationForTestingSwitch);
  }

  // Retries until the path has been deleted or until all handles to |path| have
  // been closed. Returns whether |path| has been deleted.
  //
  // See crbug/1156112#c1 for suggested mitigation steps.
  bool HasPathBeenDeleted(const base::FilePath& path) {
    while (true) {
      RunUntilIdle();

      bool path_exists = base::PathExists(path);
      if (!path_exists) {
        return true;
      }

      // Retry if the last file error is access denied since it's likely that
      // the file is in the process of being deleted.
    }
  }

 private:
  void WriteFileForStatus(PredictionModelDownloadFileStatus status) {
    base::FilePath source_root_dir;
    base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &source_root_dir);
    if (status == PredictionModelDownloadFileStatus::
                      kVerifiedCrxWithInvalidPublisher ||
        status == PredictionModelDownloadFileStatus::kUnverifiedFile) {
      base::FilePath crx_file_source_dir =
          source_root_dir.AppendASCII("components")
              .AppendASCII("test")
              .AppendASCII("data")
              .AppendASCII("crx_file");
      std::string crx_file =
          status == PredictionModelDownloadFileStatus::kUnverifiedFile
              ? "unsigned.crx3"
              : "valid_publisher.crx3";  // Despite name, wrong publisher.
      ASSERT_TRUE(base::CopyFile(crx_file_source_dir.AppendASCII(crx_file),
                                 GetFilePathForDownloadFileStatus(status)));
      return;
    }

    if (status == PredictionModelDownloadFileStatus::kVerifiedCrxWithNoFiles) {
      base::FilePath invalid_crx_model =
          source_root_dir.AppendASCII("components")
              .AppendASCII("test")
              .AppendASCII("data")
              .AppendASCII("optimization_guide")
              .AppendASCII("invalid_model.crx3");
      ASSERT_TRUE(base::CopyFile(invalid_crx_model,
                                 GetFilePathForDownloadFileStatus(status)));
      return;
    }

    base::FilePath zip_dir =
        temp_download_dir_.GetPath().AppendASCII("zip_dir");
    ASSERT_TRUE(base::CreateDirectory(zip_dir));
    if (status ==
        PredictionModelDownloadFileStatus::kVerifiedCrxWithBadModelInfoFile) {
      base::WriteFile(zip_dir.AppendASCII("model-info.pb"), "boo");
      ASSERT_TRUE(
          zip::Zip(zip_dir, GetFilePathForDownloadFileStatus(status), true));
      return;
    }
    proto::ModelInfo model_info;
    model_info.set_optimization_target(
        proto::OptimizationTarget::OPTIMIZATION_TARGET_PAINFUL_PAGE_LOAD);
    model_info.set_version(123);
    if (status ==
        PredictionModelDownloadFileStatus::kVerifiedCrxWithInvalidModelInfo) {
      model_info.clear_version();
    }

    if (status ==
            PredictionModelDownloadFileStatus::kVerifiedCrxWithGoodModelFiles ||
        status == PredictionModelDownloadFileStatus::
                      kVerifiedCrxWithAdditionalFiles) {
      base::WriteFile(zip_dir.AppendASCII("model.tflite"), "model");
    }
    if (status ==
        PredictionModelDownloadFileStatus::kVerifiedCrxWithAdditionalFiles) {
      model_info.add_additional_files()->set_file_path("additional.txt");
      base::WriteFile(zip_dir.AppendASCII("additional.txt"), "additional");
    }
    std::string serialized_model_info;
    ASSERT_TRUE(model_info.SerializeToString(&serialized_model_info));
    ASSERT_TRUE(base::WriteFile(zip_dir.AppendASCII("model-info.pb"),
                                serialized_model_info));
    ASSERT_TRUE(
        zip::Zip(zip_dir, GetFilePathForDownloadFileStatus(status), true));
  }

  base::test::TaskEnvironment task_environment_;
  base::ScopedTempDir temp_download_dir_;
  base::ScopedTempDir temp_models_dir_;
  std::unique_ptr<TestingPrefServiceSimple> local_state_prefs_;
  std::unique_ptr<download::test::MockDownloadService> mock_download_service_;
  std::unique_ptr<ProfileDownloadServiceTracker>
      profile_download_service_tracker_;
  std::unique_ptr<PredictionModelDownloadManager> download_manager_;
};

TEST_F(PredictionModelDownloadManagerTest, DownloadServiceReadyPersistsGuids) {
  base::HistogramTester histogram_tester;

  SetDownloadServiceReady(
      {"pending1", "pending2", "pending3"},
      {{"success1", PredictionModelDownloadFileStatus::kUnverifiedFile},
       {"success2", PredictionModelDownloadFileStatus::kUnverifiedFile},
       {"success3", PredictionModelDownloadFileStatus::kUnverifiedFile}});
  RunUntilIdle();

  // Should only persist and thus cancel the pending ones.
  EXPECT_CALL(*download_service(), CancelDownload(Eq("pending1")));
  EXPECT_CALL(*download_service(), CancelDownload(Eq("pending2")));
  EXPECT_CALL(*download_service(), CancelDownload(Eq("pending3")));
  download_manager()->CancelAllPendingDownloads();

  // The successful downloads should not trigger us to do anything with them.
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PredictionModelDownloadManager.DownloadSucceeded", 0);
}

MATCHER_P(SchedulingParamsEq, expected_params, "") {
  return arg.scheduling_params.priority == expected_params.priority &&
         arg.scheduling_params.battery_requirements ==
             expected_params.battery_requirements &&
         arg.scheduling_params.network_requirements ==
             expected_params.network_requirements &&
         arg.scheduling_params.pause_on_navigation ==
             expected_params.pause_on_navigation;
}

TEST_F(PredictionModelDownloadManagerTest,
       StartDownloadWithDefaultSchedulingParams) {
  download::SchedulingParams scheduling_params;
  scheduling_params.priority = download::SchedulingParams::Priority::HIGH;
  scheduling_params.battery_requirements =
      download::SchedulingParams::BatteryRequirements::BATTERY_INSENSITIVE;
  scheduling_params.network_requirements =
      download::SchedulingParams::NetworkRequirements::NONE;
  scheduling_params.pause_on_navigation = true;

  EXPECT_CALL(*download_service(),
              StartDownload_(SchedulingParamsEq(scheduling_params)));
  download_manager()->StartDownload(
      GURL("someurl"), proto::OPTIMIZATION_TARGET_PAINFUL_PAGE_LOAD,
      std::nullopt);
}

TEST_F(PredictionModelDownloadManagerTest,
       StartDownloadWithCustomSchedulingParams) {
  download::SchedulingParams scheduling_params;
  scheduling_params.priority = download::SchedulingParams::Priority::LOW;
  scheduling_params.battery_requirements =
      download::SchedulingParams::BatteryRequirements::BATTERY_SENSITIVE;
  scheduling_params.network_requirements =
      download::SchedulingParams::NetworkRequirements::UNMETERED;

  download::SchedulingParams expected_params = scheduling_params;
  expected_params.pause_on_navigation = true;

  EXPECT_CALL(*download_service(),
              StartDownload_(SchedulingParamsEq(expected_params)));
  download_manager()->StartDownload(
      GURL("someurl"), proto::OPTIMIZATION_TARGET_PAINFUL_PAGE_LOAD,
      scheduling_params);
}

TEST_F(PredictionModelDownloadManagerTest,
       StartDownloadUnrestrictedDownloading) {
  base::HistogramTester histogram_tester;

  download::DownloadParams download_params;
  EXPECT_CALL(*download_service(), StartDownload_(_))
      .WillOnce(MoveArg<0>(&download_params));
  download_manager()->StartDownload(
      GURL("someurl"), proto::OPTIMIZATION_TARGET_PAINFUL_PAGE_LOAD,
      /*scheduling_params=*/std::nullopt);

  // Validate parameters - basically that we attach the correct client, just do
  // a passthrough of the URL, and attach the API key.
  EXPECT_EQ(download_params.client,
            download::DownloadClient::OPTIMIZATION_GUIDE_PREDICTION_MODELS);
  EXPECT_EQ(download_params.request_params.url, GURL("someurl"));
  EXPECT_EQ(download_params.request_params.method, "GET");
  EXPECT_TRUE(download_params.request_params.request_headers.HasHeader(
      "X-Goog-Api-Key"));
  EXPECT_FALSE(download_params.request_params.require_safety_checks);
  EXPECT_EQ(download_params.scheduling_params.priority,
            download::SchedulingParams::Priority::HIGH);
  EXPECT_EQ(
      download_params.scheduling_params.battery_requirements,
      download::SchedulingParams::BatteryRequirements::BATTERY_INSENSITIVE);
  EXPECT_EQ(download_params.scheduling_params.network_requirements,
            download::SchedulingParams::NetworkRequirements::NONE);
  EXPECT_TRUE(download_params.scheduling_params.pause_on_navigation);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PredictionModelDownloadManager.State.PainfulPageLoad",
      PredictionModelDownloadManager::PredictionModelDownloadState::kRequested,
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PredictionModelDownloadManager.DownloadStartLatency."
      "PainfulPageLoad",
      0);

  // Now invoke start callback.
  std::move(download_params.callback)
      .Run("someguid", download::DownloadParams::StartResult::ACCEPTED);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PredictionModelDownloadManager.State.PainfulPageLoad",
      2);
  histogram_tester.ExpectBucketCount(
      "OptimizationGuide.PredictionModelDownloadManager.State.PainfulPageLoad",
      PredictionModelDownloadManager::PredictionModelDownloadState::kStarted,
      1);
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PredictionModelDownloadManager.DownloadStartLatency."
      "PainfulPageLoad",
      1);

  // Now cancel all downloads to ensure that callback persisted pending GUID.
  EXPECT_CALL(*download_service(), CancelDownload(Eq("someguid")));
  download_manager()->CancelAllPendingDownloads();
}

TEST_F(PredictionModelDownloadManagerTest, StartDownloadFailedToSchedule) {
  base::HistogramTester histogram_tester;
  download::DownloadParams download_params;
  EXPECT_CALL(*download_service(), StartDownload_(_))
      .WillOnce(MoveArg<0>(&download_params));
  download_manager()->StartDownload(
      GURL("someurl"), proto::OPTIMIZATION_TARGET_PAINFUL_PAGE_LOAD,
      /*scheduling_params=*/std::nullopt);

  // Now invoke start callback.
  std::move(download_params.callback)
      .Run("someguid", download::DownloadParams::StartResult::INTERNAL_ERROR);
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PredictionModelDownloadManager.State.PainfulPageLoad",
      PredictionModelDownloadManager::PredictionModelDownloadState::kRequested,
      1);

  // Now cancel all downloads to ensure that bad GUID was not accepted.
  EXPECT_CALL(*download_service(), CancelDownload(_)).Times(0);
  download_manager()->CancelAllPendingDownloads();
  histogram_tester.ExpectTotalCount(
      "OptimizationGuide.PredictionModelDownloadManager.DownloadStartLatency."
      "PainfulPageLoad",
      0);
}

TEST_F(PredictionModelDownloadManagerTest, StartDownloadSkippedForInFlightUrl) {
  TestPredictionModelDownloadObserver observer;
  download_manager()->AddObserver(&observer);
  TurnOffDownloadVerification();

  download::DownloadParams download_params;
  EXPECT_CALL(*download_service(), StartDownload_(_))
      .WillOnce(MoveArg<0>(&download_params));
  download_manager()->StartDownload(
      GURL("someurl"), proto::OPTIMIZATION_TARGET_PAINFUL_PAGE_LOAD,
      /*scheduling_params=*/std::nullopt);
  // The first download is still in flight, so this should not start another.
  download_manager()->StartDownload(
      GURL("someurl"), proto::OPTIMIZATION_TARGET_PAINFUL_PAGE_LOAD,
      /*scheduling_params=*/std::nullopt);
  std::move(download_params.callback)
      .Run(download_params.guid,
           download::DownloadParams::StartResult::ACCEPTED);
  SetDownloadSucceeded(
      download_params.guid,
      PredictionModelDownloadFileStatus::kVerifiedCrxWithGoodModelFiles);
  testing::Mock::VerifyAndClearExpectations(download_service());

  // The downloaded model is still being processed, so the same URL should not
  // be downloaded again.
  EXPECT_CALL(*download_service(), StartDownload_(_)).Times(0);
  download_manager()->StartDownload(
      GURL("someurl"), proto::OPTIMIZATION_TARGET_PAINFUL_PAGE_LOAD,
      /*scheduling_params=*/std::nullopt);
  testing::Mock::VerifyAndClearExpectations(download_service());

  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return observer.last_ready_model().has_value(); }));

  // Once processing finished, the URL can be downloaded again.
  EXPECT_CALL(*download_service(), StartDownload_(_));
  download_manager()->StartDownload(
      GURL("someurl"), proto::OPTIMIZATION_TARGET_PAINFUL_PAGE_LOAD,
      /*scheduling_params=*/std::nullopt);
}

TEST_F(PredictionModelDownloadManagerTest, StartDownloadAfterCancel) {
  download::DownloadParams download_params;
  EXPECT_CALL(*download_service(), StartDownload_(_))
      .WillOnce(MoveArg<0>(&download_params));
  download_manager()->StartDownload(
      GURL("someurl"), proto::OPTIMIZATION_TARGET_PAINFUL_PAGE_LOAD,
      /*scheduling_params=*/std::nullopt);
  std::move(download_params.callback)
      .Run(download_params.guid,
           download::DownloadParams::StartResult::ACCEPTED);
  EXPECT_CALL(*download_service(), CancelDownload(Eq(download_params.guid)));
  download_manager()->CancelAllPendingDownloads();
  testing::Mock::VerifyAndClearExpectations(download_service());

  // The canceled download should not prevent a new download of the URL.
  EXPECT_CALL(*download_service(), StartDownload_(_));
  download_manager()->StartDownload(
      GURL("someurl"), proto::OPTIMIZATION_TARGET_PAINFUL_PAGE_LOAD,
      /*scheduling_params=*/std::nullopt);
}

TEST_F(PredictionModelDownloadManagerTest, IsAvailableForDownloads) {
  EXPECT_TRUE(download_manager()->IsAvailableForDownloads());

  SetDownloadServiceUnavailable();

  EXPECT_FALSE(download_manager()->IsAvailableForDownloads());
}

TEST_F(PredictionModelDownloadManagerTest,
       ShouldFetchModelsRequiresGoogleChromeApiKey) {
  // `ShouldFetchModels()` also requires component updates, which Chrome for
  // Testing disables by default.
  SetComponentUpdatesEnabled(true);

  base::test::ScopedCommandLine scoped_command_line;
  scoped_command_line.GetProcessCommandLine()->RemoveSwitch(
      kGoogleApiKeyConfigurationCheckOverrideSwitch);

  {
    google_apis::DefaultApiKeys default_keys =
        GetDefaultApiKeysFromDefinedValues();
    default_keys.allow_unset_values = true;
    default_keys.google_api_key = "non_official_api_key";
    default_keys.is_using_google_chrome_keys = false;
    google_apis::ApiKeyCache api_key_cache(default_keys);
    auto scoped_override =
        google_apis::SetScopedApiKeyCacheForTesting(&api_key_cache);

    EXPECT_TRUE(google_apis::HasAPIKeyConfigured());
    EXPECT_FALSE(google_apis::IsGoogleChromeAPIKeyUsed());
    EXPECT_FALSE(download_manager()->ShouldFetchModels());

    base::test::ScopedCommandLine override_command_line;
    override_command_line.GetProcessCommandLine()->AppendSwitch(
        kGoogleApiKeyConfigurationCheckOverrideSwitch);
    EXPECT_TRUE(download_manager()->ShouldFetchModels());
  }

  {
    google_apis::DefaultApiKeys default_keys =
        GetDefaultApiKeysFromDefinedValues();
    default_keys.allow_unset_values = true;
    default_keys.google_api_key = "official_api_key";
    default_keys.is_using_google_chrome_keys = true;
    google_apis::ApiKeyCache api_key_cache(default_keys);
    auto scoped_override =
        google_apis::SetScopedApiKeyCacheForTesting(&api_key_cache);

    EXPECT_TRUE(google_apis::IsGoogleChromeAPIKeyUsed());
    EXPECT_TRUE(download_manager()->ShouldFetchModels());
  }
}

TEST_F(PredictionModelDownloadManagerTest,
       ShouldFetchModelsRequiresComponentUpdatesEnabled) {
  google_apis::DefaultApiKeys default_keys =
      GetDefaultApiKeysFromDefinedValues();
  default_keys.allow_unset_values = true;
  default_keys.google_api_key = "official_api_key";
  default_keys.is_using_google_chrome_keys = true;
  google_apis::ApiKeyCache api_key_cache(default_keys);
  auto scoped_override =
      google_apis::SetScopedApiKeyCacheForTesting(&api_key_cache);

  SetComponentUpdatesEnabled(true);
  EXPECT_TRUE(download_manager()->ShouldFetchModels());

  SetComponentUpdatesEnabled(false);
  EXPECT_FALSE(download_manager()->ShouldFetchModels());
}

TEST_F(PredictionModelDownloadManagerTest,
       SuccessfulDownloadShouldNoLongerBeTracked) {
  base::HistogramTester histogram_tester;

  SetDownloadServiceReady({"pending1", "pending2", "pending3"},
                          /*successful_guids=*/{});

  SetDownloadSucceeded("pending1",
                       PredictionModelDownloadFileStatus::kUnverifiedFile);
  RunUntilIdle();

  // Should only persist and thus cancel the pending ones.
  EXPECT_CALL(*download_service(), CancelDownload(Eq("pending2")));
  EXPECT_CALL(*download_service(), CancelDownload(Eq("pending3")));
  download_manager()->CancelAllPendingDownloads();

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PredictionModelDownloadManager.DownloadSucceeded",
      true, 1);
}

TEST_F(PredictionModelDownloadManagerTest,
       FailedDownloadShouldNoLongerBeTracked) {
  base::HistogramTester histogram_tester;

  SetDownloadServiceReady({"pending1", "pending2", "pending3"},
                          /*successful_guids=*/{});

  SetDownloadFailed("pending2");

  // Should only persist and thus cancel the pending ones.
  EXPECT_CALL(*download_service(), CancelDownload(Eq("pending1")));
  EXPECT_CALL(*download_service(), CancelDownload(Eq("pending3")));
  download_manager()->CancelAllPendingDownloads();

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PredictionModelDownloadManager.DownloadSucceeded",
      false, 1);
}

TEST_F(PredictionModelDownloadManagerTest, UnverifiedFileShouldDeleteTempFile) {
  base::HistogramTester histogram_tester;

  TestPredictionModelDownloadObserver observer;
  download_manager()->AddObserver(&observer);

  SetDownloadSucceeded("model",
                       PredictionModelDownloadFileStatus::kUnverifiedFile);
  RunUntilIdle();

  EXPECT_FALSE(observer.last_ready_model().has_value());
  EXPECT_TRUE(HasPathBeenDeleted(GetFilePathForDownloadFileStatus(
      PredictionModelDownloadFileStatus::kUnverifiedFile)));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PredictionModelDownloadManager."
      "DownloadStatus",
      PredictionModelDownloadStatus::kFailedCrxVerification, 1);
}

TEST_F(PredictionModelDownloadManagerTest,
       VerifiedCrxWithInvalidPublisherShouldDeleteTempFile) {
  base::HistogramTester histogram_tester;

  TestPredictionModelDownloadObserver observer;
  download_manager()->AddObserver(&observer);

  SetDownloadSucceeded(
      "model",
      PredictionModelDownloadFileStatus::kVerifiedCrxWithInvalidPublisher);
  RunUntilIdle();

  EXPECT_FALSE(observer.last_ready_model().has_value());
  EXPECT_TRUE(HasPathBeenDeleted(GetFilePathForDownloadFileStatus(
      PredictionModelDownloadFileStatus::kVerifiedCrxWithInvalidPublisher)));

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PredictionModelDownloadManager."
      "DownloadStatus",
      PredictionModelDownloadStatus::kFailedCrxInvalidPublisher, 1);
}

TEST_F(PredictionModelDownloadManagerTest,
       VerifiedCrxWithNoFilesShouldDeleteTempFile) {
  base::HistogramTester histogram_tester;

  TestPredictionModelDownloadObserver observer;
  download_manager()->AddObserver(&observer);

  SetDownloadSucceeded(
      "model", PredictionModelDownloadFileStatus::kVerifiedCrxWithNoFiles);
  RunUntilIdle();

  EXPECT_FALSE(observer.last_ready_model().has_value());
  EXPECT_TRUE(HasPathBeenDeleted(GetFilePathForDownloadFileStatus(
      PredictionModelDownloadFileStatus::kVerifiedCrxWithNoFiles)));

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PredictionModelDownloadManager."
      "DownloadStatus",
      PredictionModelDownloadStatus::kFailedModelInfoFileRead, 1);
}

TEST_F(PredictionModelDownloadManagerTest,
       VerifiedCrxWithBadModelInfoFileShouldDeleteTempFile) {
  base::HistogramTester histogram_tester;

  TestPredictionModelDownloadObserver observer;
  download_manager()->AddObserver(&observer);
  TurnOffDownloadVerification();

  SetDownloadSucceeded(
      "model",
      PredictionModelDownloadFileStatus::kVerifiedCrxWithBadModelInfoFile);
  RunUntilIdle();

  EXPECT_FALSE(observer.last_ready_model().has_value());
  EXPECT_TRUE(HasPathBeenDeleted(GetFilePathForDownloadFileStatus(
      PredictionModelDownloadFileStatus::kVerifiedCrxWithBadModelInfoFile)));

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PredictionModelDownloadManager."
      "DownloadStatus",
      PredictionModelDownloadStatus::kFailedModelInfoParsing, 1);
}

TEST_F(PredictionModelDownloadManagerTest,
       VerifiedCrxWithInvalidModelInfoShouldDeleteTempFile) {
  base::HistogramTester histogram_tester;

  TestPredictionModelDownloadObserver observer;
  download_manager()->AddObserver(&observer);
  TurnOffDownloadVerification();

  SetDownloadSucceeded(
      "model",
      PredictionModelDownloadFileStatus::kVerifiedCrxWithInvalidModelInfo);
  RunUntilIdle();

  EXPECT_FALSE(observer.last_ready_model().has_value());
  EXPECT_TRUE(HasPathBeenDeleted(GetFilePathForDownloadFileStatus(
      PredictionModelDownloadFileStatus::kVerifiedCrxWithInvalidModelInfo)));

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PredictionModelDownloadManager."
      "DownloadStatus",
      PredictionModelDownloadStatus::kFailedModelInfoInvalid, 1);
}

TEST_F(PredictionModelDownloadManagerTest,
       VerifiedCrxWithValidModelInfoFileButNoModelFileShouldDeleteTempFile) {
  base::HistogramTester histogram_tester;

  TestPredictionModelDownloadObserver observer;
  download_manager()->AddObserver(&observer);
  TurnOffDownloadVerification();

  SetDownloadSucceeded("model", PredictionModelDownloadFileStatus::
                                    kVerfiedCrxWithValidModelInfoNoModelFile);
  RunUntilIdle();

  EXPECT_FALSE(observer.last_ready_model().has_value());
  EXPECT_TRUE(HasPathBeenDeleted(GetFilePathForDownloadFileStatus(
      PredictionModelDownloadFileStatus::
          kVerfiedCrxWithValidModelInfoNoModelFile)));

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PredictionModelDownloadManager."
      "DownloadStatus",
      PredictionModelDownloadStatus::kFailedModelFileNotFound, 1);
}

TEST_F(
    PredictionModelDownloadManagerTest,
    VerifiedCrxWithGoodModelFilesShouldDeleteDownloadFileButHaveContentExtracted) {
  base::HistogramTester histogram_tester;

  TestPredictionModelDownloadObserver observer;
  download_manager()->AddObserver(&observer);
  TurnOffDownloadVerification();

  SetDownloadSucceeded(
      "modelfile",
      PredictionModelDownloadFileStatus::kVerifiedCrxWithGoodModelFiles);
  RunUntilIdle();

  ASSERT_TRUE(observer.last_ready_model().has_value());
  EXPECT_EQ(observer.last_ready_model()->model_info().optimization_target(),
            proto::OptimizationTarget::OPTIMIZATION_TARGET_PAINFUL_PAGE_LOAD);
  EXPECT_EQ(observer.last_ready_model()->model_info().version(), 123);
  // Make sure that there is a file path is written to the model file.
  EXPECT_EQ(StringToFilePath(
                observer.last_ready_model().value().model().download_url())
                .value()
                .DirName()
                .DirName(),
            models_dir());
  EXPECT_EQ(StringToFilePath(
                observer.last_ready_model().value().model().download_url())
                .value()
                .BaseName()
                .value(),
            FILE_PATH_LITERAL("model.tflite"));
  // Downloaded file should still be deleted.
  EXPECT_TRUE(HasPathBeenDeleted(GetFilePathForDownloadFileStatus(
      PredictionModelDownloadFileStatus::kVerifiedCrxWithGoodModelFiles)));

  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PredictionModelDownloadManager."
      "DownloadStatus",
      PredictionModelDownloadStatus::kSuccess, 1);
}

TEST_F(PredictionModelDownloadManagerTest,
       VerifiedCrxWithAdditionalModelFiles) {
  base::HistogramTester histogram_tester;

  TestPredictionModelDownloadObserver observer;
  download_manager()->AddObserver(&observer);
  TurnOffDownloadVerification();

  SetDownloadSucceeded(
      "modelfile",
      PredictionModelDownloadFileStatus::kVerifiedCrxWithAdditionalFiles);
  RunUntilIdle();

  ASSERT_TRUE(observer.last_ready_model().has_value());
  auto model = *observer.last_ready_model();
  EXPECT_EQ(model.model_info().optimization_target(),
            proto::OptimizationTarget::OPTIMIZATION_TARGET_PAINFUL_PAGE_LOAD);
  EXPECT_EQ(model.model_info().version(), 123);

  // Model file and additional file should be absolute paths.
  auto model_path = *StringToFilePath(model.model().download_url());
  EXPECT_EQ(model_path.DirName().DirName(), models_dir());
  EXPECT_EQ(model_path.BaseName().value(), FILE_PATH_LITERAL("model.tflite"));
  EXPECT_TRUE(model_path.IsAbsolute());
  std::string file_contents;
  EXPECT_TRUE(base::ReadFileToString(model_path, &file_contents));
  EXPECT_EQ("model", file_contents);

  EXPECT_EQ(1, model.model_info().additional_files_size());
  auto additional_filepath =
      *StringToFilePath(model.model_info().additional_files(0).file_path());
  EXPECT_EQ(additional_filepath.BaseName().value(),
            FILE_PATH_LITERAL("additional.txt"));
  EXPECT_TRUE(base::ReadFileToString(additional_filepath, &file_contents));
  EXPECT_EQ("additional", file_contents);

  // The saved model info file should have relative paths.
  auto model_info = *ParseModelInfoFromFile(
      model_path.DirName().Append(GetBaseFileNameForModelInfo()));
  EXPECT_EQ(1, model_info.additional_files_size());
  EXPECT_EQ("additional.txt", model_info.additional_files(0).file_path());

  // Downloaded file should still be deleted.
  EXPECT_TRUE(HasPathBeenDeleted(GetFilePathForDownloadFileStatus(
      PredictionModelDownloadFileStatus::kVerifiedCrxWithAdditionalFiles)));
  histogram_tester.ExpectUniqueSample(
      "OptimizationGuide.PredictionModelDownloadManager."
      "DownloadStatus",
      PredictionModelDownloadStatus::kSuccess, 1);
}

}  // namespace optimization_guide
