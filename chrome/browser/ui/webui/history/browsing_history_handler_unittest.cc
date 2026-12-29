// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/history/browsing_history_handler.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/icubridge/date_time_formatter.h"
#include "base/i18n/icubridge/icu_bridge.h"
#include "base/i18n/time_formatting.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/test/bind.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_clock.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/critical_actions/critical_action_factory.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/identity_test_environment_profile_adaptor.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/glic_enums.mojom.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/critical_actions/core/browser/critical_action_service.h"
#include "components/critical_actions/core/browser/critical_action_types.h"
#include "components/critical_actions/core/browser/features.h"
#include "components/history/core/browser/browsing_history_service.h"
#include "components/history/core/browser/features.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/history/core/test/history_service_test_util.h"
#include "components/signin/public/base/signin_metrics.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_utils.h"
#include "components/strings/grit/components_strings.h"
#include "components/sync/base/data_type.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/test/test_web_ui.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "net/http/http_status_code.h"
#include "net/traffic_annotation/network_traffic_annotation_test_helper.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/l10n/time_format.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/webui/resources/cr_components/history/history.mojom.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/hats/hats_service_factory.h"  // nogncheck
#include "chrome/browser/ui/hats/mock_hats_service.h"     // nogncheck
#endif  // !BUILDFLAG(IS_ANDROID)

using testing::_;

namespace history {

class MockBrowsingHistoryService : public BrowsingHistoryService {
 public:
  MOCK_METHOD(void,
              QueryHistory,
              (const std::u16string& search_text, const QueryOptions& options),
              (override));
  MOCK_METHOD(std::vector<BrowsingHistoryService::ClientGroup>,
              GetSyncedDevicesForFiltering,
              (),
              (const, override));
  MOCK_METHOD(void, RetryPendingWebHistoryNow, (), (override));
};

namespace {

base::Time PretendNow() {
  static constexpr base::Time::Exploded kReferenceTime = {.year = 2015,
                                                          .month = 1,
                                                          .day_of_week = 5,
                                                          .day_of_month = 2,
                                                          .hour = 11,
                                                          .minute = 0,
                                                          .second = 0,
                                                          .millisecond = 0};
  base::Time out_time;
  EXPECT_TRUE(base::Time::FromLocalExploded(kReferenceTime, &out_time));
  return out_time;
}

class MockHistoryPage : public history::mojom::Page {
 public:
  MockHistoryPage() = default;
  ~MockHistoryPage() override = default;

  void FlushForTesting() { receiver_.FlushForTesting(); }

  mojo::PendingRemote<history::mojom::Page> BindAndGetRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  MOCK_METHOD(void, OnHistoryDeleted, (), (override));
  MOCK_METHOD(void, OnHasOtherFormsChanged, (bool), (override));
  MOCK_METHOD(void,
              SendAccountInfo,
              (history::mojom::AccountInfoPtr),
              (override));
  MOCK_METHOD(void,
              OnIdentityStateChanged,
              (history::mojom::HistoryIdentityStatePtr),
              (override));

 private:
  mojo::Receiver<history::mojom::Page> receiver_{this};
};

class BrowsingHistoryHandlerWithWebUIForTesting
    : public BrowsingHistoryHandler {
 public:
  explicit BrowsingHistoryHandlerWithWebUIForTesting(
      mojo::PendingReceiver<mojom::PageHandler> pending_page_handler,
      mojo::PendingRemote<mojom::Page> pending_page,
      Profile* profile,
      content::WebContents* web_contents)
      : BrowsingHistoryHandler(std::move(pending_page_handler),
                               std::move(pending_page),
                               profile,
                               web_contents) {
    set_clock(&test_clock_);
    test_clock_.SetNow(PretendNow());
    auto service = std::make_unique<
        testing::StrictMock<history::MockBrowsingHistoryService>>();
    set_browsing_history_service_for_testing(std::move(service));
  }

  BrowsingHistoryHandlerWithWebUIForTesting(
      const BrowsingHistoryHandlerWithWebUIForTesting&) = delete;
  BrowsingHistoryHandlerWithWebUIForTesting& operator=(
      const BrowsingHistoryHandlerWithWebUIForTesting&) = delete;

  base::SimpleTestClock* test_clock() { return &test_clock_; }
  history::MockBrowsingHistoryService* mock_service() {
    return static_cast<history::MockBrowsingHistoryService*>(
        get_browsing_history_service_for_testing());
  }

#if BUILDFLAG(IS_ANDROID)
  MOCK_METHOD(void, ShowPasswordSettings, (), (override));
#endif

 private:
  base::SimpleTestClock test_clock_;
};

class ScopedMockWebContentsDelegate : public content::WebContentsDelegate {
 public:
  explicit ScopedMockWebContentsDelegate(content::WebContents* web_contents)
      : web_contents_(web_contents) {
    web_contents_->SetDelegate(this);
  }
  ~ScopedMockWebContentsDelegate() override {
    web_contents_->SetDelegate(nullptr);
  }

  // content::WebContentsDelegate:
  MOCK_METHOD(content::WebContents*,
              OpenURLFromTab,
              (content::WebContents * source,
               const content::OpenURLParams& params,
               base::OnceCallback<void(content::NavigationHandle&)>
                   navigation_handle_callback),
              (override));

 private:
  raw_ptr<content::WebContents> web_contents_;
};

}  // namespace

class BrowsingHistoryHandlerTest : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    web_ui_ = std::make_unique<content::TestWebUI>();
    web_ui_->set_web_contents(web_contents());

    mock_page_ = std::make_unique<MockHistoryPage>();
    handler_ = std::make_unique<BrowsingHistoryHandlerWithWebUIForTesting>(
        handler_remote_.BindNewPipeAndPassReceiver(),
        mock_page_->BindAndGetRemote(), profile(), web_contents());
  }

  void MockHistoryServiceCall(
      const std::u16string& search_text,
      const QueryOptions& options,
      std::vector<BrowsingHistoryService::HistoryEntry> mock_results = {},
      bool queried_critical_actions = false) {
    EXPECT_CALL(
        *handler_->mock_service(),
        QueryHistory(
            search_text,
            ::testing::FieldsAre(
                /*begin_time=*/options.begin_time,
                /*end_time=*/options.end_time,
                /*max_count=*/150, history::VisitQuery404sPolicy::kExclude404s,
                /*duplicate_policy=*/
                history::QueryOptions::KEEP_ALL_DUPLICATES,
                /*matching_algorithm=*/options.matching_algorithm,
                /*hostname_suffix=*/options.hostname_suffix,
                /*visit_order=*/options.visit_order,
                /*app_id=*/options.app_id,
                /*include_actor_visits=*/true,
                /*include_user_visits=*/true,
                /*restrict_to_synced_urls=*/false,
                /*client_ids=*/testing::IsEmpty())))
        .Times(1)
        .WillOnce([&, mock_results, queried_critical_actions](
                      const std::u16string& search_text,
                      const QueryOptions& options) {
          std::vector<BrowsingHistoryService::HistoryEntry> results;
          if (mock_results.empty()) {
            BrowsingHistoryService::HistoryEntry entry(
                BrowsingHistoryService::HistoryEntry::LOCAL_ENTRY,
                GURL(("http://test.com")), u"Test",
                base::Time::Now() - base::Minutes(5), std::string(), false,
                std::u16string(), false, GURL(), 0, 0,
                /*is_actor_visit=*/false, history::kNoAppIdFilter,
                /*visit_id=*/history::kInvalidVisitID);
            results.push_back(entry);
          }

          BrowsingHistoryService::QueryResultsInfo info;
          info.search_text = search_text;
          info.reached_beginning = true;
          info.sync_timed_out = false;
          info.queried_critical_actions = queried_critical_actions;
          handler_->OnQueryComplete(
              mock_results.empty() ? results : mock_results, info,
              base::OnceClosure());
        });
  }

  mojom::QueryResultPtr RunQueryHistory(
      const std::string& query,
      std::optional<base::Time> begin_time = std::nullopt,
      std::optional<base::Time> end_time = std::nullopt,
      const std::string& domain = "") {
    mojom::QueryResultPtr history_query_results;
    base::RunLoop run_loop;
    handler_->QueryHistory(
        query, 150, begin_time, end_time, true, true, {}, domain,
        base::BindLambdaForTesting([&](history::mojom::QueryResultPtr result) {
          history_query_results = std::move(result);
          run_loop.Quit();
        }));
    run_loop.Run();
    return history_query_results;
  }

  void TearDown() override {
    handler_remote_.reset();
    handler_.reset();
    web_ui_.reset();
    mock_page_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return IdentityTestEnvironmentProfileAdaptor::
        GetIdentityTestEnvironmentFactoriesWithAppendedFactories({
            TestingProfile::TestingFactory{
                BookmarkModelFactory::GetInstance(),
                BookmarkModelFactory::GetDefaultFactory()},
        });
  }

  content::TestWebUI* web_ui() { return web_ui_.get(); }
  BrowsingHistoryHandlerWithWebUIForTesting* handler() {
    return handler_.get();
  }
  mojo::Remote<history::mojom::PageHandler>& handler_remote() {
    return handler_remote_;
  }
  MockHistoryPage* mock_page() { return mock_page_.get(); }

 private:
  std::unique_ptr<content::TestWebUI> web_ui_;
  mojo::Remote<history::mojom::PageHandler> handler_remote_;
  std::unique_ptr<BrowsingHistoryHandlerWithWebUIForTesting> handler_;
  std::unique_ptr<MockHistoryPage> mock_page_;
};

TEST_F(BrowsingHistoryHandlerTest, BeginTimestamp) {
  {
    std::u16string query = u"query";
    base::Time begin_time =
        base::Time::FromMillisecondsSinceUnixEpoch(1713546406359L);
    QueryOptions options;
    options.begin_time = begin_time;
    MockHistoryServiceCall(query, options);
    RunQueryHistory("query", begin_time);
  }

  {
    std::u16string query = u"www.chromium.orghost:";
    QueryOptions options;
    MockHistoryServiceCall(query, options);
    RunQueryHistory("www.chromium.orghost:");
  }
}

