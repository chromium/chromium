// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/new_tab_page/modules/v2/most_relevant_tab_resumption/most_relevant_tab_resumption_page_handler.h"

#include <vector>

#include "base/hash/hash.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/stringprintf.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/new_tab_page/modules/modules_constants.h"
#include "chrome/browser/new_tab_page/modules/v2/most_relevant_tab_resumption/url_visit_types.mojom.h"
#include "chrome/browser/visited_url_ranking/visited_url_ranking_service_factory.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/testing_profile.h"
#include "components/prefs/pref_service.h"
#include "components/search/ntp_features.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "components/visited_url_ranking/public/features.h"
#include "components/visited_url_ranking/public/test_support.h"
#include "components/visited_url_ranking/public/testing/mock_visited_url_ranking_service.h"
#include "components/visited_url_ranking/public/visited_url_ranking_service.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_web_contents_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using visited_url_ranking::Fetcher;
using visited_url_ranking::FetchOptions;
using visited_url_ranking::ResultStatus;
using visited_url_ranking::URLVisit;
using visited_url_ranking::URLVisitAggregate;
using visited_url_ranking::URLVisitsMetadata;
using visited_url_ranking::VisitedURLRankingService;
using visited_url_ranking::VisitedURLRankingServiceFactory;

using URLType = visited_url_ranking::URLVisitAggregate::URLType;
using testing::_;

namespace {

constexpr char kDismissedVisitsPrefName[] =
    "NewTabPage.MostRelevantTabResumption.DismissedVisits";

const base::Time timestamp_1_day_ago = base::Time::Now() - base::Days(1);

void ExpectURLTypesInFetchOptions(const FetchOptions& options,
                                  const std::set<URLType>& expected_url_types) {
  std::set<URLType> url_type_set;
  for (const auto& kv : options.result_sources) {
    url_type_set.insert(kv.first);
  }

  EXPECT_EQ(expected_url_types, url_type_set);
}

// Makes the fetch step return `count` distinct session URL visit aggregates.
void ExpectFetchVisits(
    visited_url_ranking::MockVisitedURLRankingService* mock_service,
    int count) {
  EXPECT_CALL(*mock_service, FetchURLVisitAggregates(_, _))
      .WillOnce([count](const FetchOptions& options,
                        VisitedURLRankingService::GetURLVisitAggregatesCallback
                            callback) {
        std::vector<URLVisitAggregate> url_visit_aggregates;
        url_visit_aggregates.reserve(count);
        for (int i = 0; i < count; i++) {
          url_visit_aggregates.emplace_back(
              visited_url_ranking::CreateSampleURLVisitAggregate(
                  GURL(base::StringPrintf("https://www.example.com/%d", i)),
                  1.0f, base::Time::Now() - base::Minutes(5),
                  {Fetcher::kSession}));
        }
        URLVisitsMetadata url_visits_metadata;
        std::move(callback).Run(ResultStatus::kSuccess, url_visits_metadata,
                                std::move(url_visit_aggregates));
      });
}

// Makes the ranking and decoration steps pass the fetched visits through
// unchanged.
void ExpectRankAndDecoratePassthrough(
    visited_url_ranking::MockVisitedURLRankingService* mock_service) {
  EXPECT_CALL(*mock_service, RankURLVisitAggregates(_, _, _))
      .WillOnce([](const visited_url_ranking::Config& config,
                   std::vector<URLVisitAggregate> visits,
                   VisitedURLRankingService::RankURLVisitAggregatesCallback
                       callback) {
        std::move(callback).Run(ResultStatus::kSuccess, std::move(visits));
      });
  EXPECT_CALL(*mock_service, DecorateURLVisitAggregates(_, _, _, _))
      .WillOnce([](const visited_url_ranking::Config& config,
                   visited_url_ranking::URLVisitsMetadata url_visit_metadata,
                   std::vector<URLVisitAggregate> visits,
                   VisitedURLRankingService::DecorateURLVisitAggregatesCallback
                       callback) {
        std::move(callback).Run(ResultStatus::kSuccess, std::move(visits));
      });
}

}  // namespace

