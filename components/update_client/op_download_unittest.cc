// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/update_client/op_download.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <utility>
#include <vector>

#include "base/check_deref.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/values.h"
#include "components/prefs/testing_pref_service.h"
#include "components/update_client/cancellation.h"
#include "components/update_client/crx_downloader.h"
#include "components/update_client/crx_downloader_factory.h"
#include "components/update_client/persisted_data.h"
#include "components/update_client/test_configurator.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/update_engine.h"
#include "crypto/hash.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace update_client {

namespace {

// The outcome of one downloader in a fake chain: the content it produces on
// success or the error it fails with, and the metrics it reports.
struct FakeDownloadStep {
  base::expected<std::string, int> result;
  CrxDownloader::DownloadMetrics metrics;
};

class FakeDownloader : public CrxDownloader {
 public:
  // `recorded_expected_size` must be non-null and outlive `this`.
  FakeDownloader(scoped_refptr<CrxDownloader> successor,
                 const base::FilePath& dest,
                 const FakeDownloadStep& step,
                 std::optional<CancelMode>* cancelled_mode,
                 std::optional<int64_t>* recorded_expected_size)
      : CrxDownloader(std::move(successor)),
        dest_(dest),
        step_(step),
        cancelled_mode_(cancelled_mode),
        recorded_expected_size_(CHECK_DEREF(recorded_expected_size)) {}

  CancelCallback DoStartDownload(const GURL& url) override {
    *recorded_expected_size_ = expected_size();
    if (step_.result.has_value()) {
      base::WriteFile(dest_, step_.result.value());
      OnDownloadComplete(true, {.response = dest_}, step_.metrics);
    } else if (step_.result.error() ==
               std::to_underlying(CrxDownloaderError::CANCELLED)) {
      return base::BindOnce(&FakeDownloader::Cancel, this);
    } else {
      // A failure which is not handled falls through to the next url, or to
      // the successor in the chain, if any.
      OnDownloadComplete(false, {.error = step_.result.error()}, step_.metrics);
    }
    return base::DoNothing();
  }

 protected:
  ~FakeDownloader() override = default;

 private:
  void Cancel(CancelMode mode) {
    *cancelled_mode_ = mode;
    OnDownloadComplete(true, Result{.error = step_.result.error()},
                       step_.metrics);
  }

  const base::FilePath dest_;
  const FakeDownloadStep step_;
  raw_ptr<std::optional<CancelMode>> cancelled_mode_;
  const raw_ref<std::optional<int64_t>> recorded_expected_size_;
};

// Builds a chain of fake downloaders, one per step, in the order given.
class FakeFactory : public CrxDownloaderFactory {
 public:
  // `recorded_expected_size` must be non-null and outlive `this` and any
  // downloaders it creates.
  FakeFactory(const base::FilePath& dest,
              std::vector<FakeDownloadStep> steps,
              std::string expected_app_id,
              bool expected_allow_updates_on_metered_connection,
              std::optional<CancelMode>* cancelled_mode,
              std::optional<int64_t>* recorded_expected_size)
      : dest_(dest),
        steps_(std::move(steps)),
        expected_app_id_(std::move(expected_app_id)),
        expected_allow_updates_on_metered_connection_(
            expected_allow_updates_on_metered_connection),
        cancelled_mode_(cancelled_mode),
        recorded_expected_size_(CHECK_DEREF(recorded_expected_size)) {}

  scoped_refptr<CrxDownloader> MakeCrxDownloader(
      const std::string& app_id,
      const std::string& prod_id,
      bool background_download_enabled,
      bool allow_updates_on_metered_connection) const override {
    EXPECT_EQ(app_id, expected_app_id_);
    EXPECT_EQ(allow_updates_on_metered_connection,
              expected_allow_updates_on_metered_connection_);
    scoped_refptr<CrxDownloader> downloader;
    for (const FakeDownloadStep& step : std::views::reverse(steps_)) {
      downloader = base::MakeRefCounted<FakeDownloader>(
          std::move(downloader), dest_, step, cancelled_mode_,
          &*recorded_expected_size_);
    }
    return downloader;
  }

 protected:
  ~FakeFactory() override = default;

 private:
  const base::FilePath dest_;
  const std::vector<FakeDownloadStep> steps_;
  const std::string expected_app_id_;
  const bool expected_allow_updates_on_metered_connection_;
  raw_ptr<std::optional<CancelMode>> cancelled_mode_;
  const raw_ref<std::optional<int64_t>> recorded_expected_size_;
};

}  // namespace