TEST_F(BrowsingHistoryHandlerTest, BeginAndEndTimestamp) {
  {
    // Both bounds set, e.g. a selected time period option.
    std::u16string query = u"query";
    base::Time begin_time =
        base::Time::FromMillisecondsSinceUnixEpoch(1713456000000L);
    base::Time end_time =
        base::Time::FromMillisecondsSinceUnixEpoch(1713542400000L);
    QueryOptions options;
    options.begin_time = begin_time;
    options.end_time = end_time;
    MockHistoryServiceCall(query, options);
    RunQueryHistory("query", begin_time, end_time);
  }

  {
    // Only the end bound set.
    std::u16string query = u"query";
    base::Time end_time =
        base::Time::FromMillisecondsSinceUnixEpoch(1713542400000L);
    QueryOptions options;
    options.end_time = end_time;
    MockHistoryServiceCall(query, options);
    RunQueryHistory("query", std::nullopt, end_time);
  }
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(BrowsingHistoryHandlerTest, MdTruncatesTitles) {
  std::vector<BrowsingHistoryService::HistoryEntry> results;
  history::BrowsingHistoryService::HistoryEntry long_url_entry;
  long_url_entry.url = GURL(
      "http://loooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooo"
      "oooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooo"
      "oooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooo"
      "oooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooo"
      "oooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooo"
      "oooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooooo"
      "ngurlislong.com");
  results.push_back(long_url_entry);
  ASSERT_GT(long_url_entry.url.spec().size(), 300U);
  QueryOptions options;
  MockHistoryServiceCall(u"test", options, results);
  auto results_mojom = RunQueryHistory("test");

  ASSERT_EQ(0u, results_mojom->value[0]->title.find("http://loooo"));
  EXPECT_EQ(300u, results_mojom->value[0]->title.size());
}
#endif

#if !BUILDFLAG(IS_CHROMEOS)
#if !BUILDFLAG(IS_ANDROID)
TEST_F(BrowsingHistoryHandlerTest, RequestAccountInfo) {
  // Check that the account info is sent to the page.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile());
  AccountInfo account_info = signin::MakePrimaryAccountAvailable(
      identity_manager, "test@example.com", signin::ConsentLevel::kSignin);
  account_info =
      AccountInfo::Builder(account_info).SetFullName("Test User").Build();
  signin::UpdateAccountInfoForAccount(identity_manager, account_info);

  base::MockCallback<BrowsingHistoryHandler::RequestAccountInfoCallback>
      callback;
  history::mojom::AccountInfoPtr account_info_ptr;
  EXPECT_CALL(callback, Run(_))
      .WillOnce([&](history::mojom::AccountInfoPtr ptr) {
        account_info_ptr = std::move(ptr);
      });

  handler()->RequestAccountInfo(callback.Get());

  ASSERT_TRUE(account_info_ptr);
  EXPECT_EQ("test@example.com", account_info_ptr->email);
  EXPECT_EQ("Test User", account_info_ptr->name);
}

TEST_F(BrowsingHistoryHandlerTest, TurnOnHistorySync) {
  // This test doesn't create a Browser instance, so FindBrowserWithTab
  // returns nullptr. TurnOnHistorySync should handle this without crashing.
  handler()->TurnOnHistorySync(history::mojom::AccessPoint::kRecentTabs);
  handler()->TurnOnHistorySync(history::mojom::AccessPoint::kHistoryPage);
}

TEST_F(BrowsingHistoryHandlerTest, ObservesIdentityManagerOnlyAfterRequest) {
  // Check that the identity manager is only observed after RequestAccountInfo
  // is called.
  ASSERT_FALSE(handler()->is_observing_identity_manager_for_testing());
  handler()->RequestAccountInfo(base::DoNothing());
  EXPECT_TRUE(handler()->is_observing_identity_manager_for_testing());
}

TEST_F(BrowsingHistoryHandlerTest, SendsUpdatedInfoOnAccountChange) {
  // Check that the account info is sent to the page when it is updated.
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile());
  AccountInfo account_info = signin::MakePrimaryAccountAvailable(
      identity_manager, "test@example.com", signin::ConsentLevel::kSignin);

  base::MockCallback<BrowsingHistoryHandler::RequestAccountInfoCallback>
      callback;
  EXPECT_CALL(callback, Run(::testing::_));
  handler()->RequestAccountInfo(callback.Get());

  EXPECT_CALL(*mock_page(), SendAccountInfo(_));
  // Update the account info with all the necessary fields for
  // AccountInfo::isValid() to be true.
  account_info = AccountInfo::Builder(account_info)
                     .SetFullName("Test User")
                     .SetGivenName("Test")
                     .SetHostedDomain("example.com")
                     .SetAvatarUrl("http://example.com/test.jpg")
                     .Build();
  ASSERT_TRUE(account_info.IsValid());

  signin::UpdateAccountInfoForAccount(identity_manager, account_info);

  mock_page()->FlushForTesting();
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(BrowsingHistoryHandlerTest, IncludeActorVisits) {
  std::u16string query = u"test";
  QueryOptions options;
  options.include_actor_visits = true;

  MockHistoryServiceCall(query, options);
  RunQueryHistory("test");
}

TEST_F(BrowsingHistoryHandlerTest, RetryPendingWebHistoryNow) {
  EXPECT_CALL(*handler()->mock_service(), RetryPendingWebHistoryNow()).Times(1);
  handler()->RetryPendingWebHistoryNow();
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(BrowsingHistoryHandlerTest, QueryHistoryMojoOptionMapping) {
  EXPECT_CALL(
      *handler()->mock_service(),
      QueryHistory(
          testing::Eq(u"query"),
          testing::Field(&history::QueryOptions::include_user_visits, false)))
      .Times(1);

  handler()->QueryHistory("query", 150, std::nullopt, std::nullopt,
                          /*include_user_visits=*/false,
                          /*include_actor_visits=*/true,
                          /*client_ids=*/{}, /*domain=*/"", base::DoNothing());
}
#endif

TEST_F(BrowsingHistoryHandlerTest, QueryHistoryWithActorOnly) {
  EXPECT_CALL(*handler()->mock_service(),
              QueryHistory(
                  testing::Eq(u"test_query"),
                  testing::AllOf(
                      testing::Field(
                          &history::QueryOptions::include_user_visits, false),
                      testing::Field(
                          &history::QueryOptions::include_actor_visits, true))))
      .Times(1);

  handler()->QueryHistory("test_query", 150, std::nullopt, std::nullopt,
                          /*include_user_visits=*/false,
                          /*include_actor_visits=*/true,
                          /*client_ids=*/{}, /*domain=*/"", base::DoNothing());
}

TEST_F(BrowsingHistoryHandlerTest, QueryHistoryWithUserOnly) {
  EXPECT_CALL(
      *handler()->mock_service(),
      QueryHistory(
          testing::Eq(u"test_query"),
          testing::AllOf(
              testing::Field(&history::QueryOptions::include_user_visits, true),
              testing::Field(&history::QueryOptions::include_actor_visits,
                             false))))
      .Times(1);

  handler()->QueryHistory("test_query", 150, std::nullopt, std::nullopt,
                          /*include_user_visits=*/true,
                          /*include_actor_visits=*/false,
                          /*client_ids=*/{}, /*domain=*/"", base::DoNothing());
}

TEST_F(BrowsingHistoryHandlerTest, QueryHistoryWithBothVisits) {
  EXPECT_CALL(
      *handler()->mock_service(),
      QueryHistory(
          testing::Eq(u"test_query"),
          testing::AllOf(
              testing::Field(&history::QueryOptions::include_user_visits, true),
              testing::Field(&history::QueryOptions::include_actor_visits,
                             true))))
      .Times(1);

  handler()->QueryHistory("test_query", 150, std::nullopt, std::nullopt,
                          /*include_user_visits=*/true,
                          /*include_actor_visits=*/true,
                          /*client_ids=*/{}, /*domain=*/"", base::DoNothing());
}

TEST_F(BrowsingHistoryHandlerTest, QueryHistoryWithClientIds) {
  const std::vector<std::string> kClientIds = {"client_1", "client_2"};

  EXPECT_CALL(*handler()->mock_service(),
              QueryHistory(
                  testing::Eq(u"test_query"),
                  testing::Field(&history::QueryOptions::client_ids,
                                 testing::ElementsAre("client_1", "client_2"))))
      .Times(1);

  handler()->QueryHistory("test_query", 150, std::nullopt, std::nullopt,
                          /*include_user_visits=*/true,
                          /*include_actor_visits=*/true, kClientIds,
                          /*domain=*/"", base::DoNothing());
}

TEST_F(BrowsingHistoryHandlerTest, DateRelativeDay) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kHistoryPageRefresh);

  const base::Time now = PretendNow();
  BrowsingHistoryService::HistoryEntry today_entry;
  today_entry.url = GURL("http://today.com");
  today_entry.time = now - base::Hours(1);
  BrowsingHistoryService::HistoryEntry older_entry;
  older_entry.url = GURL("http://older.com");
  older_entry.time = now - base::Days(5);

  QueryOptions options;
  MockHistoryServiceCall(u"", options, {today_entry, older_entry});
  auto results_mojom = RunQueryHistory("");
  ASSERT_EQ(2u, results_mojom->value.size());

  // Today and yesterday: the relative day followed by the full date.
  EXPECT_EQ(
      l10n_util::GetStringFUTF8(
          IDS_HISTORY_DATE_WITH_RELATIVE_TIME,
          ui::TimeFormat::RelativeDate(today_entry.time, now.LocalMidnight()),
          base::TimeFormatFriendlyDate(today_entry.time)),
      results_mojom->value[0]->date_relative_day);

  // Older days: the full date.
  EXPECT_EQ(base::UTF16ToUTF8(base::TimeFormatFriendlyDate(older_entry.time)),
            results_mojom->value[1]->date_relative_day);
}

TEST_F(BrowsingHistoryHandlerTest, DateRelativeDayWithHistoryPageRefresh) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(features::kHistoryPageRefresh);

  // Late in the year, so that there are older days of the same year.
  const base::Time now = PretendNow() + base::Days(300);
  handler()->test_clock()->SetNow(now);
  BrowsingHistoryService::HistoryEntry today_entry;
  today_entry.url = GURL("http://today.com");
  today_entry.time = now - base::Hours(1);
  BrowsingHistoryService::HistoryEntry yesterday_entry;
  yesterday_entry.url = GURL("http://yesterday.com");
  yesterday_entry.time = now - base::Days(1);
  BrowsingHistoryService::HistoryEntry same_year_entry;
  same_year_entry.url = GURL("http://same-year.com");
  same_year_entry.time = now - base::Days(5);
  BrowsingHistoryService::HistoryEntry previous_year_entry;
  previous_year_entry.url = GURL("http://previous-year.com");
  previous_year_entry.time = now - base::Days(400);

  QueryOptions options;
  MockHistoryServiceCall(
      u"", options,
      {today_entry, yesterday_entry, same_year_entry, previous_year_entry});
  auto results_mojom = RunQueryHistory("");
  ASSERT_EQ(4u, results_mojom->value.size());

  // Today and yesterday: the relative day only.
  EXPECT_EQ(base::UTF16ToUTF8(ui::TimeFormat::RelativeDate(
                today_entry.time, now.LocalMidnight())),
            results_mojom->value[0]->date_relative_day);
  EXPECT_EQ(base::UTF16ToUTF8(ui::TimeFormat::RelativeDate(
                yesterday_entry.time, now.LocalMidnight())),
            results_mojom->value[1]->date_relative_day);

  // Older days: the weekday followed by the date, which has the year only for
  // the days of earlier years.
  const auto& formatter =
      base::i18n::IcuBridge::GetInstance().date_time_formatter();
  EXPECT_EQ(l10n_util::GetStringFUTF8(
                IDS_HISTORY_WEEKDAY_WITH_DATE,
                formatter.Format(same_year_entry.time,
                                 base::i18n::datetime_options::E::Long()),
                formatter.Format(same_year_entry.time,
                                 base::i18n::datetime_options::MD::Long())),
            results_mojom->value[2]->date_relative_day);
  EXPECT_EQ(l10n_util::GetStringFUTF8(
                IDS_HISTORY_WEEKDAY_WITH_DATE,
                formatter.Format(previous_year_entry.time,
                                 base::i18n::datetime_options::E::Long()),
                formatter.Format(previous_year_entry.time,
                                 base::i18n::datetime_options::YMD::Long())),
            results_mojom->value[3]->date_relative_day);
}