class MostRelevantTabResumptionPageHandlerTest : public testing::Test {
 public:
  MostRelevantTabResumptionPageHandlerTest() = default;

  void RemoveOldDismissedTabs() { Handler()->RemoveOldDismissedTabs(); }

  void SetUp() override {
    TestingProfile::Builder builder;
    builder.AddTestingFactory(
        VisitedURLRankingServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<
              visited_url_ranking::MockVisitedURLRankingService>();
        }));
    profile_ = builder.Build();
    InitializeHandler();
  }

  void InitializeHandler() {
    web_contents_ = web_contents_factory_.CreateWebContents(profile_.get());
    handler_ = std::make_unique<MostRelevantTabResumptionPageHandler>(
        mojo::PendingReceiver<
            ntp::most_relevant_tab_resumption::mojom::PageHandler>(),
        web_contents_);
  }

  void ClearHandler() {
    handler_.reset();
    if (web_contents_) {
      content::WebContents* raw_web_contents = web_contents_.get();
      web_contents_ = nullptr;
      web_contents_factory_.DestroyWebContents(raw_web_contents);
    }
  }

  TestingProfile* profile() { return profile_.get(); }

  std::vector<ntp::most_relevant_tab_resumption::mojom::URLVisitPtr>
  RunGetURLVisits() {
    std::vector<ntp::most_relevant_tab_resumption::mojom::URLVisitPtr>
        url_visits_mojom;
    base::RunLoop wait_loop;
    handler_->GetURLVisits(base::BindOnce(
        [](base::OnceClosure stop_waiting,
           std::vector<ntp::most_relevant_tab_resumption::mojom::URLVisitPtr>*
               url_visits,
           std::vector<ntp::most_relevant_tab_resumption::mojom::URLVisitPtr>
               url_visits_arg) {
          *url_visits = std::move(url_visits_arg);
          std::move(stop_waiting).Run();
        },
        wait_loop.QuitClosure(), &url_visits_mojom));
    wait_loop.Run();
    return url_visits_mojom;
  }

  void TearDown() override {
    ClearHandler();
  }

  MostRelevantTabResumptionPageHandler* Handler() { return handler_.get(); }

 private:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  content::TestWebContentsFactory web_contents_factory_;
  raw_ptr<content::WebContents> web_contents_ = nullptr;
  std::unique_ptr<MostRelevantTabResumptionPageHandler> handler_;
};

TEST_F(MostRelevantTabResumptionPageHandlerTest, GetFakeTabs) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      {
          {ntp_features::kNtpMostRelevantTabResumptionModule,
           {{ntp_features::kNtpMostRelevantTabResumptionModuleDataParam,
             "Fake Data"}}},
      },
      {});

  auto url_visits_mojom = RunGetURLVisits();
  ASSERT_EQ(3u, url_visits_mojom.size());
  for (const auto& url_visit_mojom : url_visits_mojom) {
    ASSERT_EQ("Test Session", url_visit_mojom->session_name);
    ASSERT_EQ(GURL("https://www.google.com"), url_visit_mojom->url);
  }
}