class OpDownloadTest : public testing::Test {
 public:
  OpDownloadTest() { RegisterPersistedDataPrefs(pref_->registry()); }

  // Overrides from testing::Test.
  void SetUp() override { ASSERT_TRUE(temp_dir_.CreateUniqueTempDir()); }

  scoped_refptr<TestConfigurator> MakeConfigurator(
      base::expected<std::string, int> result,
      const CrxDownloader::DownloadMetrics& metrics,
      bool expected_allow_updates_on_metered_connection = true) {
    return MakeConfigurator({{.result = std::move(result), .metrics = metrics}},
                            expected_allow_updates_on_metered_connection);
  }

  scoped_refptr<TestConfigurator> MakeConfigurator(
      std::vector<FakeDownloadStep> steps,
      bool expected_allow_updates_on_metered_connection = true) {
    scoped_refptr<TestConfigurator> config =
        base::MakeRefCounted<TestConfigurator>(pref_.get());
    config->SetCrxDownloaderFactory(base::MakeRefCounted<FakeFactory>(
        temp_dir_.GetPath().Append(FILE_PATH_LITERAL("OpDownloadTest_File")),
        std::move(steps), "appid", expected_allow_updates_on_metered_connection,
        &cancelled_mode_, &recorded_expected_size_));
    return config;
  }

  CrxDownloader::ProgressCallback MakeProgressCallback() {
    return base::DoNothing();
  }

  base::RepeatingCallback<void(base::DictValue)> MakePingCallback() {
    return base::BindLambdaForTesting(
        [&](base::DictValue ping) { pings_.push_back(std::move(ping)); });
  }

  base::OnceCallback<void(base::expected<base::FilePath, CategorizedError>)>
  MakeDoneCallback() {
    return base::BindLambdaForTesting(
        [&](base::expected<base::FilePath, CategorizedError> outcome) {
          outcome_ = outcome;
          runloop_.Quit();
        });
  }

  void Download(scoped_refptr<Configurator> config,
                int64_t length,
                const std::string& hash,
                bool allow_updates_on_metered_connection = true) {
    DownloadOperation(
        config, "appid",
        /*is_foreground=*/false, allow_updates_on_metered_connection,
        {GURL("http://localhost:111")}, length, hash, MakePingCallback(),
        base::DoNothing(), MakeProgressCallback(), {}, MakeDoneCallback());
    runloop_.Run();
  }

  std::optional<CancelMode> cancelled_mode_;
  std::optional<int64_t> recorded_expected_size_;
  base::test::TaskEnvironment task_environment_;
  std::unique_ptr<TestingPrefServiceSimple> pref_ =
      std::make_unique<TestingPrefServiceSimple>();
  base::ScopedTempDir temp_dir_;
  base::RunLoop runloop_;

  std::vector<base::DictValue> pings_;
  base::expected<base::FilePath, CategorizedError> outcome_;
};

TEST_F(OpDownloadTest, DownloadSuccess) {
  base::HistogramTester histograms;
  const std::string data = "data";
  Download(
      MakeConfigurator(
          data, {.url = GURL("http://test"),
                 .downloader =
                     CrxDownloader::DownloadMetrics::Downloader::kUrlFetcher,
                 .error = 0,
                 .extra_code1 = 34,
                 .downloaded_bytes = 56,
                 .total_bytes = 78,
                 .download_time_ms = 90}),
      data.length(), base::HexEncode(crypto::hash::Sha256(data)));
  EXPECT_TRUE(outcome_.has_value());
  ASSERT_EQ(pings_.size(), 1u);
  EXPECT_EQ(pings_[0].FindInt("eventtype"), 14);
  EXPECT_EQ(pings_[0].FindInt("eventresult"), 1);
  EXPECT_EQ(pings_[0].Find("errorcode"), nullptr);
  EXPECT_EQ(pings_[0].FindInt("extracode1"), 34);
  EXPECT_EQ(pings_[0].FindDouble("downloaded"), 56);
  EXPECT_EQ(pings_[0].FindDouble("total"), 78);
  EXPECT_EQ(pings_[0].FindDouble("download_time_ms"), 90);
  EXPECT_EQ(CHECK_DEREF(pings_[0].FindString("downloader")), "direct");

  histograms.ExpectUniqueSample("UpdateClient.CrxDownloader.UrlFetcher.Result",
                                true, 1);
  histograms.ExpectUniqueTimeSample(
      "UpdateClient.CrxDownloader.UrlFetcher.DownloadTime",
      base::Milliseconds(90), 1);
  histograms.ExpectTotalCount(
      "UpdateClient.CrxDownloader.UrlFetcher.FailureTime", 0);
  histograms.ExpectUniqueSample(
      "UpdateClient.CrxDownloader.FinalDownloader",
      CrxDownloader::DownloadMetrics::Downloader::kUrlFetcher, 1);
  histograms.ExpectUniqueTimeSample("UpdateClient.DownloadTime2",
                                    base::Milliseconds(90), 1);
}