// Regression test for crbug.com/582436669. Destroying the handler while a
// QueryHistory reply is still pending on a bound PageHandler pipe must not drop
// the mojo responder callback while the receiver is still connected.
TEST_F(BrowsingHistoryHandlerTest, DestroyWithPendingQueryHistoryOnBoundPipe) {
  mojo::Remote<history::mojom::PageHandler> remote;
  MockHistoryPage mock_page;
  auto handler = std::make_unique<BrowsingHistoryHandlerWithWebUIForTesting>(
      remote.BindNewPipeAndPassReceiver(), mock_page.BindAndGetRemote(),
      profile(), web_contents());

  // No action, so OnQueryComplete() never runs and the responder stays stored.
  EXPECT_CALL(*handler->mock_service(), QueryHistory(_, _)).Times(1);

  remote->QueryHistory("", 150, std::nullopt, std::nullopt,
                       /*include_user_visits=*/true,
                       /*include_actor_visits=*/true,
                       /*client_ids=*/{}, /*domain=*/"", base::DoNothing());
  remote.FlushForTesting();

  handler.reset();
}

TEST_F(BrowsingHistoryHandlerTest, NavigateToUrlDispositions) {
  ScopedMockWebContentsDelegate mock_delegate(web_contents());
  const GURL kUrl("https://www.example.com/");

  // Plain click with `open_in_new_tab = false` navigates current tab.
  EXPECT_CALL(
      mock_delegate,
      OpenURLFromTab(
          web_contents(),
          testing::AllOf(
              testing::Field(&content::OpenURLParams::url, kUrl),
              testing::Field(&content::OpenURLParams::disposition,
                             ui::mojom::WindowOpenDisposition::kCurrentTab),
              testing::Field(&content::OpenURLParams::is_renderer_initiated,
                             false)),
          _))
      .WillOnce(testing::Return(nullptr));
  handler_remote()->NavigateToUrl(kUrl, /*open_in_new_tab=*/false,
                                  ui::mojom::ClickModifiers::New());
  handler_remote().FlushForTesting();

  // Plain click with `open_in_new_tab = true` opens a new foreground tab.
  EXPECT_CALL(mock_delegate,
              OpenURLFromTab(
                  web_contents(),
                  testing::AllOf(
                      testing::Field(&content::OpenURLParams::url, kUrl),
                      testing::Field(
                          &content::OpenURLParams::disposition,
                          ui::mojom::WindowOpenDisposition::kNewForegroundTab)),
                  _))
      .WillOnce(testing::Return(nullptr));
  handler_remote()->NavigateToUrl(kUrl, /*open_in_new_tab=*/true,
                                  ui::mojom::ClickModifiers::New());
  handler_remote().FlushForTesting();

  // Middle click opens a new background tab.
  EXPECT_CALL(mock_delegate,
              OpenURLFromTab(
                  web_contents(),
                  testing::AllOf(
                      testing::Field(&content::OpenURLParams::url, kUrl),
                      testing::Field(
                          &content::OpenURLParams::disposition,
                          ui::mojom::WindowOpenDisposition::kNewBackgroundTab)),
                  _))
      .WillOnce(testing::Return(nullptr));
  auto middle_click = ui::mojom::ClickModifiers::New();
  middle_click->middle_button = true;
  handler_remote()->NavigateToUrl(kUrl, /*open_in_new_tab=*/false,
                                  std::move(middle_click));
  handler_remote().FlushForTesting();

  // Shift + middle click opens a new foreground tab.
  EXPECT_CALL(mock_delegate,
              OpenURLFromTab(
                  web_contents(),
                  testing::AllOf(
                      testing::Field(&content::OpenURLParams::url, kUrl),
                      testing::Field(
                          &content::OpenURLParams::disposition,
                          ui::mojom::WindowOpenDisposition::kNewForegroundTab)),
                  _))
      .WillOnce(testing::Return(nullptr));
  auto shift_middle_click = ui::mojom::ClickModifiers::New();
  shift_middle_click->middle_button = true;
  shift_middle_click->shift_key = true;
  handler_remote()->NavigateToUrl(kUrl, /*open_in_new_tab=*/false,
                                  std::move(shift_middle_click));
  handler_remote().FlushForTesting();
}

TEST_F(BrowsingHistoryHandlerTest, NavigateToUrlEmptyUrlReportsBadMessage) {
  ScopedMockWebContentsDelegate mock_delegate(web_contents());
  EXPECT_CALL(mock_delegate, OpenURLFromTab(_, _, _)).Times(0);

  mojo::test::BadMessageObserver bad_message_observer;
  handler_remote()->NavigateToUrl(GURL(), /*open_in_new_tab=*/false,
                                  ui::mojom::ClickModifiers::New());
  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "Invalid URL for NavigateToUrl.");
}

TEST_F(BrowsingHistoryHandlerTest,
       NavigateToUrlJavaScriptUrlReportsBadMessage) {
  ScopedMockWebContentsDelegate mock_delegate(web_contents());
  EXPECT_CALL(mock_delegate, OpenURLFromTab(_, _, _)).Times(0);

  mojo::test::BadMessageObserver bad_message_observer;
  handler_remote()->NavigateToUrl(GURL("javascript:alert(1)"),
                                  /*open_in_new_tab=*/false,
                                  ui::mojom::ClickModifiers::New());
  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "Invalid URL for NavigateToUrl.");
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(BrowsingHistoryHandlerTest,
       NavigateToUrlInterceptsPasswordManagerOnAndroid) {
  ScopedMockWebContentsDelegate mock_delegate(web_contents());

  EXPECT_CALL(*handler(), ShowPasswordSettings()).Times(2);
  EXPECT_CALL(mock_delegate, OpenURLFromTab(_, _, _)).Times(0);

  handler_remote()->NavigateToUrl(GURL("chrome://password-manager"),
                                  /*open_in_new_tab=*/true,
                                  ui::mojom::ClickModifiers::New());
  handler_remote()->NavigateToUrl(
      GURL("chrome://password-manager/passwords/example.com"),
      /*open_in_new_tab=*/true, ui::mojom::ClickModifiers::New());
  handler_remote().FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(handler());
  testing::Mock::VerifyAndClearExpectations(&mock_delegate);

  // Other hosts/schemes sharing the "password-manager" name must still
  // navigate normally.
  const GURL kInternalsUrl("chrome://password-manager-internals/");
  const GURL kHttpsUrl("https://password-manager/");
  EXPECT_CALL(*handler(), ShowPasswordSettings()).Times(0);
  EXPECT_CALL(
      mock_delegate,
      OpenURLFromTab(
          web_contents(),
          testing::Field(&content::OpenURLParams::url, kInternalsUrl), _))
      .WillOnce(testing::Return(nullptr));
  EXPECT_CALL(mock_delegate,
              OpenURLFromTab(
                  web_contents(),
                  testing::Field(&content::OpenURLParams::url, kHttpsUrl), _))
      .WillOnce(testing::Return(nullptr));

  handler_remote()->NavigateToUrl(kInternalsUrl, /*open_in_new_tab=*/true,
                                  ui::mojom::ClickModifiers::New());
  handler_remote()->NavigateToUrl(kHttpsUrl, /*open_in_new_tab=*/true,
                                  ui::mojom::ClickModifiers::New());
  handler_remote().FlushForTesting();
}
#else
TEST_F(BrowsingHistoryHandlerTest,
       OpenHistoryEntryInvalidUrlReportsBadMessage) {
  ScopedMockWebContentsDelegate mock_delegate(web_contents());
  EXPECT_CALL(mock_delegate, OpenURLFromTab(_, _, _)).Times(0);

  mojo::test::BadMessageObserver bad_message_observer;
  handler_remote()->OpenHistoryEntry(GURL("javascript:alert(1)"),
                                     ui::mojom::ClickModifiers::New());
  EXPECT_EQ(bad_message_observer.WaitForBadMessage(),
            "Invalid URL for OpenHistoryEntry.");
}
#endif