TEST_F(MostRelevantTabResumptionPageHandlerTest, GetURLVisits_TabURLTypesOnly) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      {
          {ntp_features::kNtpMostRelevantTabResumptionModule,
           {{ntp_features::kNtpMostRelevantTabResumptionModuleDataParam,
             base::StringPrintf("%d,%d",
                                static_cast<int>(URLType::kActiveLocalTab),
                                static_cast<int>(URLType::kActiveRemoteTab))}}},
      },
      {});
  ClearHandler();
  InitializeHandler();

  visited_url_ranking::MockVisitedURLRankingService*
      mock_visited_url_ranking_service =
          static_cast<visited_url_ranking::MockVisitedURLRankingService*>(
              VisitedURLRankingServiceFactory::GetForProfile(profile()));

  EXPECT_CALL(*mock_visited_url_ranking_service, FetchURLVisitAggregates(_, _))
      .Times(1)
      .WillOnce(
          [](const FetchOptions& options,
             VisitedURLRankingService::GetURLVisitAggregatesCallback callback) {
            ExpectURLTypesInFetchOptions(
                options, {URLType::kActiveLocalTab, URLType::kActiveRemoteTab});

            std::vector<URLVisitAggregate> url_visit_aggregates = {};
            url_visit_aggregates.emplace_back(
                visited_url_ranking::CreateSampleURLVisitAggregate(
                    GURL(visited_url_ranking::kSampleSearchUrl), 1.0f,
                    base::Time::Now(), {Fetcher::kSession}));
            url_visit_aggregates.emplace_back(
                visited_url_ranking::CreateSampleURLVisitAggregate(
                    GURL(visited_url_ranking::kSampleSearchUrl), 1.0f,
                    base::Time::Now(), {Fetcher::kHistory}));
            URLVisitsMetadata url_visits_metadata;

            std::move(callback).Run(ResultStatus::kSuccess, url_visits_metadata,
                                    std::move(url_visit_aggregates));
          });

  EXPECT_CALL(*mock_visited_url_ranking_service,
              RankURLVisitAggregates(_, _, _))
      .Times(1)
      .WillOnce([](const visited_url_ranking::Config& config,
                   std::vector<URLVisitAggregate> visits,
                   VisitedURLRankingService::RankURLVisitAggregatesCallback
                       callback) {
        std::move(callback).Run(ResultStatus::kSuccess, std::move(visits));
      });

  EXPECT_CALL(*mock_visited_url_ranking_service,
              DecorateURLVisitAggregates(_, _, _, _))
      .Times(1)
      .WillOnce([](const visited_url_ranking::Config& config,
                   visited_url_ranking::URLVisitsMetadata url_visit_metadata,
                   std::vector<URLVisitAggregate> visits,
                   VisitedURLRankingService::DecorateURLVisitAggregatesCallback
                       callback) {
        std::move(callback).Run(ResultStatus::kSuccess, std::move(visits));
      });

  auto url_visits_mojom = RunGetURLVisits();
  ASSERT_EQ(2u, url_visits_mojom.size());
}

TEST_F(MostRelevantTabResumptionPageHandlerTest, GetURLVisits) {
  base::HistogramTester histogram_tester;
  visited_url_ranking::MockVisitedURLRankingService*
      mock_visited_url_ranking_service =
          static_cast<visited_url_ranking::MockVisitedURLRankingService*>(
              VisitedURLRankingServiceFactory::GetForProfile(profile()));

  EXPECT_CALL(*mock_visited_url_ranking_service, FetchURLVisitAggregates(_, _))
      .Times(1)
      .WillOnce(
          [](const FetchOptions& options,
             VisitedURLRankingService::GetURLVisitAggregatesCallback callback) {
            ExpectURLTypesInFetchOptions(
                options, {URLType::kActiveLocalTab, URLType::kActiveRemoteTab,
                          URLType::kRemoteVisit});

            std::vector<URLVisitAggregate> url_visit_aggregates = {};
            url_visit_aggregates.emplace_back(
                visited_url_ranking::CreateSampleURLVisitAggregate(
                    GURL(visited_url_ranking::kSampleSearchUrl), 1.0f,
                    base::Time::Now() - base::Minutes(5), {Fetcher::kSession}));
            url_visit_aggregates.emplace_back(
                visited_url_ranking::CreateSampleURLVisitAggregate(
                    GURL(visited_url_ranking::kSampleSearchUrl), 1.0f,
                    base::Time::Now() - base::Minutes(5), {Fetcher::kHistory}));
            URLVisitsMetadata url_visits_metadata;

            std::move(callback).Run(ResultStatus::kSuccess, url_visits_metadata,
                                    std::move(url_visit_aggregates));
          });

  EXPECT_CALL(*mock_visited_url_ranking_service,
              RankURLVisitAggregates(_, _, _))
      .Times(1)
      .WillOnce([](const visited_url_ranking::Config& config,
                   std::vector<URLVisitAggregate> visits,
                   VisitedURLRankingService::RankURLVisitAggregatesCallback
                       callback) {
        std::move(callback).Run(ResultStatus::kSuccess, std::move(visits));
      });

  EXPECT_CALL(*mock_visited_url_ranking_service,
              DecorateURLVisitAggregates(_, _, _, _))
      .Times(1)
      .WillOnce([](const visited_url_ranking::Config& config,
                   visited_url_ranking::URLVisitsMetadata url_visit_metadata,
                   std::vector<URLVisitAggregate> visits,
                   VisitedURLRankingService::DecorateURLVisitAggregatesCallback
                       callback) {
        std::move(callback).Run(ResultStatus::kSuccess, std::move(visits));
      });

  auto url_visits_mojom = RunGetURLVisits();
  ASSERT_EQ(2u, url_visits_mojom.size());
  for (const auto& url_visit_mojom : url_visits_mojom) {
    ASSERT_EQ(syncer::DeviceInfo::FormFactor::kUnknown,
              url_visit_mojom->form_factor);
    ASSERT_EQ("sample_title", url_visit_mojom->title);
    ASSERT_EQ(GURL(visited_url_ranking::kSampleSearchUrl),
              url_visit_mojom->url);
    ASSERT_GT(url_visit_mojom->relative_time.InMilliseconds(), 0);
  }

  histogram_tester.ExpectBucketCount(
      "NewTabPage.Modules.DataRequest",
      base::PersistentHash(ntp_modules::kMostRelevantTabResumptionModuleId), 1);
}