TEST_F(OpDownloadTest, DownloadFailure) {
  base::HistogramTester histograms;
  const std::string data = "data";
  Download(MakeConfigurator(
               base::unexpected(404),
               {.url = GURL("http://test"),
                .downloader =
                    CrxDownloader::DownloadMetrics::Downloader::kUrlFetcher,
                .error = 404,
                .extra_code1 = 34,
                .downloaded_bytes = 56,
                .total_bytes = 78,
                .download_time_ms = 90}),
           data.length(), base::HexEncode(crypto::hash::Sha256(data)));
  EXPECT_FALSE(outcome_.has_value());
  ASSERT_EQ(pings_.size(), 1u);
  EXPECT_EQ(pings_[0].FindInt("eventtype"), 14);
  EXPECT_EQ(pings_[0].FindInt("eventresult"), 0);
  EXPECT_EQ(pings_[0].FindInt("errorcode"), 404);
  EXPECT_EQ(pings_[0].FindInt("extracode1"), 34);
  EXPECT_EQ(pings_[0].FindDouble("downloaded"), 56);
  EXPECT_EQ(pings_[0].FindDouble("total"), 78);
  EXPECT_EQ(pings_[0].FindDouble("download_time_ms"), 90);
  EXPECT_EQ(CHECK_DEREF(pings_[0].FindString("downloader")), "direct");

  histograms.ExpectUniqueSample("UpdateClient.CrxDownloader.UrlFetcher.Result",
                                false, 1);
  histograms.ExpectTotalCount(
      "UpdateClient.CrxDownloader.UrlFetcher.DownloadTime", 0);
  histograms.ExpectUniqueTimeSample(
      "UpdateClient.CrxDownloader.UrlFetcher.FailureTime",
      base::Milliseconds(90), 1);
  histograms.ExpectUniqueSample(
      "UpdateClient.CrxDownloader.FinalDownloader",
      CrxDownloader::DownloadMetrics::Downloader::kNone, 1);
  histograms.ExpectTotalCount("UpdateClient.DownloadTime2", 0);
}

// A chain where the first downloader fails and the second one succeeds, as
// when Delivery Optimization is unavailable and BITS takes over: both attempts
// are reported, and the final downloader is the one which succeeded.
TEST_F(OpDownloadTest, DownloadFallsThroughChain) {
  base::HistogramTester histograms;
  const std::string data = "data";
  constexpr int kClassNotRegistered = static_cast<int>(0x80040154);
  Download(
      MakeConfigurator(
          {{.result = base::unexpected(kClassNotRegistered),
            .metrics = {.url = GURL("http://test"),
                        .downloader = CrxDownloader::DownloadMetrics::
                            Downloader::kDeliveryOptimization,
                        .error = kClassNotRegistered,
                        .download_time_ms = 10}},
           {.result = data,
            .metrics = {.url = GURL("http://test"),
                        .downloader =
                            CrxDownloader::DownloadMetrics::Downloader::kBits,
                        .error = 0,
                        .downloaded_bytes = 4,
                        .total_bytes = 4,
                        .download_time_ms = 20}}}),
      data.length(), base::HexEncode(crypto::hash::Sha256(data)));
  EXPECT_TRUE(outcome_.has_value());
  ASSERT_EQ(pings_.size(), 2u);
  EXPECT_EQ(CHECK_DEREF(pings_[0].FindString("downloader")),
            "delivery_optimization");
  EXPECT_EQ(pings_[0].FindInt("eventresult"), 0);
  EXPECT_EQ(pings_[0].FindInt("errorcode"), kClassNotRegistered);
  EXPECT_EQ(CHECK_DEREF(pings_[1].FindString("downloader")), "bits");
  EXPECT_EQ(pings_[1].FindInt("eventresult"), 1);

  histograms.ExpectUniqueSample(
      "UpdateClient.CrxDownloader.DeliveryOptimization.Result", false, 1);
  histograms.ExpectUniqueSample(
      "UpdateClient.CrxDownloader.DeliveryOptimization.Error",
      kClassNotRegistered, 1);
  histograms.ExpectTotalCount(
      "UpdateClient.CrxDownloader.DeliveryOptimization.DownloadTime", 0);
  histograms.ExpectUniqueTimeSample(
      "UpdateClient.CrxDownloader.DeliveryOptimization.FailureTime",
      base::Milliseconds(10), 1);
  histograms.ExpectUniqueSample("UpdateClient.CrxDownloader.Bits.Result", true,
                                1);
  histograms.ExpectTotalCount("UpdateClient.CrxDownloader.Bits.Error", 0);
  histograms.ExpectUniqueTimeSample(
      "UpdateClient.CrxDownloader.Bits.DownloadTime", base::Milliseconds(20),
      1);
  histograms.ExpectTotalCount("UpdateClient.CrxDownloader.Bits.FailureTime", 0);
  histograms.ExpectUniqueSample(
      "UpdateClient.CrxDownloader.FinalDownloader",
      CrxDownloader::DownloadMetrics::Downloader::kBits, 1);
  histograms.ExpectUniqueTimeSample("UpdateClient.DownloadTime2",
                                    base::Milliseconds(20), 1);
}