// TODO(crbug.com/584210521): Remove once kBrowsingHistoryFilterByDomain is
// launched and legacy "host:" prefix parsing is removed.
class BrowsingHistoryHandlerDomainFilterDisabledTest
    : public BrowsingHistoryHandlerTest {
 public:
  BrowsingHistoryHandlerDomainFilterDisabledTest() {
    feature_list_.InitAndDisableFeature(
        history::kBrowsingHistoryFilterByDomain);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(BrowsingHistoryHandlerDomainFilterDisabledTest,
       HostnameSuffixParameter) {
  std::u16string query = u"";
  QueryOptions options;
  options.hostname_suffix = "www.chromium.org";
  MockHistoryServiceCall(query, options);

  auto results_mojom = RunQueryHistory("host:www.chromium.org");
  EXPECT_EQ("www.chromium.org", results_mojom->info->term);
}

TEST_F(BrowsingHistoryHandlerDomainFilterDisabledTest,
       WithoutHostnameSuffixParameter) {
  std::u16string query = u"www.chromium.org";
  QueryOptions options;
  MockHistoryServiceCall(query, options);

  auto results_mojom = RunQueryHistory("www.chromium.org");
  EXPECT_EQ("www.chromium.org", results_mojom->info->term);
}

TEST_F(BrowsingHistoryHandlerDomainFilterDisabledTest,
       MisplacedHostnameSuffixParameter) {
  {
    std::u16string query = u"whost:ww.chromium.org";
    QueryOptions options;
    MockHistoryServiceCall(query, options);

    RunQueryHistory("whost:ww.chromium.org");
  }

  {
    std::u16string query = u"www.chromium.orghost:";
    QueryOptions options;
    MockHistoryServiceCall(query, options);

    RunQueryHistory("www.chromium.orghost:");
  }
}

TEST_F(BrowsingHistoryHandlerDomainFilterDisabledTest,
       HostnameSuffixParameterAndTextQuery) {
  {
    std::u16string query = u"some-text";
    QueryOptions options;
    options.hostname_suffix = "example.com";
    MockHistoryServiceCall(query, options);

    auto results_mojom = RunQueryHistory("host:example.com some-text");
    EXPECT_EQ("some-text", results_mojom->info->term);
  }

  {
    std::u16string query = u"some-text some-other-text";
    QueryOptions options;
    options.hostname_suffix = "example.com";
    MockHistoryServiceCall(query, options);

    auto results_mojom =
        RunQueryHistory("some-text host:example.com some-other-text");
    EXPECT_EQ("some-text some-other-text", results_mojom->info->term);
  }
}

TEST_F(BrowsingHistoryHandlerDomainFilterDisabledTest,
       QueryHistoryIgnoresDomain) {
  {
    QueryOptions options;
    options.hostname_suffix = "www.chromium.org";
    MockHistoryServiceCall(u"", options);

    auto results_mojom = RunQueryHistory("host:www.chromium.org", std::nullopt,
                                         std::nullopt, "example.com");
    EXPECT_EQ("www.chromium.org", results_mojom->info->term);
  }

  {
    QueryOptions options;
    MockHistoryServiceCall(u"test_query", options);

    auto results_mojom = RunQueryHistory("test_query", std::nullopt,
                                         std::nullopt, "example.com");
    EXPECT_EQ("test_query", results_mojom->info->term);
  }
}

// TODO(crbug.com/584210521): Fold these tests into BrowsingHistoryHandlerTest
// once kBrowsingHistoryFilterByDomain is launched.
class BrowsingHistoryHandlerDomainFilterTest
    : public BrowsingHistoryHandlerTest {
 public:
  BrowsingHistoryHandlerDomainFilterTest() {
    feature_list_.InitAndEnableFeature(history::kBrowsingHistoryFilterByDomain);
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_F(BrowsingHistoryHandlerDomainFilterTest, QueryHistoryWithDomain) {
  {
    QueryOptions options;
    options.hostname_suffix = "example.com";
    MockHistoryServiceCall(u"", options);

    auto results_mojom =
        RunQueryHistory("", std::nullopt, std::nullopt, "example.com");
    EXPECT_EQ("", results_mojom->info->term);
  }

  {
    QueryOptions options;
    options.hostname_suffix = "example.com";
    MockHistoryServiceCall(u"test_query", options);

    auto results_mojom = RunQueryHistory("test_query", std::nullopt,
                                         std::nullopt, "example.com");
    EXPECT_EQ("test_query", results_mojom->info->term);
  }
}

TEST_F(BrowsingHistoryHandlerDomainFilterTest, QueryHistoryTrimsWhitespace) {
  {
    QueryOptions options;
    MockHistoryServiceCall(u"", options);

    auto results_mojom = RunQueryHistory("   ");
    EXPECT_EQ("", results_mojom->info->term);
  }

  {
    QueryOptions options;
    options.hostname_suffix = "example.com";
    MockHistoryServiceCall(u"test_query", options);

    auto results_mojom = RunQueryHistory("  test_query  ", std::nullopt,
                                         std::nullopt, "example.com");
    EXPECT_EQ("test_query", results_mojom->info->term);
  }
}

// TODO(crbug.com/584210521): Remove once kBrowsingHistoryFilterByDomain is
// launched and legacy "host:" prefix parsing is removed.
TEST_F(BrowsingHistoryHandlerDomainFilterTest, QueryHistoryIgnoresHostPrefix) {
  {
    QueryOptions options;
    options.hostname_suffix = "example.com";
    MockHistoryServiceCall(u"host:chromium.org", options);

    auto results_mojom = RunQueryHistory("host:chromium.org", std::nullopt,
                                         std::nullopt, "example.com");
    EXPECT_EQ("host:chromium.org", results_mojom->info->term);
  }

  {
    QueryOptions options;
    MockHistoryServiceCall(u"host:chromium.org", options);

    auto results_mojom = RunQueryHistory("host:chromium.org");
    EXPECT_EQ("host:chromium.org", results_mojom->info->term);
  }
}

// chrome://history ignores results from superseded queries, so it relies on the
// handler always running the superseded callback (with null `info`) when a
// newer query starts. Then the newest call is the one that resolves with real
// results, and no Mojo responder is dropped while the pipe is bound.
TEST_F(BrowsingHistoryHandlerTest, SupersededQueryHistoryResolvesWithNullInfo) {
  // No action, so the first query is still in flight when the second starts.
  EXPECT_CALL(*handler()->mock_service(),
              QueryHistory(std::u16string(u"first"), _))
      .Times(1);
  base::test::TestFuture<mojom::QueryResultPtr> first_result;
  handler()->QueryHistory(
      "first", /*max_count=*/150, std::nullopt, std::nullopt,
      /*include_user_visits=*/true,
      /*include_actor_visits=*/true,
      /*client_ids=*/{}, /*domain=*/"", first_result.GetCallback());
  EXPECT_FALSE(first_result.IsReady());

  MockHistoryServiceCall(u"second", QueryOptions());
  mojom::QueryResultPtr second_result = RunQueryHistory("second");

  ASSERT_TRUE(first_result.IsReady());
  EXPECT_FALSE(first_result.Get()->info);
  EXPECT_TRUE(first_result.Get()->value.empty());
  ASSERT_TRUE(second_result->info);
  EXPECT_EQ("second", second_result->info->term);
  EXPECT_EQ(1u, second_result->value.size());
}

// Same contract for a pending `QueryHistoryContinuation()` call.
TEST_F(BrowsingHistoryHandlerTest, SupersededContinuationResolvesWithNullInfo) {
  // No stored continuation, so the call stays pending until the next query.
  base::test::TestFuture<mojom::QueryResultPtr> continuation_result;
  handler()->QueryHistoryContinuation(continuation_result.GetCallback());
  EXPECT_FALSE(continuation_result.IsReady());

  MockHistoryServiceCall(u"second", QueryOptions());
  mojom::QueryResultPtr second_result = RunQueryHistory("second");

  ASSERT_TRUE(continuation_result.IsReady());
  EXPECT_FALSE(continuation_result.Get()->info);
  EXPECT_TRUE(continuation_result.Get()->value.empty());
  ASSERT_TRUE(second_result->info);
  EXPECT_EQ("second", second_result->info->term);
}

#if !BUILDFLAG(IS_ANDROID)
class BrowsingHistoryHandlerHistorySyncPromoTest
    : public BrowsingHistoryHandlerTest,
      public testing::WithParamInterface<bool> {
 public:
  void SetUp() override {
    BrowsingHistoryHandlerTest::SetUp();
    SetUpIdentityState();
  }

 private:
  // Sets up the identity state based on the test parameter.
  // If the parameter is `true`, a primary account is set up. Otherwise, the
  // profile is left signed out.
  void SetUpIdentityState() {
    if (GetParam()) {
      signin::IdentityManager* identity_manager =
          IdentityManagerFactory::GetForProfile(profile());
      signin::MakePrimaryAccountAvailable(identity_manager, "test@example.com",
                                          signin::ConsentLevel::kSignin);
    }
  }
};

TEST_P(BrowsingHistoryHandlerHistorySyncPromoTest,
       ShouldShowHistoryPageHistorySyncPromoShownLessThanThreshold) {
  for (int i = 0; i < 4; ++i) {
    handler()->IncrementHistoryPageHistorySyncPromoShownCount();
  }
  base::MockCallback<
      BrowsingHistoryHandler::ShouldShowHistoryPageHistorySyncPromoCallback>
      callback;
  EXPECT_CALL(callback, Run(true));
  handler()->ShouldShowHistoryPageHistorySyncPromo(callback.Get());
}

TEST_P(BrowsingHistoryHandlerHistorySyncPromoTest,
       ShouldShowHistoryPageHistorySyncPromoShownEqualToThreshold) {
  for (int i = 0; i < 5; ++i) {
    handler()->IncrementHistoryPageHistorySyncPromoShownCount();
  }
  base::MockCallback<
      BrowsingHistoryHandler::ShouldShowHistoryPageHistorySyncPromoCallback>
      callback;
  EXPECT_CALL(callback, Run(false));
  handler()->ShouldShowHistoryPageHistorySyncPromo(callback.Get());
}

TEST_P(BrowsingHistoryHandlerHistorySyncPromoTest,
       ShouldShowHistoryPageHistorySyncPromoDismissedOnceCooldownPassed) {
  handler()->RecordHistoryPageHistorySyncPromoDismissed();
  handler()->test_clock()->Advance(base::Days(8));
  base::MockCallback<
      BrowsingHistoryHandler::ShouldShowHistoryPageHistorySyncPromoCallback>
      callback;
  EXPECT_CALL(callback, Run(true));
  handler()->ShouldShowHistoryPageHistorySyncPromo(callback.Get());
}

TEST_P(BrowsingHistoryHandlerHistorySyncPromoTest,
       ShouldShowHistoryPageHistorySyncPromoDismissedOnceCooldownNotPassed) {
  handler()->RecordHistoryPageHistorySyncPromoDismissed();
  handler()->test_clock()->Advance(base::Days(6));
  base::MockCallback<
      BrowsingHistoryHandler::ShouldShowHistoryPageHistorySyncPromoCallback>
      callback;
  EXPECT_CALL(callback, Run(false));
  handler()->ShouldShowHistoryPageHistorySyncPromo(callback.Get());
}

TEST_P(BrowsingHistoryHandlerHistorySyncPromoTest,
       ShouldShowHistoryPageHistorySyncPromoShownAfterDismissal) {
  handler()->RecordHistoryPageHistorySyncPromoDismissed();
  handler()->test_clock()->Advance(base::Days(8));
  base::MockCallback<
      BrowsingHistoryHandler::ShouldShowHistoryPageHistorySyncPromoCallback>
      callback_before_shown_after_dismissal;
  EXPECT_CALL(callback_before_shown_after_dismissal, Run(true));
  handler()->ShouldShowHistoryPageHistorySyncPromo(
      callback_before_shown_after_dismissal.Get());

  handler()->IncrementHistoryPageHistorySyncPromoShownCount();

  base::MockCallback<
      BrowsingHistoryHandler::ShouldShowHistoryPageHistorySyncPromoCallback>
      callback_shown_after_dismissal;
  EXPECT_CALL(callback_shown_after_dismissal, Run(false));
  handler()->ShouldShowHistoryPageHistorySyncPromo(
      callback_shown_after_dismissal.Get());
}

INSTANTIATE_TEST_SUITE_P(,
                         BrowsingHistoryHandlerHistorySyncPromoTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "SignedIn" : "SignedOut";
                         });
#endif  // !BUILDFLAG(IS_ANDROID)

class BrowsingHistoryHandlerCriticalActionsTest
    : public BrowsingHistoryHandlerTest {
 public:
  BrowsingHistoryHandlerCriticalActionsTest()
      : BrowsingHistoryHandlerCriticalActionsTest(
            /*enable_turn_id_based_chat_linkouts=*/false) {}

 protected:
  // Enables `kCriticalActionHistory`, with its
  // `enable_turn_id_based_chat_linkouts` param set as given. This is done in
  // the constructor, before the task environment's threads, the profile and its
  // services exist.
  explicit BrowsingHistoryHandlerCriticalActionsTest(
      bool enable_turn_id_based_chat_linkouts) {
    feature_list_.InitAndEnableFeatureWithParameters(
        critical_actions::features::kCriticalActionHistory,
        {{critical_actions::features::kEnableTurnIdBasedChatLinkouts.name,
          enable_turn_id_based_chat_linkouts ? "true" : "false"}});
  }

  void SetUp() override {
    BrowsingHistoryHandlerTest::SetUp();
    critical_action_service_ =
        critical_actions::CriticalActionFactory::GetForProfile(profile());
    ASSERT_NE(critical_action_service_, nullptr);
  }

  void TearDown() override {
    critical_action_service_ = nullptr;
    BrowsingHistoryHandlerTest::TearDown();
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return {
        TestingProfile::TestingFactory{
            BookmarkModelFactory::GetInstance(),
            BookmarkModelFactory::GetDefaultFactory()},
        TestingProfile::TestingFactory{
            HistoryServiceFactory::GetInstance(),
            HistoryServiceFactory::GetDefaultFactory()},
    };
  }

  critical_actions::CriticalActionService* service() {
    return critical_action_service_;
  }

  critical_actions::CriticalActionEntry CreateAction(
      std::string_view id,
      base::Time timestamp,
      int64_t visit_id,
      critical_actions::ActionType type =
          critical_actions::ActionType::kFormFill,
      std::string_view conversation_id = "",
      std::string_view actor_task_id = "",
      std::string_view metadata = "") {
    critical_actions::CriticalActionEntry entry;
    entry.critical_action_id = std::string(id);
    entry.timestamp = timestamp;
    entry.visit_id = visit_id;
    entry.action_type = type;
    entry.conversation_id = std::string(conversation_id);
    entry.actor_task_id = std::string(actor_task_id);
    entry.metadata = std::string(metadata);
    return entry;
  }

  BrowsingHistoryService::HistoryEntry CreateHistoryEntry(
      base::Time timestamp,
      int64_t visit_id,
      bool is_actor_visit,
      const std::u16string& title = u"Actor Visit",
      int visit_count = 1) {
    return BrowsingHistoryService::HistoryEntry(
        BrowsingHistoryService::HistoryEntry::LOCAL_ENTRY,
        GURL("http://actor-example.com"), title, timestamp, std::string(),
        false, std::u16string(), false, GURL(), visit_count, 0, is_actor_visit,
        history::kNoAppIdFilter, visit_id);
  }

  static std::string TimeOfDay(base::Time time) {
    return base::UTF16ToUTF8(base::TimeFormatTimeOfDay(time));
  }

  // Matches a `mojom::CriticalActionPtr` by its ID, its visit's time and
  // whether it's the first action of its visit.
  static auto CriticalActionInVisit(const std::string& id,
                                    base::Time visit_time,
                                    bool is_first_in_visit) {
    return testing::Pointee(testing::AllOf(
        testing::Field(&mojom::CriticalAction::id, id),
        testing::Field(&mojom::CriticalAction::visit_time, visit_time),
        testing::Field(&mojom::CriticalAction::is_first_in_visit,
                       is_first_in_visit)));
  }

  void FlushDatabaseTasks() {
    base::test::TestFuture<std::vector<critical_actions::CriticalActionEntry>>
        future;
    critical_actions::CriticalActionQueryOptions options;
    service()->GetCriticalActions(options, future.GetCallback());
    ASSERT_TRUE(future.Wait());
  }

  // Replaces the mocked `BrowsingHistoryService` with a real one, and returns
  // the `HistoryService`.
  HistoryService* UseRealHistoryServices() {
    HistoryService* local_history = HistoryServiceFactory::GetForProfile(
        profile(), ServiceAccessType::EXPLICIT_ACCESS);
    EXPECT_NE(local_history, nullptr);
    handler()->set_browsing_history_service_for_testing(
        std::make_unique<BrowsingHistoryService>(
            handler(), local_history, /*web_history=*/nullptr,
            /*sync_service=*/nullptr, /*device_info_tracker=*/nullptr,
            service()));
    return local_history;
  }

  // Adds actor visits to `url` at `visit_times` and returns their visit IDs,
  // oldest first.
  std::vector<VisitID> AddActorVisits(
      HistoryService* local_history,
      const GURL& url,
      const std::vector<base::Time>& visit_times) {
    for (base::Time visit_time : visit_times) {
      local_history->AddPage(url, visit_time, VisitSource::SOURCE_ACTOR);
    }
    BlockUntilHistoryProcessesPendingRequests(local_history);

    base::CancelableTaskTracker tracker;
    base::test::TestFuture<QueryURLAndVisitsResult> future;
    local_history->QueryURLAndVisits(url, VisitQuery404sPolicy::kInclude404s,
                                     future.GetCallback(), &tracker);
    const QueryURLAndVisitsResult& result = future.Get();
    EXPECT_TRUE(result.success);

    std::vector<VisitID> visit_ids;
    for (const VisitRow& visit : result.visits) {
      visit_ids.push_back(visit.visit_id);
    }
    return visit_ids;
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  raw_ptr<critical_actions::CriticalActionService> critical_action_service_ =
      nullptr;
};

class BrowsingHistoryHandlerCriticalActionsVisitTypeTest
    : public BrowsingHistoryHandlerCriticalActionsTest,
      public testing::WithParamInterface<bool> {};

TEST_P(BrowsingHistoryHandlerCriticalActionsVisitTypeTest,
       CriticalActionsPopulatedForVisits) {
  base::HistogramTester histogram_tester;
  base::Time visit_time = base::Time::Now();
  const bool is_actor_visit = GetParam();

  BrowsingHistoryService::HistoryEntry entry =
      CreateHistoryEntry(visit_time, 42, is_actor_visit);
  entry.critical_actions.push_back(
      CreateAction("test-action-id-1", visit_time, 42,
                   critical_actions::ActionType::kCredentialAccess));

  QueryOptions options;
  MockHistoryServiceCall(u"actor-example", options, {entry},
                         /*queried_critical_actions=*/true);

  mojom::QueryResultPtr results = RunQueryHistory("actor-example");
  ASSERT_TRUE(results);
  ASSERT_EQ(results->value.size(), 1u);
  EXPECT_EQ(results->value[0]->is_actor_visit, is_actor_visit);
  ASSERT_EQ(results->value[0]->critical_actions.size(), 1u);
  EXPECT_EQ(results->value[0]->critical_actions[0]->id, "test-action-id-1");
  EXPECT_EQ(
      results->value[0]->critical_actions[0]->label,
      l10n_util::GetStringUTF8(IDS_HISTORY_CRITICAL_ACTION_PASSWORD_FILLED));
  EXPECT_EQ(
      results->value[0]->critical_actions[0]->tooltip,
      l10n_util::GetStringUTF8(IDS_HISTORY_CRITICAL_ACTION_PASSWORD_TOOLTIP));
  EXPECT_EQ(results->value[0]->critical_actions[0]->service_linkout_url,
            "chrome://password-manager/passwords/actor-example.com");
  EXPECT_EQ(
      results->value[0]->critical_actions[0]->action_type,
      history::mojom::CriticalActionType::kCredentialAccess);
  EXPECT_FALSE(results->value[0]->critical_actions[0]->can_open_chat);

  histogram_tester.ExpectTotalCount(
      "HistoryPage.QueryHistoryTotalTime.WithCriticalActions", 1);
  histogram_tester.ExpectTotalCount(
      "HistoryPage.QueryHistoryTotalTime.WithoutCriticalActions", 0);
}

INSTANTIATE_TEST_SUITE_P(
    ,
    BrowsingHistoryHandlerCriticalActionsVisitTypeTest,
    testing::Bool(),
    [](const testing::TestParamInfo<bool>& info) {
      return info.param ? "ActorVisit" : "NonActorVisit";
    });

TEST_F(BrowsingHistoryHandlerCriticalActionsTest,
       SettingChangeServiceLinkoutUrlMatchesPlatformRoute) {
  base::Time visit_time = base::Time::Now();
  BrowsingHistoryService::HistoryEntry entry =
      CreateHistoryEntry(visit_time, 42, /*is_actor_visit=*/true);
  entry.critical_actions.push_back(
      CreateAction("setting-change-1", visit_time, 42,
                   critical_actions::ActionType::kSettingChange));

  QueryOptions options;
  MockHistoryServiceCall(u"actor-example", options, {entry},
                         /*queried_critical_actions=*/true);

  mojom::QueryResultPtr results = RunQueryHistory("actor-example");
  ASSERT_TRUE(results);
  ASSERT_EQ(results->value.size(), 1u);
  ASSERT_EQ(results->value[0]->critical_actions.size(), 1u);
  EXPECT_EQ(results->value[0]->critical_actions[0]->service_linkout_url,
            BUILDFLAG(IS_ANDROID) ? "chrome://settings/siteDetails?"
                                    "site=http%3A%2F%2Factor-example.com"
                                  : "chrome://settings/content/siteDetails?"
                                    "site=http%3A%2F%2Factor-example.com");
}

TEST_F(BrowsingHistoryHandlerTest,
       QueryPerformanceMetricsEmittedWithoutCriticalActions) {
  base::HistogramTester histogram_tester;
  base::Time visit_time = base::Time::Now();

  BrowsingHistoryService::HistoryEntry non_actor_entry(
      BrowsingHistoryService::HistoryEntry::LOCAL_ENTRY,
      GURL("http://regular-example.com"), u"Regular Visit", visit_time,
      std::string(), false, std::u16string(), false, GURL(), 1, 0,
      /*is_actor_visit=*/false, history::kNoAppIdFilter, /*visit_id=*/10);

  QueryOptions options;
  MockHistoryServiceCall(u"regular-example", options, {non_actor_entry});

  mojom::QueryResultPtr results = RunQueryHistory("regular-example");
  ASSERT_TRUE(results);
  ASSERT_EQ(results->value.size(), 1u);
  EXPECT_FALSE(results->value[0]->is_actor_visit);

  histogram_tester.ExpectTotalCount("HistoryPage.CriticalActionsQueryTime", 0);
  histogram_tester.ExpectTotalCount(
      "HistoryPage.QueryHistoryTotalTime.WithCriticalActions", 0);
  histogram_tester.ExpectTotalCount(
      "HistoryPage.QueryHistoryTotalTime.WithoutCriticalActions", 1);
  histogram_tester.ExpectTotalCount("HistoryPage.CriticalActionsPerVisitCount",
                                    0);
}

TEST_F(BrowsingHistoryHandlerCriticalActionsTest,
       CriticalActionsEndToEndThroughRealService) {
  HistoryService* history_service = HistoryServiceFactory::GetForProfile(
      profile(), ServiceAccessType::EXPLICIT_ACCESS);
  ASSERT_NE(history_service, nullptr);

  const GURL kUrl("http://actor-example.com/page");
  const base::Time visit_time = base::Time::Now();
  HistoryAddPageArgs args;
  args.url = kUrl;
  args.time = visit_time;
  args.title = u"Actor Visit";
  args.visit_source = SOURCE_ACTOR;
  history_service->AddPage(args);

  base::CancelableTaskTracker tracker;
  base::test::TestFuture<QueryURLAndVisitsResult> url_future;
  history_service->QueryURLAndVisits(kUrl, VisitQuery404sPolicy::kInclude404s,
                                     url_future.GetCallback(), &tracker);
  ASSERT_TRUE(url_future.Get().success);
  ASSERT_EQ(url_future.Get().visits.size(), 1u);
  const VisitID visit_id = url_future.Get().visits[0].visit_id;

  service()->AddCriticalAction(
      CreateAction("e2e-action-id", visit_time, visit_id,
                   critical_actions::ActionType::kCredentialAccess));
  FlushDatabaseTasks();

  // Construct a real BrowsingHistoryHandler (not replacing its
  // BrowsingHistoryService with a mock) to verify CriticalActionFactory is
  // wired into BrowsingHistoryService end-to-end.
  MockHistoryPage mock_page;
  BrowsingHistoryHandler real_handler(
      mojo::PendingReceiver<history::mojom::PageHandler>(),
      mock_page.BindAndGetRemote(), profile(), web_contents());

  base::HistogramTester histogram_tester;
  base::test::TestFuture<history::mojom::QueryResultPtr> query_future;
  real_handler.QueryHistory("", 150, /*begin_timestamp=*/std::nullopt,
                            /*end_timestamp=*/std::nullopt,
                            /*include_user_visits=*/true,
                            /*include_actor_visits=*/true, /*client_ids=*/{},
                            /*domain=*/"", query_future.GetCallback());

  history::mojom::QueryResultPtr results = query_future.Take();
  ASSERT_TRUE(results);
  ASSERT_EQ(results->value.size(), 1u);
  ASSERT_EQ(results->value[0]->critical_actions.size(), 1u);
  EXPECT_EQ(results->value[0]->critical_actions[0]->id, "e2e-action-id");
  EXPECT_EQ(results->value[0]->critical_actions[0]->service_linkout_url,
            "chrome://password-manager/passwords/actor-example.com");

  histogram_tester.ExpectTotalCount("HistoryPage.CriticalActionsQueryTime", 1);
  histogram_tester.ExpectUniqueSample(
      "HistoryPage.CriticalActionsPerVisitCount", 1, 1);
  histogram_tester.ExpectTotalCount(
      "HistoryPage.QueryHistoryTotalTime.WithCriticalActions", 1);
}

// Tests that critical actions from earlier and current same-day visits to the
// same URL are shown on the single merged entry in reverse chronological order,
// each with its own visit's time, using a real `HistoryService` and
// `BrowsingHistoryService`.
TEST_F(BrowsingHistoryHandlerCriticalActionsTest,
       CriticalActionsFromEarlierSameDayVisitSameUrlAreShown) {
  HistoryService* local_history = UseRealHistoryServices();
  ASSERT_NE(local_history, nullptr);

  base::Time visit_time1 = PretendNow() - base::Minutes(20);
  base::Time visit_time2 = PretendNow();
  std::vector<VisitID> visit_ids =
      AddActorVisits(local_history, GURL("http://actor-example.com"),
                     {visit_time1, visit_time2});
  ASSERT_EQ(visit_ids.size(), 2u);

  // Log critical actions on both the earlier and current visits.
  service()->AddCriticalAction(CreateAction(
      "action-earlier-visit", visit_time1 + base::Seconds(5), visit_ids[0],
      critical_actions::ActionType::kCredentialAccess));
  service()->AddCriticalAction(
      CreateAction("action-later-visit", visit_time2 + base::Seconds(5),
                   visit_ids[1], critical_actions::ActionType::kDownload));
  FlushDatabaseTasks();

  base::HistogramTester histogram_tester;
  mojom::QueryResultPtr results = RunQueryHistory("");
  ASSERT_TRUE(results);
  ASSERT_EQ(results->value.size(), 1u);
  EXPECT_EQ(results->value[0]->time,
            visit_time2.InMillisecondsFSinceUnixEpoch());
  EXPECT_THAT(
      results->value[0]->critical_actions,
      testing::ElementsAre(
          CriticalActionInVisit("action-later-visit", visit_time2, true),
          CriticalActionInVisit("action-earlier-visit", visit_time1, true)));
  // The merged entry counts the actions of all its same-day visits.
  histogram_tester.ExpectUniqueSample(
      "HistoryPage.CriticalActionsPerVisitCount", 2, 1);
}

// Verifies that each critical action is marked with its visit, newest first:
// only a visit's first action has `is_first_in_visit`, and each action shows
// its visit's time rather than its own. The visits are seconds apart, so both
// groups show the same time but stay separate.
TEST_F(BrowsingHistoryHandlerCriticalActionsTest,
       CriticalActionsMarkedByVisitWithTimeOfDayVisited) {
  HistoryService* local_history = UseRealHistoryServices();
  ASSERT_NE(local_history, nullptr);

  const base::Time visit_time1 = PretendNow() - base::Minutes(10);
  const base::Time visit_time2 = visit_time1 + base::Seconds(20);
  const std::vector<VisitID> visit_ids =
      AddActorVisits(local_history, GURL("http://actor-example.com"),
                     {visit_time1, visit_time2});
  ASSERT_EQ(visit_ids.size(), 2u);
  // Each action is logged minutes after its visit started.
  service()->AddCriticalAction(
      CreateAction("visit1-action", visit_time1 + base::Minutes(1),
                   visit_ids[0], critical_actions::ActionType::kDownload));
  service()->AddCriticalAction(CreateAction(
      "visit2-action1", visit_time2 + base::Minutes(2), visit_ids[1],
      critical_actions::ActionType::kFormFillContactInfo));
  service()->AddCriticalAction(CreateAction(
      "visit2-action2", visit_time2 + base::Minutes(3), visit_ids[1],
      critical_actions::ActionType::kFormFillPayments));
  FlushDatabaseTasks();

  mojom::QueryResultPtr results = RunQueryHistory("");
  ASSERT_TRUE(results);
  ASSERT_EQ(results->value.size(), 1u);
  EXPECT_THAT(results->value[0]->critical_actions,
              testing::ElementsAre(
                  CriticalActionInVisit("visit2-action2", visit_time2, true),
                  CriticalActionInVisit("visit2-action1", visit_time2, false),
                  CriticalActionInVisit("visit1-action", visit_time1, true)));
  EXPECT_EQ(TimeOfDay(visit_time1), TimeOfDay(visit_time2));
}

// Tests that visits to the same URL on different days are not merged, and that
// each day's entry only shows the critical actions of its own visits, using a
// real `HistoryService` and `BrowsingHistoryService`.
TEST_F(BrowsingHistoryHandlerCriticalActionsTest,
       CriticalActionsFromDifferentDayVisitsSameUrlAreShownSeparately) {
  HistoryService* local_history = UseRealHistoryServices();
  ASSERT_NE(local_history, nullptr);

  // `PretendNow()` is 11:00 local time, so these are on consecutive days.
  base::Time previous_day_time = PretendNow() - base::Days(1);
  base::Time today_time = PretendNow();
  std::vector<VisitID> visit_ids =
      AddActorVisits(local_history, GURL("http://actor-example.com"),
                     {previous_day_time, today_time});
  ASSERT_EQ(visit_ids.size(), 2u);

  service()->AddCriticalAction(CreateAction(
      "action-previous-day", previous_day_time + base::Seconds(5), visit_ids[0],
      critical_actions::ActionType::kCredentialAccess));
  service()->AddCriticalAction(
      CreateAction("action-today", today_time + base::Seconds(5), visit_ids[1],
                   critical_actions::ActionType::kDownload));
  FlushDatabaseTasks();

  mojom::QueryResultPtr results = RunQueryHistory("");
  ASSERT_TRUE(results);
  ASSERT_EQ(results->value.size(), 2u);

  EXPECT_EQ(results->value[0]->time,
            today_time.InMillisecondsFSinceUnixEpoch());
  ASSERT_EQ(results->value[0]->critical_actions.size(), 1u);
  EXPECT_EQ(results->value[0]->critical_actions[0]->id, "action-today");

  EXPECT_EQ(results->value[1]->time,
            previous_day_time.InMillisecondsFSinceUnixEpoch());
  ASSERT_EQ(results->value[1]->critical_actions.size(), 1u);
  EXPECT_EQ(results->value[1]->critical_actions[0]->id, "action-previous-day");
}

TEST_F(BrowsingHistoryHandlerCriticalActionsTest,
       CanOpenChatReflectsNonEmptyConversationId) {
  base::Time visit_time = base::Time::Now();

  BrowsingHistoryService::HistoryEntry actor_entry =
      CreateHistoryEntry(visit_time, 42, /*is_actor_visit=*/true);
  actor_entry.critical_actions.push_back(
      CreateAction("action-without-conv", visit_time + base::Seconds(1), 42,
                   critical_actions::ActionType::kFormFill,
                   /*conversation_id=*/""));
  actor_entry.critical_actions.push_back(
      CreateAction("action-with-conv", visit_time, 42,
                   critical_actions::ActionType::kDownload, "c_conv_123"));

  QueryOptions options;
  MockHistoryServiceCall(u"actor-example", options, {actor_entry},
                         /*queried_critical_actions=*/true);

  mojom::QueryResultPtr results = RunQueryHistory("actor-example");
  ASSERT_TRUE(results);
  ASSERT_EQ(results->value.size(), 1u);
  ASSERT_EQ(results->value[0]->critical_actions.size(), 2u);
  EXPECT_EQ(results->value[0]->critical_actions[0]->id, "action-without-conv");
  EXPECT_FALSE(results->value[0]->critical_actions[0]->can_open_chat);
  EXPECT_EQ(results->value[0]->critical_actions[1]->id, "action-with-conv");
  EXPECT_TRUE(results->value[0]->critical_actions[1]->can_open_chat);
  EXPECT_EQ(results->value[0]->chat_linkout_action_id, "action-with-conv");
}

TEST_F(BrowsingHistoryHandlerCriticalActionsTest,
       ChatLinkoutActionIdEmptyWhenNoActionHasConversationId) {
  base::Time visit_time = base::Time::Now();
  BrowsingHistoryService::HistoryEntry actor_entry =
      CreateHistoryEntry(visit_time, 42, /*is_actor_visit=*/true);
  actor_entry.critical_actions.push_back(
      CreateAction("action-without-conv", visit_time, 42,
                   critical_actions::ActionType::kFormFill,
                   /*conversation_id=*/""));

  QueryOptions options;
  MockHistoryServiceCall(u"actor-example", options, {actor_entry},
                         /*queried_critical_actions=*/true);

  mojom::QueryResultPtr results = RunQueryHistory("actor-example");
  ASSERT_TRUE(results);
  ASSERT_EQ(results->value.size(), 1u);
  EXPECT_EQ(results->value[0]->chat_linkout_action_id, "");
}

TEST_F(BrowsingHistoryHandlerCriticalActionsTest,
       OpenCriticalActionConversationInvalidAction) {
  base::HistogramTester histogram_tester;
  base::test::TestFuture<history::mojom::OpenConversationResult> menu_future;
  handler()->OpenCriticalActionConversation(
      "non-existent-action", history::mojom::OpenConversationSource::kEntryMenu,
      menu_future.GetCallback());
  EXPECT_EQ(menu_future.Get(),
            history::mojom::OpenConversationResult::kErrorInvalidActionEntry);

  base::test::TestFuture<history::mojom::OpenConversationResult> row_future;
  handler()->OpenCriticalActionConversation(
      "", history::mojom::OpenConversationSource::kCriticalActionRow,
      row_future.GetCallback());
  EXPECT_EQ(row_future.Get(),
            history::mojom::OpenConversationResult::kErrorInvalidActionEntry);

  histogram_tester.ExpectUniqueSample(
      "CriticalActions.OpenConversationResult.EntryMenu",
      critical_actions::OpenConversationResult::kErrorInvalidActionEntry, 1);
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.OpenConversationResult.CriticalActionRow",
      critical_actions::OpenConversationResult::kErrorInvalidActionEntry, 1);
  histogram_tester.ExpectTotalCount(
      "CriticalActions.OpenConversation.HasConversationAnchor", 0);
}

TEST_F(BrowsingHistoryHandlerCriticalActionsTest,
       OpenCriticalActionConversationCallsLinkoutHandler) {
  critical_actions::CriticalActionEntry action;
  action.critical_action_id = "test-action-1";
  action.conversation_id = "c_test_conversation";
  action.timestamp = base::Time::Now();
  action.visit_id = 1001;
  action.action_type = critical_actions::ActionType::kDownload;
  service()->AddCriticalAction(action);

  base::HistogramTester histogram_tester;
  base::test::TestFuture<history::mojom::OpenConversationResult> future;
  handler()->OpenCriticalActionConversation(
      "test-action-1", history::mojom::OpenConversationSource::kEntryMenu,
      future.GetCallback());
  EXPECT_EQ(future.Get(),
            history::mojom::OpenConversationResult::kErrorInternal);
  histogram_tester.ExpectUniqueSample(
      "CriticalActions.OpenConversationResult.EntryMenu",
      critical_actions::OpenConversationResult::kErrorInternal, 1);
  // Not recorded for the entry menu.
  histogram_tester.ExpectTotalCount(
      "CriticalActions.OpenConversation.HasConversationAnchor", 0);
}

// Parameterized on whether the `enable_turn_id_based_chat_linkouts` param of
// `kCriticalActionHistory` is on.
class BrowsingHistoryHandlerChatLinkoutTest
    : public BrowsingHistoryHandlerCriticalActionsTest,
      public testing::WithParamInterface<bool> {
 public:
  BrowsingHistoryHandlerChatLinkoutTest()
      : BrowsingHistoryHandlerCriticalActionsTest(
            /*enable_turn_id_based_chat_linkouts=*/GetParam()) {}

 protected:
  // Arguments of a `GlicKeyedService::Invoke()` call.
  struct CapturedInvoke {
    std::optional<glic::ConversationId> conversation;
    std::optional<glic::mojom::InvocationSource> source;
  };

  // Arguments of the `Invoke()` calls so far.
  std::vector<CapturedInvoke> captured_invokes_;

  void SetUp() override {
    BrowsingHistoryHandlerCriticalActionsTest::SetUp();
    profile_manager_ = std::make_unique<TestingProfileManager>(
        TestingBrowserProcess::GetGlobal());
    ASSERT_TRUE(profile_manager_->SetUp());
    glic::GlicKeyedServiceFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating(
                       &BrowsingHistoryHandlerChatLinkoutTest::CreateGlicMock,
                       base::Unretained(this)));
    scoped_glic_bypass_.emplace();
    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                         &mock_tab_);
    // `GlicLinkoutHandler` refuses tabs of other profiles.
    ON_CALL(mock_tab_, GetProfile()).WillByDefault(testing::Return(profile()));
    // Records the arguments of every `Invoke()` call in `captured_invokes_`.
    ON_CALL(*mock_glic_service(), Invoke(_))
        .WillByDefault([this](glic::GlicInvokeOptions options) {
          CapturedInvoke& captured = captured_invokes_.emplace_back();
          captured.source = options.GetInvocationSource();
          if (const auto* conversation = std::get_if<glic::ConversationId>(
                  &options.target.conversation)) {
            captured.conversation = *conversation;
          }
          if (options.on_panel_opened) {
            std::move(options.on_panel_opened).Run();
          }
          return nullptr;
        });
  }

  void TearDown() override {
    scoped_glic_bypass_.reset();
    BrowsingHistoryHandlerCriticalActionsTest::TearDown();
    profile_manager_.reset();
  }

  std::unique_ptr<KeyedService> CreateGlicMock(
      content::BrowserContext* context) {
    Profile* p = Profile::FromBrowserContext(context);
    return std::make_unique<testing::NiceMock<glic::MockGlicKeyedService>>(
        p, IdentityManagerFactory::GetForProfile(p),
        profile_manager_->profile_manager(), &glic_profile_manager_, nullptr,
        nullptr);
  }

  glic::MockGlicKeyedService* mock_glic_service() {
    return static_cast<glic::MockGlicKeyedService*>(
        glic::GlicKeyedServiceFactory::GetGlicKeyedService(profile(),
                                                           /*create=*/true));
  }

  bool ActionLevelChatLinkoutsEnabled() const { return GetParam(); }

  // Adds a critical action with the given conversation and anchor IDs.
  void AddActionWithConversation(std::string_view id,
                                 std::string_view conversation_id,
                                 std::string_view conversation_anchor_id) {
    critical_actions::CriticalActionEntry action =
        CreateAction(id, base::Time::Now(), 1001,
                     critical_actions::ActionType::kDownload, conversation_id);
    action.conversation_anchor_id = std::string(conversation_anchor_id);
    service()->AddCriticalAction(action);
    FlushDatabaseTasks();
  }

  history::mojom::OpenConversationResult OpenConversation(
      std::string_view critical_action_id,
      history::mojom::OpenConversationSource source) {
    base::test::TestFuture<history::mojom::OpenConversationResult> future;
    handler()->OpenCriticalActionConversation(std::string(critical_action_id),
                                              source, future.GetCallback());
    return future.Get();
  }

  // Detaches `web_contents()` from its tab, so that the conversation can't be
  // opened.
  void RemoveTab() {
    web_contents()->RemoveUserData(
        tabs::TabLookupFromWebContents::UserDataKey());
  }

 private:
  std::optional<glic::GlicEnabling::ScopedBypassEnablementChecksForTesting>
      scoped_glic_bypass_;
  tabs::MockTabInterface mock_tab_;
  std::unique_ptr<TestingProfileManager> profile_manager_;
  glic::GlicProfileManager glic_profile_manager_;
};

// The entry menu behaves the same regardless of the action-level param: it
// opens the conversation at its default position even if the entry has an
// anchor.
TEST_P(BrowsingHistoryHandlerChatLinkoutTest,
       EntryMenuSourceForwardsAnchorOnlyWhenTurnIdEnabled) {
  AddActionWithConversation("action-menu", "c_conv_123", "r_turn_99");

  base::HistogramTester histogram_tester;
  EXPECT_EQ(
      OpenConversation("action-menu",
                       history::mojom::OpenConversationSource::kEntryMenu),
      history::mojom::OpenConversationResult::kSuccess);

  ASSERT_EQ(captured_invokes_.size(), 1u);
  const CapturedInvoke& captured = captured_invokes_[0];
  ASSERT_TRUE(captured.conversation.has_value());
  EXPECT_EQ(captured.conversation->conversation_id, "c_conv_123");
  EXPECT_EQ(captured.source,
            glic::mojom::InvocationSource::kHistoryPageChatLinkout);
  if (ActionLevelChatLinkoutsEnabled()) {
    EXPECT_EQ(captured.conversation->turn_id, "r_turn_99");
    histogram_tester.ExpectUniqueSample(
        "CriticalActions.OpenConversation.HasConversationAnchor", true, 1);
  } else {
    EXPECT_EQ(captured.conversation->turn_id, std::nullopt);
    histogram_tester.ExpectTotalCount(
        "CriticalActions.OpenConversation.HasConversationAnchor", 0);
  }

  histogram_tester.ExpectUniqueSample(
      "CriticalActions.OpenConversationResult.EntryMenu",
      critical_actions::OpenConversationResult::kSuccess, 1);
  histogram_tester.ExpectTotalCount(
      "CriticalActions.OpenConversationResult.CriticalActionRow", 0);
}

TEST_P(BrowsingHistoryHandlerChatLinkoutTest,
       EntryMenuSourceWithoutAnchorOpensConversationWithoutTurnId) {
  AddActionWithConversation("action-menu-legacy", "c_conv_legacy",
                            /*conversation_anchor_id=*/"");

  base::HistogramTester histogram_tester;
  EXPECT_EQ(
      OpenConversation("action-menu-legacy",
                       history::mojom::OpenConversationSource::kEntryMenu),
      history::mojom::OpenConversationResult::kSuccess);

  ASSERT_EQ(captured_invokes_.size(), 1u);
  const CapturedInvoke& captured = captured_invokes_[0];
  ASSERT_TRUE(captured.conversation.has_value());
  EXPECT_EQ(captured.conversation->conversation_id, "c_conv_legacy");
  EXPECT_EQ(captured.conversation->turn_id, std::nullopt);
  EXPECT_EQ(captured.source,
            glic::mojom::InvocationSource::kHistoryPageChatLinkout);
  if (ActionLevelChatLinkoutsEnabled()) {
    histogram_tester.ExpectUniqueSample(
        "CriticalActions.OpenConversation.HasConversationAnchor", false, 1);
  } else {
    histogram_tester.ExpectTotalCount(
        "CriticalActions.OpenConversation.HasConversationAnchor", 0);
  }
}

TEST_P(BrowsingHistoryHandlerChatLinkoutTest,
       EntryMenuSourceFailureAfterEntryRetrievedIsRecorded) {
  AddActionWithConversation("action-menu-fail", "c_conv_fail", "r_turn_7");
  RemoveTab();

  base::HistogramTester histogram_tester;
  EXPECT_EQ(
      OpenConversation("action-menu-fail",
                       history::mojom::OpenConversationSource::kEntryMenu),
      history::mojom::OpenConversationResult::kErrorInternal);
  EXPECT_TRUE(captured_invokes_.empty());

  histogram_tester.ExpectUniqueSample(
      "CriticalActions.OpenConversationResult.EntryMenu",
      critical_actions::OpenConversationResult::kErrorInternal, 1);
  histogram_tester.ExpectTotalCount(
      "CriticalActions.OpenConversationResult.CriticalActionRow", 0);
  if (ActionLevelChatLinkoutsEnabled()) {
    histogram_tester.ExpectUniqueSample(
        "CriticalActions.OpenConversation.HasConversationAnchor", true, 1);
  } else {
    histogram_tester.ExpectTotalCount(
        "CriticalActions.OpenConversation.HasConversationAnchor", 0);
  }
}

// With the action-level param on, a `kCriticalActionRow` request targets the
// anchored turn with the new invocation source. With it off, the browser
// doesn't rely on the renderer to withhold such requests: it falls back to the
// entry-menu behavior (no turn ID, existing invocation source), while still
// attributing the result to `kCriticalActionRow` in metrics.
TEST_P(BrowsingHistoryHandlerChatLinkoutTest,
       CriticalActionRowSourceForwardsAnchorOnlyWhenActionLevelEnabled) {
  AddActionWithConversation("action-row", "c_conv_456", "r_turn_42");

  base::HistogramTester histogram_tester;
  EXPECT_EQ(OpenConversation(
                "action-row",
                history::mojom::OpenConversationSource::kCriticalActionRow),
            history::mojom::OpenConversationResult::kSuccess);

  ASSERT_EQ(captured_invokes_.size(), 1u);
  const CapturedInvoke& captured = captured_invokes_[0];
  ASSERT_TRUE(captured.conversation.has_value());
  EXPECT_EQ(captured.conversation->conversation_id, "c_conv_456");
  if (ActionLevelChatLinkoutsEnabled()) {
    EXPECT_EQ(captured.conversation->turn_id, "r_turn_42");
    EXPECT_EQ(
        captured.source,
        glic::mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout);
    histogram_tester.ExpectUniqueSample(
        "CriticalActions.OpenConversation.HasConversationAnchor", true, 1);
  } else {
    EXPECT_EQ(captured.conversation->turn_id, std::nullopt);
    EXPECT_EQ(captured.source,
              glic::mojom::InvocationSource::kHistoryPageChatLinkout);
    histogram_tester.ExpectTotalCount(
        "CriticalActions.OpenConversation.HasConversationAnchor", 0);
  }

  histogram_tester.ExpectUniqueSample(
      "CriticalActions.OpenConversationResult.CriticalActionRow",
      critical_actions::OpenConversationResult::kSuccess, 1);
  histogram_tester.ExpectTotalCount(
      "CriticalActions.OpenConversationResult.EntryMenu", 0);
}

TEST_P(BrowsingHistoryHandlerChatLinkoutTest,
       CriticalActionRowSourceWithoutAnchorOpensConversationWithoutTurnId) {
  AddActionWithConversation("action-row-legacy", "c_conv_legacy",
                            /*conversation_anchor_id=*/"");

  base::HistogramTester histogram_tester;
  EXPECT_EQ(OpenConversation(
                "action-row-legacy",
                history::mojom::OpenConversationSource::kCriticalActionRow),
            history::mojom::OpenConversationResult::kSuccess);

  ASSERT_EQ(captured_invokes_.size(), 1u);
  const CapturedInvoke& captured = captured_invokes_[0];
  ASSERT_TRUE(captured.conversation.has_value());
  EXPECT_EQ(captured.conversation->conversation_id, "c_conv_legacy");
  EXPECT_EQ(captured.conversation->turn_id, std::nullopt);
  if (ActionLevelChatLinkoutsEnabled()) {
    histogram_tester.ExpectUniqueSample(
        "CriticalActions.OpenConversation.HasConversationAnchor", false, 1);
  } else {
    histogram_tester.ExpectTotalCount(
        "CriticalActions.OpenConversation.HasConversationAnchor", 0);
  }
}

// A `kCriticalActionRow` request whose entry exists but which can't be opened
// (here: `web_contents()` isn't in a tab) records the error under the
// `CriticalActionRow` suffix.
TEST_P(BrowsingHistoryHandlerChatLinkoutTest,
       CriticalActionRowSourceFailureAfterEntryRetrievedIsRecorded) {
  AddActionWithConversation("action-row-fail", "c_conv_fail", "r_turn_7");
  RemoveTab();

  base::HistogramTester histogram_tester;
  EXPECT_EQ(OpenConversation(
                "action-row-fail",
                history::mojom::OpenConversationSource::kCriticalActionRow),
            history::mojom::OpenConversationResult::kErrorInternal);
  EXPECT_TRUE(captured_invokes_.empty());

  histogram_tester.ExpectUniqueSample(
      "CriticalActions.OpenConversationResult.CriticalActionRow",
      critical_actions::OpenConversationResult::kErrorInternal, 1);
  histogram_tester.ExpectTotalCount(
      "CriticalActions.OpenConversationResult.EntryMenu", 0);
  // Recorded before the conversation is opened, so it includes failures.
  if (ActionLevelChatLinkoutsEnabled()) {
    histogram_tester.ExpectUniqueSample(
        "CriticalActions.OpenConversation.HasConversationAnchor", true, 1);
  } else {
    histogram_tester.ExpectTotalCount(
        "CriticalActions.OpenConversation.HasConversationAnchor", 0);
  }
}

TEST_P(BrowsingHistoryHandlerChatLinkoutTest,
       ChatLinkoutActionIdPrefersAnchoredActionWhenTurnIdEnabled) {
  base::Time visit_time = base::Time::Now();
  BrowsingHistoryService::HistoryEntry actor_entry =
      CreateHistoryEntry(visit_time, 42, /*is_actor_visit=*/true);
  actor_entry.critical_actions.push_back(
      CreateAction("action-unanchored", visit_time + base::Seconds(1), 42,
                   critical_actions::ActionType::kDownload, "c_conv_123"));
  critical_actions::CriticalActionEntry anchored =
      CreateAction("action-anchored", visit_time, 42,
                   critical_actions::ActionType::kFormFill, "c_conv_123");
  anchored.conversation_anchor_id = "r_turn_99";
  actor_entry.critical_actions.push_back(std::move(anchored));

  QueryOptions options;
  MockHistoryServiceCall(u"actor-example", options, {actor_entry},
                         /*queried_critical_actions=*/true);

  mojom::QueryResultPtr results = RunQueryHistory("actor-example");
  ASSERT_TRUE(results);
  ASSERT_EQ(results->value.size(), 1u);
  EXPECT_EQ(results->value[0]->chat_linkout_action_id,
            ActionLevelChatLinkoutsEnabled() ? "action-anchored"
                                             : "action-unanchored");
}

INSTANTIATE_TEST_SUITE_P(,
                         BrowsingHistoryHandlerChatLinkoutTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "ActionLevelEnabled"
                                             : "ActionLevelDisabled";
                         });