TEST_F(MostRelevantTabResumptionPageHandlerTest, DismissAndRestoreURLVisit) {
  visited_url_ranking::MockVisitedURLRankingService*
      mock_visited_url_ranking_service =
          static_cast<visited_url_ranking::MockVisitedURLRankingService*>(
              VisitedURLRankingServiceFactory::GetForProfile(profile()));

  EXPECT_CALL(*mock_visited_url_ranking_service, FetchURLVisitAggregates(_, _))
      .Times(3)
      .WillRepeatedly(
          [](const FetchOptions& options,
             VisitedURLRankingService::GetURLVisitAggregatesCallback callback) {
            std::vector<URLVisitAggregate> url_visit_aggregates = {};
            url_visit_aggregates.emplace_back(
                visited_url_ranking::CreateSampleURLVisitAggregate(
                    GURL(visited_url_ranking::kSampleSearchUrl), 1.0f,
                    timestamp_1_day_ago, {Fetcher::kSession}));
            URLVisitsMetadata url_visits_metadata;

            std::move(callback).Run(ResultStatus::kSuccess, url_visits_metadata,
                                    std::move(url_visit_aggregates));
          });

  EXPECT_CALL(*mock_visited_url_ranking_service,
              RankURLVisitAggregates(_, _, _))
      .Times(3)
      .WillRepeatedly(
          [](const visited_url_ranking::Config& config,
             std::vector<URLVisitAggregate> visits,
             VisitedURLRankingService::RankURLVisitAggregatesCallback
                 callback) {
            std::move(callback).Run(ResultStatus::kSuccess, std::move(visits));
          });

  EXPECT_CALL(*mock_visited_url_ranking_service,
              DecorateURLVisitAggregates(_, _, _, _))
      .Times(3)
      .WillRepeatedly(
          [](const visited_url_ranking::Config& config,
             visited_url_ranking::URLVisitsMetadata url_visit_metadata,
             std::vector<URLVisitAggregate> visits,
             VisitedURLRankingService::DecorateURLVisitAggregatesCallback
                 callback) {
            std::move(callback).Run(ResultStatus::kSuccess, std::move(visits));
          });

  visited_url_ranking::ScoredURLUserAction expected_action;
  EXPECT_CALL(*mock_visited_url_ranking_service, RecordAction(_, _, _))
      .Times(2)
      .WillRepeatedly(
          [&expected_action](
              visited_url_ranking::ScoredURLUserAction action,
              const std::string& visit_id,
              segmentation_platform::TrainingRequestId visit_request_id) {
            expected_action = action;
          });

  auto url_visits_mojom = RunGetURLVisits();
  ASSERT_EQ(1u, url_visits_mojom.size());
  Handler()->DismissURLVisit(mojo::Clone(url_visits_mojom[0]));
  ASSERT_EQ(visited_url_ranking::ScoredURLUserAction::kDismissed,
            expected_action);
  // Assert dismiss histogram.
  auto dismissed_url_visits_mojom = RunGetURLVisits();
  ASSERT_EQ(0u, dismissed_url_visits_mojom.size());
  Handler()->RestoreURLVisit(mojo::Clone(url_visits_mojom[0]));
  ASSERT_EQ(visited_url_ranking::ScoredURLUserAction::kSeen, expected_action);
  auto restored_url_visits_mojom = RunGetURLVisits();
  ASSERT_EQ(1u, restored_url_visits_mojom.size());
}