TEST_F(OpDownloadTest, DownloadCancelled) {
  base::HistogramTester histograms;
  const std::string data = "data";
  constexpr int kCancelled = std::to_underlying(CrxDownloaderError::CANCELLED);
  CancelCallback cancel = DownloadOperation(
      MakeConfigurator(
          base::unexpected(kCancelled),
          {.url = GURL("http://test"),
           .downloader =
               CrxDownloader::DownloadMetrics::Downloader::kUrlFetcher,
           .error = kCancelled,
           .downloaded_bytes = 12,
           .total_bytes = 78,
           .download_time_ms = 90}),
      "appid", /*is_foreground=*/false,
      /*allow_updates_on_metered_connection=*/true,
      {GURL("http://localhost:111")}, data.length(),
      base::HexEncode(crypto::hash::Sha256(data)), MakePingCallback(),
      base::DoNothing(), MakeProgressCallback(), {}, MakeDoneCallback());
  std::move(cancel).Run(CancelMode::kKeepPartialDownload);
  runloop_.Run();

  EXPECT_EQ(cancelled_mode_, CancelMode::kKeepPartialDownload);
  ASSERT_FALSE(outcome_.has_value());
  EXPECT_EQ(outcome_.error().category, ErrorCategory::kService);
  EXPECT_EQ(outcome_.error().code, std::to_underlying(ServiceError::CANCELLED));
  ASSERT_EQ(pings_.size(), 1u);
  EXPECT_EQ(pings_[0].FindInt("eventresult"), 0);
  EXPECT_EQ(pings_[0].FindInt("errorcode"), kCancelled);

  histograms.ExpectTotalCount("UpdateClient.CrxDownloader.UrlFetcher.Result",
                              0);
  histograms.ExpectTotalCount(
      "UpdateClient.CrxDownloader.UrlFetcher.FailureTime", 0);
  histograms.ExpectTotalCount("UpdateClient.CrxDownloader.FinalDownloader", 0);
  histograms.ExpectTotalCount("UpdateClient.DownloadTime2", 0);
}

TEST_F(OpDownloadTest, ForwardsAllowUpdatesOnMeteredConnectionFalse) {
  const std::string data = "data";
  Download(MakeConfigurator(
               data,
               {.url = GURL("http://test"),
                .downloader =
                    CrxDownloader::DownloadMetrics::Downloader::kUrlFetcher,
                .error = 0,
                .downloaded_bytes = 4,
                .total_bytes = 4,
                .download_time_ms = 10},
               /*expected_allow_updates_on_metered_connection=*/false),
           data.length(), base::HexEncode(crypto::hash::Sha256(data)),
           /*allow_updates_on_metered_connection=*/false);
  EXPECT_TRUE(outcome_.has_value());
}