#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST_F(BrowsingHistoryHandlerTest,
       GetSyncedDevicesForFilteringPassesCorrectData) {
  std::vector<BrowsingHistoryService::ClientGroup> dummy_groups = {
      {.name = "Device 1", .is_local_device = true, .client_ids = {"id1"}},
      {.name = "Device 2",
       .is_local_device = false,
       .client_ids = {"id2", "id3"}},
  };

  EXPECT_CALL(*handler()->mock_service(), GetSyncedDevicesForFiltering())
      .WillOnce(testing::Return(dummy_groups));

  base::test::TestFuture<std::vector<history::mojom::DevicePtr>> future;
  handler()->GetSyncedDevicesForFiltering(future.GetCallback());

  const std::vector<history::mojom::DevicePtr>& devices = future.Get();
  ASSERT_EQ(devices.size(), 2u);
  EXPECT_EQ(devices[0]->name, "Device 1");
  EXPECT_TRUE(devices[0]->is_local_device);
  EXPECT_EQ(devices[0]->ids, std::vector<std::string>({"id1"}));
  EXPECT_EQ(devices[1]->name, "Device 2");
  EXPECT_FALSE(devices[1]->is_local_device);
  EXPECT_EQ(devices[1]->ids, std::vector<std::string>({"id2", "id3"}));
}

