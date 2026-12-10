// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/activity_reporter/configurator.h"

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/scoped_observation.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/default_clock.h"
#include "base/values.h"
#include "base/version.h"
#include "base/version_info/channel.h"
#include "build/branding_buildflags.h"
#include "components/activity_reporter/activity_reporter.h"
#include "components/activity_reporter/activity_reporter_for_testing.h"
#include "components/activity_reporter/constants.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/testing_pref_service.h"
#include "components/prefs/testing_pref_store.h"
#include "components/update_client/configurator.h"
#include "components/update_client/crx_update_item.h"
#include "components/update_client/network.h"
#include "components/update_client/persisted_data.h"
#include "components/update_client/ping_manager.h"
#include "components/update_client/protocol_parser.h"
#include "components/update_client/update_checker.h"
#include "components/update_client/update_client.h"
#include "components/update_client/update_client_errors.h"
#include "components/update_client/update_client_internal.h"
#include "components/update_client/update_engine.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace activity_reporter {

namespace {

using ::testing::UnorderedElementsAre;

// An app id other than `kChromeActivityId`.
constexpr char kOtherAppId[] = "other_app";

// Fake `UpdateChecker` that answers every update check with an offered update
// containing all supported pipeline operations for `kChromeActivityId`.
class OfferedUpdateChecker final : public update_client::UpdateChecker {
 public:
  OfferedUpdateChecker() = default;
  OfferedUpdateChecker(const OfferedUpdateChecker&) = delete;
  OfferedUpdateChecker& operator=(const OfferedUpdateChecker&) = delete;
  ~OfferedUpdateChecker() override = default;

  // update_client::UpdateChecker:
  void CheckForUpdates(
      scoped_refptr<update_client::UpdateContext> update_context,
      const base::flat_map<std::string, std::string>& additional_attributes,
      UpdateCheckCallback update_check_callback) override;
};

void OfferedUpdateChecker::CheckForUpdates(
    scoped_refptr<update_client::UpdateContext> /*update_context*/,
    const base::flat_map<std::string, std::string>& /*additional_attributes*/,
    UpdateCheckCallback update_check_callback) {
  update_client::ProtocolParser::Pipeline pipeline = {
      .pipeline_id = "test_pipeline",
      .operations =
          {
              {.type = "download",
               .sha256_out = std::string(64, 'a'),
               .size = 1024,
               .urls = {GURL("https://example.test/update.crx")}},
              {.type = "puff",
               .sha256_out = std::string(64, 'b'),
               .sha256_previous = std::string(64, '0')},
              {.type = "xz"},
              {.type = "zucc",
               .sha256_out = std::string(64, 'c'),
               .sha256_previous = std::string(64, '0')},
              {.type = "crx3", .sha256_in = std::string(64, 'd')},
              {.type = "run", .path = "action.exe"},
          },
  };

  update_client::ProtocolParser::App app = {
      .app_id = std::string(kChromeActivityId),
      .status = "ok",
      .nextversion = base::Version("9999.0"),
  };
  app.pipelines.push_back(std::move(pipeline));

  update_client::ProtocolParser::Results results;
  results.apps.push_back(std::move(app));

  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(std::move(update_check_callback), std::move(results),
                     update_client::ErrorCategory::kNone, /*error=*/0,
                     /*retry_after_sec=*/0));
}

// Fake `PingManager` that completes pings without network access.
class NoOpPingManager final : public update_client::PingManager {
 public:
  NoOpPingManager(scoped_refptr<update_client::Configurator> config,
                  base::OnceClosure on_ping_sent)
      : update_client::PingManager(std::move(config)),
        on_ping_sent_(std::move(on_ping_sent)) {}
  NoOpPingManager(const NoOpPingManager&) = delete;
  NoOpPingManager& operator=(const NoOpPingManager&) = delete;

  // update_client::PingManager:
  void SendPing(const std::string& /*session_id*/,
                const update_client::CrxComponent& /*component*/,
                std::vector<base::DictValue> /*events*/,
                base::OnceClosure callback) override {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, std::move(callback));
    if (on_ping_sent_) {
      std::move(on_ping_sent_).Run();
    }
  }

 private:
  ~NoOpPingManager() override = default;

  base::OnceClosure on_ping_sent_;
};

// Observer that records the latest `CrxUpdateItem` event from `UpdateClient`.
class RecordingObserver final : public update_client::UpdateClient::Observer {
 public:
  RecordingObserver() = default;
  RecordingObserver(const RecordingObserver&) = delete;
  RecordingObserver& operator=(const RecordingObserver&) = delete;
  ~RecordingObserver() override = default;