TEST_F(MostRelevantTabResumptionPageHandlerTest,
       DecorateURLVisitWithDisabledDecorate) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      {}, {{visited_url_ranking::features::kVisitedURLRankingDecorations}});
  visited_url_ranking::MockVisitedURLRankingService*
      mock_visited_url_ranking_service =
          static_cast<visited_url_ranking::MockVisitedURLRankingService*>(
              VisitedURLRankingServiceFactory::GetForProfile(profile()));

  EXPECT_CALL(*mock_visited_url_ranking_service, FetchURLVisitAggregates(_, _))
      .Times(1)
      .WillOnce(
          [](const FetchOptions& options,
             VisitedURLRankingService::GetURLVisitAggregatesCallback callback) {
            std::vector<URLVisitAggregate> url_visit_aggregates = {};
            url_visit_aggregates.emplace_back(
                visited_url_ranking::CreateSampleURLVisitAggregate(
                    GURL(visited_url_ranking::kSampleSearchUrl), 1.0f,
                    base::Time::Now(), {Fetcher::kSession}));
            url_visit_aggregates.emplace_back(
                visited_url_ranking::CreateSampleURLVisitAggregate(
                    GURL(visited_url_ranking::kSampleSearchUrl), 1.0f,
                    base::Time::Now() - base::Minutes(5), {Fetcher::kHistory}));
            URLVisitsMetadata url_visits_metadata;

            std::move(callback).Run(ResultStatus::kSuccess,
                                    std::move(url_visits_metadata),
                                    std::move(url_visit_aggregates));
          });

  EXPECT_CALL(*mock_visited_url_ranking_service,
              RankURLVisitAggregates(_, _, _))
      .Times(1)
      .WillOnce([](const visited_url_ranking::Config& config,
                   std::vector<URLVisitAggregate> visits,
                   VisitedURLRankingService::RankURLVisitAggregatesCallback
                       callback) {
        std::move(callback).Run(ResultStatus::kSuccess, std::move(visits));
      });

  EXPECT_CALL(*mock_visited_url_ranking_service,
              DecorateURLVisitAggregates(_, _, _, _))
      .Times(1)
      .WillOnce([](const visited_url_ranking::Config& config,
                   visited_url_ranking::URLVisitsMetadata url_visit_metadata,
                   std::vector<URLVisitAggregate> visits,
                   VisitedURLRankingService::DecorateURLVisitAggregatesCallback
                       callback) {
        std::move(callback).Run(ResultStatus::kSuccess, std::move(visits));
      });

  auto url_visits_mojom = RunGetURLVisits();
  ASSERT_EQ(2u, url_visits_mojom.size());
  ASSERT_EQ("You just visited",
            url_visits_mojom[0]->decoration->display_string);
  ASSERT_EQ(
      ntp::most_relevant_tab_resumption::mojom::DecorationType::kVisitedXAgo,
      url_visits_mojom[0]->decoration->type);
#if BUILDFLAG(IS_ANDROID)
  ASSERT_EQ("You visited 5 min ago",
            url_visits_mojom[1]->decoration->display_string);
#else
  ASSERT_EQ("You visited 5 mins ago",
            url_visits_mojom[1]->decoration->display_string);
#endif
  ASSERT_EQ(
      ntp::most_relevant_tab_resumption::mojom::DecorationType::kVisitedXAgo,
      url_visits_mojom[1]->decoration->type);
}