TEST_F(BrowsingHistoryHandlerTest, GetInitialIdentityStateAndUpdates) {
  base::test::TestFuture<history::mojom::HistoryIdentityStatePtr> future;
  handler()->GetInitialIdentityState(future.GetCallback());
  ASSERT_TRUE(future.Get());
  EXPECT_EQ(future.Get()->sign_in,
            history::mojom::HistorySignInState::kSignedOut);

  history::mojom::HistoryIdentityStatePtr updated_state;
  EXPECT_CALL(*mock_page(), OnIdentityStateChanged(_))
      .WillOnce([&](history::mojom::HistoryIdentityStatePtr state) {
        updated_state = std::move(state);
      });

  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(profile());
  signin::MakePrimaryAccountAvailable(identity_manager, "test@example.com",
                                      signin::ConsentLevel::kSignin);
  mock_page()->FlushForTesting();
  ASSERT_TRUE(updated_state);
  EXPECT_EQ(updated_state->sign_in,
            history::mojom::HistorySignInState::kSignedIn);
}

TEST_F(BrowsingHistoryHandlerTest, RecordSigninPendingOffered) {
  base::HistogramTester histogram_tester;
  handler()->RecordSigninPendingOffered(
      history::mojom::AccessPoint::kHistoryPage);
  histogram_tester.ExpectUniqueSample("Signin.SigninPending.Offered",
                                      signin_metrics::AccessPoint::kHistoryPage,
                                      1);
}