TEST_F(OpDownloadTest, ForwardsExpectedSize) {
  const std::string data = "data";
  Download(
      MakeConfigurator(
          data, {.url = GURL("http://test"),
                 .downloader =
                     CrxDownloader::DownloadMetrics::Downloader::kUrlFetcher,
                 .error = 0,
                 .downloaded_bytes = 4,
                 .total_bytes = 4,
                 .download_time_ms = 10}),
      data.length(), base::HexEncode(crypto::hash::Sha256(data)));
  ASSERT_TRUE(outcome_.has_value());
  EXPECT_EQ(recorded_expected_size_, static_cast<int64_t>(data.length()));
}

TEST_F(OpDownloadTest, MeteredConnectionBlocksDisallowedDownload) {
  base::HistogramTester histograms;
  const std::string data = "data";
  scoped_refptr<TestConfigurator> config = MakeConfigurator(
      data,
      {.url = GURL("http://test"),
       .downloader = CrxDownloader::DownloadMetrics::Downloader::kUrlFetcher,
       .error = 0,
       .downloaded_bytes = 4,
       .total_bytes = 4,
       .download_time_ms = 10},
      /*expected_allow_updates_on_metered_connection=*/false);
  config->SetIsNetworkConnectionMetered(true);

  bool saw_downloading = false;
  DownloadOperation(config, "appid", /*is_foreground=*/false,
                    /*allow_updates_on_metered_connection=*/false,
                    {GURL("http://localhost:111")}, data.length(),
                    base::HexEncode(crypto::hash::Sha256(data)),
                    MakePingCallback(),
                    base::BindLambdaForTesting([&](ComponentState state) {
                      if (state == ComponentState::kDownloading) {
                        saw_downloading = true;
                      }
                    }),
                    MakeProgressCallback(), {}, MakeDoneCallback());
  runloop_.Run();

  EXPECT_FALSE(saw_downloading);
  ASSERT_FALSE(outcome_.has_value());
  EXPECT_EQ(outcome_.error().category, ErrorCategory::kService);
  EXPECT_EQ(outcome_.error().code,
            std::to_underlying(ServiceError::UPDATE_DISABLED));
  EXPECT_FALSE(recorded_expected_size_.has_value());
  EXPECT_TRUE(pings_.empty());
  histograms.ExpectTotalCount("UpdateClient.CrxDownloader.FinalDownloader", 0);
  histograms.ExpectTotalCount("UpdateClient.DownloadTime2", 0);
}

TEST_F(OpDownloadTest, MeteredConnectionAllowsPermittedDownload) {
  const std::string data = "data";
  scoped_refptr<TestConfigurator> config = MakeConfigurator(
      data,
      {.url = GURL("http://test"),
       .downloader = CrxDownloader::DownloadMetrics::Downloader::kUrlFetcher,
       .error = 0,
       .downloaded_bytes = 4,
       .total_bytes = 4,
       .download_time_ms = 10},
      /*expected_allow_updates_on_metered_connection=*/true);
  config->SetIsNetworkConnectionMetered(true);

  Download(config, data.length(), base::HexEncode(crypto::hash::Sha256(data)),
           /*allow_updates_on_metered_connection=*/true);
  EXPECT_TRUE(outcome_.has_value());
}

TEST_F(OpDownloadTest, MeteredConnectionCancelOverridesUpdateDisabled) {
  const std::string data = "data";
  scoped_refptr<TestConfigurator> config = MakeConfigurator(
      data,
      {.url = GURL("http://test"),
       .downloader = CrxDownloader::DownloadMetrics::Downloader::kUrlFetcher,
       .error = 0,
       .downloaded_bytes = 4,
       .total_bytes = 4,
       .download_time_ms = 10},
      /*expected_allow_updates_on_metered_connection=*/false);
  config->SetIsNetworkConnectionMetered(true);

  CancelCallback cancel = DownloadOperation(
      config, "appid", /*is_foreground=*/false,
      /*allow_updates_on_metered_connection=*/false,
      {GURL("http://localhost:111")}, data.length(),
      base::HexEncode(crypto::hash::Sha256(data)), MakePingCallback(),
      base::DoNothing(), MakeProgressCallback(), {}, MakeDoneCallback());
  std::move(cancel).Run(CancelMode::kDeletePartialDownload);
  runloop_.Run();

  ASSERT_FALSE(outcome_.has_value());
  EXPECT_EQ(outcome_.error().category, ErrorCategory::kService);
  EXPECT_EQ(outcome_.error().code, std::to_underlying(ServiceError::CANCELLED));
}
}  // namespace update_client