TEST_F(MostRelevantTabResumptionPageHandlerTest, RemoveOldDismissedTabs) {
  base::Time last_year = base::Time::Now() - base::Days(365);
  double last_year_micros = static_cast<double>(
      last_year.ToDeltaSinceWindowsEpoch().InMicroseconds());
  base::DictValue dismissed_urls_dict;
  dismissed_urls_dict.Set("http://www.google.com/", last_year_micros);
  dismissed_urls_dict.Set("http://www.google2.com/", last_year_micros);
  profile()->GetPrefs()->SetDict(kDismissedVisitsPrefName,
                                 std::move(dismissed_urls_dict));
  RemoveOldDismissedTabs();
  ASSERT_EQ(0u, dismissed_urls_dict.size());
}

TEST_F(MostRelevantTabResumptionPageHandlerTest,
       GetURLVisits_URLTitleFormatting) {
  visited_url_ranking::MockVisitedURLRankingService*
      mock_visited_url_ranking_service =
          static_cast<visited_url_ranking::MockVisitedURLRankingService*>(
              VisitedURLRankingServiceFactory::GetForProfile(profile()));

  EXPECT_CALL(*mock_visited_url_ranking_service, FetchURLVisitAggregates(_, _))
      .Times(1)
      .WillOnce(
          [](const FetchOptions& options,
             VisitedURLRankingService::GetURLVisitAggregatesCallback callback) {
            std::vector<URLVisitAggregate> url_visit_aggregates = {};

            // 1. Visit with an empty title.
            URLVisitAggregate visit1("visit_id_1");
            GURL url1("https://www.example.com/path?q=1");
            visit1.fetcher_data_map.emplace(
                Fetcher::kHistory,
                URLVisitAggregate::HistoryData(
                    visited_url_ranking::GenerateSampleAnnotatedVisit(
                        1, u"", url1, false)));
            visit1.decorations.emplace_back(
                visited_url_ranking::DecorationType::kVisitedXAgo,
                u"You visited X ago");
            url_visit_aggregates.push_back(std::move(visit1));

            // 2. Visit with a non-empty title.
            URLVisitAggregate visit2("visit_id_2");
            GURL url2("https://www.google.com/");
            visit2.fetcher_data_map.emplace(
                Fetcher::kHistory,
                URLVisitAggregate::HistoryData(
                    visited_url_ranking::GenerateSampleAnnotatedVisit(
                        2, u"Google Search Page", url2, false)));
            visit2.decorations.emplace_back(
                visited_url_ranking::DecorationType::kVisitedXAgo,
                u"You visited X ago");
            url_visit_aggregates.push_back(std::move(visit2));

            URLVisitsMetadata url_visits_metadata;
            std::move(callback).Run(ResultStatus::kSuccess,
                                    std::move(url_visits_metadata),
                                    std::move(url_visit_aggregates));
          });

  EXPECT_CALL(*mock_visited_url_ranking_service,
              RankURLVisitAggregates(_, _, _))
      .Times(1)
      .WillOnce([](const visited_url_ranking::Config& config,
                   std::vector<URLVisitAggregate> visits,
                   VisitedURLRankingService::RankURLVisitAggregatesCallback
                       callback) {
        std::move(callback).Run(ResultStatus::kSuccess, std::move(visits));
      });

  EXPECT_CALL(*mock_visited_url_ranking_service,
              DecorateURLVisitAggregates(_, _, _, _))
      .Times(1)
      .WillOnce([](const visited_url_ranking::Config& config,
                   visited_url_ranking::URLVisitsMetadata url_visit_metadata,
                   std::vector<URLVisitAggregate> visits,
                   VisitedURLRankingService::DecorateURLVisitAggregatesCallback
                       callback) {
        std::move(callback).Run(ResultStatus::kSuccess, std::move(visits));
      });

  auto url_visits_mojom = RunGetURLVisits();
  ASSERT_EQ(2u, url_visits_mojom.size());

  // First visit had an empty title, so it should fallback to the GURL spec.
  EXPECT_EQ("https://www.example.com/path?q=1", url_visits_mojom[0]->title);

  // Second visit had a non-empty title, so it should use it.
  EXPECT_EQ("Google Search Page", url_visits_mojom[1]->title);
}