#if !BUILDFLAG(IS_ANDROID)
class BrowsingHistoryHandlerHatsSurveyTest
    : public BrowsingHistoryHandlerTest,
      public testing::WithParamInterface<
          std::tuple<bool, bool, bool, const char*, const base::Feature*>> {
 public:
  BrowsingHistoryHandlerHatsSurveyTest() {
    std::tie(history_page_improvements_enabled_, hats_feature_enabled_,
             should_launch_, hats_trigger_, hats_feature_) = GetParam();

    std::vector<base::test::FeatureRef> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;

    if (history_page_improvements_enabled_) {
      enabled_features.push_back(
          history::kBrowsingHistorySimilarVisitsGrouping);
    } else {
      disabled_features.push_back(
          history::kBrowsingHistorySimilarVisitsGrouping);
    }

    if (hats_feature_enabled_ && hats_feature_) {
      enabled_features.push_back(*hats_feature_);
    } else if (hats_feature_) {
      disabled_features.push_back(*hats_feature_);
    }

    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }

  void SetUp() override {
    BrowsingHistoryHandlerTest::SetUp();
    HatsServiceFactory::GetInstance()->SetTestingFactoryAndUse(
        profile(), base::BindRepeating(&BuildMockHatsService));
  }

 protected:
  bool history_page_improvements_enabled_;
  bool hats_feature_enabled_;
  bool should_launch_;
  const char* hats_trigger_;
  raw_ptr<const base::Feature> hats_feature_ = nullptr;
  base::test::ScopedFeatureList feature_list_;

 private:
  static std::unique_ptr<KeyedService> BuildMockHatsService(
      content::BrowserContext* context) {
    return std::make_unique<testing::StrictMock<MockHatsService>>(
        Profile::FromBrowserContext(context));
  }
};