  // update_client::UpdateClient::Observer:
  void OnEvent(const update_client::CrxUpdateItem& item) override {
    last_item_ = item;
  }

  const std::optional<update_client::CrxUpdateItem>& last_item() const {
    return last_item_;
  }

 private:
  std::optional<update_client::CrxUpdateItem> last_item_;
};

}  // namespace

class ActivityReporterConfiguratorTest : public testing::Test {
 protected:
  ActivityReporterConfiguratorTest() {
    update_client::RegisterPrefs(pref_service_.registry());
    configurator_ = base::MakeRefCounted<ActivityReporterConfigurator>(
        base::BindRepeating([](PrefService* prefs) { return prefs; },
                            &pref_service_),
        /*network_fetcher_factory=*/nullptr,
        base::BindRepeating([] { return version_info::Channel::UNKNOWN; }),
        /*per_user_install=*/false);
  }

  update_client::PersistedData* persisted_data() {
    return configurator_->GetPersistedData();
  }

  base::test::TaskEnvironment task_environment_;
  TestingPrefServiceSimple pref_service_;
  scoped_refptr<ActivityReporterConfigurator> configurator_;
};

TEST_F(ActivityReporterConfiguratorTest, ReportsRequestedAppsActive) {
  base::test::TestFuture<const std::set<std::string>&> active_ids;
  persisted_data()->GetActiveBits({std::string(kChromeActivityId), kOtherAppId},
                                  active_ids.GetCallback());
  EXPECT_THAT(active_ids.Get(),
              UnorderedElementsAre(kChromeActivityId, kOtherAppId));
}

TEST_F(ActivityReporterConfiguratorTest, WritesDateLastActiveOfRequestedApp) {
  base::test::TestFuture<void> done;
  persisted_data()->SetDateLastData({kOtherAppId}, 7100, done.GetCallback());
  ASSERT_TRUE(done.Wait());
  EXPECT_EQ(persisted_data()->GetDateLastActive(kOtherAppId), 7100);
}

#if BUILDFLAG(CHROME_FOR_TESTING)
TEST_F(ActivityReporterConfiguratorTest, RequiresNoComponents) {
  EXPECT_TRUE(configurator_->GetRequiredComponents().empty());
}
#endif

TEST_F(ActivityReporterConfiguratorTest,
       OfferedUpdateEndsAsUpdateDisabledWithoutCrashing) {
  base::test::TestFuture<void> ping_sent;
  auto client = base::MakeRefCounted<update_client::UpdateClientImpl>(
      configurator_,
      base::MakeRefCounted<NoOpPingManager>(configurator_,
                                            ping_sent.GetCallback()),
      base::BindRepeating([](scoped_refptr<update_client::Configurator>)
                              -> std::unique_ptr<update_client::UpdateChecker> {
        return std::make_unique<OfferedUpdateChecker>();
      }));
  RecordingObserver observer;
  base::ScopedObservation<update_client::UpdateClient,
                          update_client::UpdateClient::Observer>
      observation(&observer);
  observation.Observe(client.get());

  base::HistogramTester histogram_tester;
  std::unique_ptr<ActivityReporter> reporter = CreateActivityReporterForTesting(
      base::BindRepeating([](PrefService* prefs) { return prefs; },
                          &pref_service_),
      client,
      base::BindRepeating([] { return version_info::Channel::UNKNOWN; }),
      base::BindRepeating([] { return std::string("TEST"); }),
      /*custom_tab_in_foreground_provider=*/base::NullCallback(),
      base::DoNothing(), base::DefaultClock::GetInstance());

  reporter->ReportActive();
  ASSERT_FALSE(pref_service_.user_prefs_store()->committed());
  ASSERT_TRUE(ping_sent.Wait());
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return pref_service_.user_prefs_store()->committed(); }));

  const std::optional<update_client::CrxUpdateItem>& last_item =
      observer.last_item();
  ASSERT_TRUE(last_item.has_value());
  EXPECT_EQ(last_item->state, update_client::ComponentState::kUpdateError);
  EXPECT_EQ(last_item->error_category, update_client::ErrorCategory::kService);
  EXPECT_EQ(last_item->error_code,
            std::to_underlying(update_client::ServiceError::UPDATE_DISABLED));

  reporter.reset();
  histogram_tester.ExpectUniqueSample("ActivityReporter.IncompleteReports", 0,
                                      1);
}

}  // namespace activity_reporter