// With the widget platform enabled, the visit cap is fixed and the legacy max
// visits param is ignored.
TEST_F(MostRelevantTabResumptionPageHandlerTest,
       GetURLVisits_WidgetPlatformMaxVisits) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      {
          {ntp_features::kNtpMostRelevantTabResumptionModule,
           {{ntp_features::kNtpMostRelevantTabResumptionModuleMaxVisitsParam,
             "5"}}},
          {ntp_features::kNtpWidgetPlatform, {}},
      },
      {});

  visited_url_ranking::MockVisitedURLRankingService*
      mock_visited_url_ranking_service =
          static_cast<visited_url_ranking::MockVisitedURLRankingService*>(
              VisitedURLRankingServiceFactory::GetForProfile(profile()));

  ExpectFetchVisits(mock_visited_url_ranking_service, 18);
  ExpectRankAndDecoratePassthrough(mock_visited_url_ranking_service);

  auto url_visits_mojom = RunGetURLVisits();
  ASSERT_EQ(15u, url_visits_mojom.size());
  // The highest ranked visits are the ones kept.
  EXPECT_EQ(GURL("https://www.example.com/0"), url_visits_mojom[0]->url);
  EXPECT_EQ(GURL("https://www.example.com/14"), url_visits_mojom[14]->url);
}

// With the widget platform disabled, the legacy max visits param controls the
// visit cap.
TEST_F(MostRelevantTabResumptionPageHandlerTest,
       GetURLVisits_LegacyMaxVisitsWithoutWidgetPlatform) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      {
          {ntp_features::kNtpMostRelevantTabResumptionModule,
           {{ntp_features::kNtpMostRelevantTabResumptionModuleMaxVisitsParam,
             "5"}}},
      },
      {ntp_features::kNtpWidgetPlatform});

  visited_url_ranking::MockVisitedURLRankingService*
      mock_visited_url_ranking_service =
          static_cast<visited_url_ranking::MockVisitedURLRankingService*>(
              VisitedURLRankingServiceFactory::GetForProfile(profile()));

  ExpectFetchVisits(mock_visited_url_ranking_service, 18);
  ExpectRankAndDecoratePassthrough(mock_visited_url_ranking_service);

  auto url_visits_mojom = RunGetURLVisits();
  ASSERT_EQ(5u, url_visits_mojom.size());
  EXPECT_EQ(GURL("https://www.example.com/0"), url_visits_mojom[0]->url);
  EXPECT_EQ(GURL("https://www.example.com/4"), url_visits_mojom[4]->url);
}

// When the widget platform feature is enabled but modules visibility is managed
// by enterprise policy, the handler falls back to the legacy max visits param.
TEST_F(MostRelevantTabResumptionPageHandlerTest,
       GetURLVisits_PolicyManagedModulesUsesLegacyMaxVisits) {
  base::test::ScopedFeatureList features;
  features.InitWithFeaturesAndParameters(
      {
          {ntp_features::kNtpMostRelevantTabResumptionModule,
           {{ntp_features::kNtpMostRelevantTabResumptionModuleMaxVisitsParam,
             "5"}}},
          {ntp_features::kNtpWidgetPlatform, {}},
      },
      {});
  profile()->GetTestingPrefService()->SetManagedPref(prefs::kNtpModulesVisible,
                                                     base::Value(true));

  visited_url_ranking::MockVisitedURLRankingService*
      mock_visited_url_ranking_service =
          static_cast<visited_url_ranking::MockVisitedURLRankingService*>(
              VisitedURLRankingServiceFactory::GetForProfile(profile()));

  ExpectFetchVisits(mock_visited_url_ranking_service, 18);
  ExpectRankAndDecoratePassthrough(mock_visited_url_ranking_service);

  auto url_visits_mojom = RunGetURLVisits();
  ASSERT_EQ(5u, url_visits_mojom.size());
  EXPECT_EQ(GURL("https://www.example.com/0"), url_visits_mojom[0]->url);
  EXPECT_EQ(GURL("https://www.example.com/4"), url_visits_mojom[4]->url);
}