TEST_P(BrowsingHistoryHandlerHatsSurveyTest, TriggersHatsSurvey) {
  auto* mock_hats_service = static_cast<MockHatsService*>(
      HatsServiceFactory::GetInstance()->GetForProfile(
          profile(),
          /*create_if_necessary=*/true));
  if (should_launch_) {
    EXPECT_CALL(
        *mock_hats_service,
        LaunchDelayedSurveyForWebContents(
            hats_trigger_, web_contents(), testing::_, testing::_, testing::_,
            testing::_, testing::_, testing::_, testing::_, testing::_));
  } else {
    EXPECT_CALL(*mock_hats_service,
                LaunchDelayedSurveyForWebContents(_, _, _, _, _, _, _, _, _, _))
        .Times(0);
  }

  // Re-create handler to pick up feature flags.
  auto mock_page = std::make_unique<MockHistoryPage>();
  auto handler = std::make_unique<BrowsingHistoryHandlerWithWebUIForTesting>(
      mojo::PendingReceiver<history::mojom::PageHandler>(),
      mock_page->BindAndGetRemote(), profile(), web_contents());
}

INSTANTIATE_TEST_SUITE_P(
    All,
    BrowsingHistoryHandlerHatsSurveyTest,
    testing::Values(
        std::make_tuple(
            /*history_page_improvements_enabled_=*/true,
            /*hats_feature_enabled_=*/true,
            /*should_launch_=*/true,
            /*hats_trigger_=*/kHatsSurveyTriggerHistoryPageExperiment,
            /*hats_feature_=*/
            &features::
                kHappinessTrackingSurveysForDesktopHistoryPageExperiment),
        std::make_tuple(
            /*history_page_improvements_enabled_=*/true,
            /*hats_feature_enabled_=*/false,
            /*should_launch_=*/false,
            /*hats_trigger_=*/kHatsSurveyTriggerHistoryPageExperiment,
            /*hats_feature_=*/
            &features::
                kHappinessTrackingSurveysForDesktopHistoryPageExperiment),
        std::make_tuple(
            /*history_page_improvements_enabled_=*/false,
            /*hats_feature_enabled_=*/true,
            /*should_launch_=*/true,
            /*hats_trigger_=*/kHatsSurveyTriggerHistoryPageControl,
            /*hats_feature_=*/
            &features::kHappinessTrackingSurveysForDesktopHistoryPageControl),
        std::make_tuple(
            /*history_page_improvements_enabled_=*/false,
            /*hats_feature_enabled_=*/false,
            /*should_launch_=*/false,
            /*hats_trigger_=*/kHatsSurveyTriggerHistoryPageControl,
            /*hats_feature_=*/
            &features::kHappinessTrackingSurveysForDesktopHistoryPageControl),
        // No trigger should be launched if the history actor state is swapped.
        std::make_tuple(
            /*history_page_improvements_enabled_=*/false,
            /*hats_feature_enabled_=*/true,
            /*should_launch_=*/false,
            /*hats_trigger_=*/kHatsSurveyTriggerHistoryPageExperiment,
            /*hats_feature_=*/
            &features::
                kHappinessTrackingSurveysForDesktopHistoryPageExperiment),
        std::make_tuple(
            /*history_page_improvements_enabled_=*/true,
            /*hats_feature_enabled_=*/true,
            /*should_launch_=*/false,
            /*hats_trigger_=*/kHatsSurveyTriggerHistoryPageControl,
            /*hats_feature_=*/
            &features::kHappinessTrackingSurveysForDesktopHistoryPageControl)));
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace history
