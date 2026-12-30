// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// History unit tests come in two flavors:
//
// 1. The more complicated style is that the unit test creates a full history
//    service. This spawns a background thread for the history backend, and
//    all communication is asynchronous. This is useful for testing more
//    complicated things or end-to-end behavior.
//
// 2. The simpler style is to create a history backend on this thread and
//    access it directly without a HistoryService object. This is much simpler
//    because communication is synchronous. Generally, sets should go through
//    the history backend (since there is a lot of logic) but gets can come
//    directly from the HistoryDatabase. This is because the backend generally
//    has no logic in the getter except threading stuff, which we don't want
//    to run.

#include "components/history/core/browser/history_service.h"

#include <stdint.h>

#include <algorithm>
#include <array>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/icu_test_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "components/favicon_base/favicon_types.h"
#include "components/favicon_base/favicon_usage_data.h"
#include "components/history/core/browser/download_row.h"
#include "components/history/core/browser/features.h"
#include "components/history/core/browser/history_backend.h"
#include "components/history/core/browser/history_client.h"
#include "components/history/core/browser/history_database_params.h"
#include "components/history/core/browser/history_db_task.h"
#include "components/history/core/browser/history_types.h"
#include "components/history/core/browser/journeys/journey.h"
#include "components/history/core/browser/journeys/journey_row.h"
#include "components/history/core/browser/keyword_search_term.h"
#include "components/history/core/browser/url_database.h"
#include "components/history/core/browser/visit_delegate.h"
#include "components/history/core/test/database_test_utils.h"
#include "components/history/core/test/history_client_fake_bookmarks.h"
#include "components/history/core/test/history_service_test_util.h"
#include "components/history/core/test/test_history_database.h"
#include "components/sync/model/data_type_controller_delegate.h"
#include "components/sync_device_info/device_info_tracker.h"
#include "components/sync_device_info/local_device_info_provider.h"
#include "components/version_info/channel.h"
#include "components/visitedlink/core/visited_link.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace history {

class TestVisitDelegate : public VisitDelegate {
 public:
  TestVisitDelegate() = default;
  ~TestVisitDelegate() override = default;

  // Implementation of VisitDelegate.
  bool Init(HistoryService* history_service) override { return true; }
  void AddURL(const GURL& url) override {}
  void AddURLs(const std::vector<GURL>& urls) override {}
  void DeleteURLs(const std::vector<GURL>& urls) override {}
  void DeleteAllURLs() override {}
  void AddVisitedLink(const VisitedLink& link) override;
  void DeleteVisitedLinks(const std::vector<VisitedLink>& links) override {}
  void DeleteAllVisitedLinks() override {}
  std::optional<uint64_t> GetOrAddOriginSalt(
      const url::Origin& origin) override {
    return std::nullopt;
  }

  bool visit_delegate_was_called() { return visit_delegate_was_called_; }

  base::WeakPtr<TestVisitDelegate> GetWeakPtr() {
    return weak_factory_.GetWeakPtr();
  }

  std::vector<VisitedLink> get_added_links() { return links_; }

  void set_add_complete_task(base::OnceClosure task) {
    DCHECK(add_complete_task_.is_null());
    add_complete_task_ = std::move(task);
  }

 private:
  // Set to true once `AddVisitedLink` is called.
  bool visit_delegate_was_called_ = false;
  // A mock of our partitioned hashtable.
  std::vector<VisitedLink> links_;
  // Task to be called once `AddVisitedLink` is called.
  base::OnceClosure add_complete_task_;
  base::WeakPtrFactory<TestVisitDelegate> weak_factory_{this};
};

void TestVisitDelegate::AddVisitedLink(const VisitedLink& link) {
  visit_delegate_was_called_ = true;
  links_.push_back(link);
  // Notify the unit test that the AddVisitedLink task has completed.
  if (!add_complete_task_.is_null()) {
    std::move(add_complete_task_).Run();
  }
}

class TestDeviceInfoTracker : public syncer::DeviceInfoTracker {
 public:
  bool IsSyncing() const override { return true; }
  const syncer::DeviceInfo* GetChromeDeviceInfo(
      const std::string& client_id) const override {
    return nullptr;
  }
  std::vector<const syncer::DeviceInfo*> GetAllDeviceInfo() const override {
    return {};
  }
  std::vector<const syncer::DeviceInfo*> GetAllChromeDeviceInfo()
      const override {
    return {};
  }
  void AddObserver(Observer* observer) override {}
  void RemoveObserver(Observer* observer) override {}
  absl::flat_hash_map<syncer::DeviceInfo::FormFactor, int>
  CountActiveDevicesByType() const override {
    return {};
  }
  void ForcePulseForTest() override {}
  bool IsRecentLocalCacheGuid(const std::string& cache_guid) const override {
    return false;
  }
};

class TestLocalDeviceInfoProvider : public syncer::LocalDeviceInfoProvider {
 public:
  version_info::Channel GetChannel() const override {
    return version_info::Channel::UNKNOWN;
  }
  const syncer::DeviceInfo* GetLocalDeviceInfo() const override {
    return nullptr;
  }
  base::CallbackListSubscription RegisterOnInitializedCallback(
      const base::RepeatingClosure& callback) override {
    return {};
  }
};

class HistoryServiceTest : public testing::Test {
 public:
  HistoryServiceTest() = default;
  ~HistoryServiceTest() override = default;

 protected:
  friend class BackendDelegate;

  // testing::Test
  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    history_dir_ = temp_dir_.GetPath().AppendASCII("HistoryServiceTest");
    ASSERT_TRUE(base::CreateDirectory(history_dir_));
    history_service_ = std::make_unique<history::HistoryService>();
    history_service_->Init(TestHistoryDatabaseParamsForPath(history_dir_));
  }

  void TearDown() override {
    if (history_service_) {
      CleanupHistoryService();
    }

    // Make sure we don't have any event pending that could disrupt the next
    // test.
    base::RunLoop().RunUntilIdle();
  }

  void CleanupHistoryService() {
    DCHECK(history_service_);

    base::RunLoop run_loop;
    history_service_->ClearCachedDataForContextID(0);
    history_service_->SetOnBackendDestroyTask(run_loop.QuitClosure());
    history_service_->Cleanup();
    history_service_.reset();

    // Wait for the backend class to terminate before deleting the files and
    // moving to the next test. Note: if this never terminates, somebody is
    // probably leaking a reference to the history backend, so it never calls
    // our destroy task.
    run_loop.Run();
  }

  // Fills the query_url_result_ structures with the information about the given
  // URL and whether the operation succeeded or not.
  bool QueryURLAndVisits(const GURL& url) {
    base::RunLoop run_loop;
    history_service_->QueryURLAndVisits(
        url, VisitQuery404sPolicy::kInclude404s,
        base::BindLambdaForTesting(
            [&](history::QueryURLAndVisitsResult result) {
              query_url_result_ = std::move(result);
              run_loop.Quit();
            }),
        &tracker_);
    run_loop.Run();  // Will be exited in SaveURLAndQuit.
    return query_url_result_.success;
  }

  // Fills in saved_redirects_ with the redirect information for the given URL,
  // returning true on success. False means the URL was not found.
  void QueryRedirectsFrom(const GURL& url) {
    base::RunLoop run_loop;
    history_service_->QueryRedirectsFrom(
        url,
        base::BindOnce(&HistoryServiceTest::OnRedirectQueryComplete,
                       base::Unretained(this), run_loop.QuitClosure()),
        &tracker_);
    run_loop.Run();  // Will be exited in *QueryComplete.
  }

  // Callback for QueryRedirects.
  void OnRedirectQueryComplete(base::OnceClosure done,
                               history::RedirectList redirects) {
    saved_redirects_ = std::move(redirects);
    std::move(done).Run();
  }

  void QueryMostVisitedURLs() {
    const int kResultCount = 20;

    base::RunLoop run_loop;
    history_service_->QueryMostVisitedURLs(
        kResultCount, base::BindLambdaForTesting([&](MostVisitedURLList urls) {
          most_visited_urls_ = urls;
          run_loop.Quit();
        }),
        &tracker_);
    run_loop.Run();  // Will be exited in callback on query complete.
  }

  void QueryMostRepeatedQueriesForKeyword(KeywordID keyword_id,
                                          size_t result_count) {
    base::RunLoop run_loop;
    history_service_->QueryMostRepeatedQueriesForKeyword(
        keyword_id, result_count,
        base::BindLambdaForTesting([&](KeywordSearchTermVisitList queries) {
          most_repeated_queries_ = std::move(queries);
          run_loop.Quit();
        }),
        &tracker_);
    run_loop.Run();  // Will be exited in callback on query complete.
  }

  void SetImportedFavicons(
      const favicon_base::FaviconUsageDataList& favicon_usage) {
    history_service_->SetImportedFavicons(favicon_usage);
  }

  void SetFaviconsOutOfDateForPage(const GURL& page_url) {
    history_service_->SetFaviconsOutOfDateForPage(page_url);
  }

  void CloneFaviconMappingsForPages(
      const GURL& page_url_to_read,
      const favicon_base::IconTypeSet& icon_types,
      const base::flat_set<GURL>& page_urls_to_write) {
    history_service_->CloneFaviconMappingsForPages(page_url_to_read, icon_types,
                                                   page_urls_to_write);
  }

  void MergeFavicon(const GURL& page_url,
                    const GURL& icon_url,
                    favicon_base::IconType icon_type,
                    scoped_refptr<base::RefCountedMemory> bitmap_data,
                    const gfx::Size& pixel_size) {
    history_service_->MergeFavicon(page_url, icon_url, icon_type, bitmap_data,
                                   pixel_size);
  }

  void GetFaviconsForURL(const GURL& page_url,
                         const favicon_base::IconTypeSet& icon_types,
                         const std::vector<int>& desired_sizes,
                         bool fallback_to_host,
                         favicon_base::FaviconResultsCallback callback) {
    history_service_->GetFaviconsForURL(page_url, icon_types, desired_sizes,
                                        fallback_to_host, std::move(callback),
                                        &tracker_);
  }

  void GetLargestFaviconForURL(
      const GURL& page_url,
      base::span<const favicon_base::IconTypeSet> icon_types,
      int minimum_size_in_pixels,
      favicon_base::FaviconRawBitmapCallback callback) {
    history_service_->GetLargestFaviconForURL(page_url, icon_types,
                                              minimum_size_in_pixels,
                                              std::move(callback), &tracker_);
  }

  base::ScopedTempDir temp_dir_;

  base::test::TaskEnvironment task_environment_;

  MostVisitedURLList most_visited_urls_;

  KeywordSearchTermVisitList most_repeated_queries_;

  // When non-NULL, this will be deleted on tear down and we will block until
  // the backend thread has completed. This allows tests for the history
  // service to use this feature, but other tests to ignore this.
  std::unique_ptr<history::HistoryService> history_service_;

  // names of the database files
  base::FilePath history_dir_;

  // Set by the redirect callback when we get data. You should be sure to
  // clear this before issuing a redirect request.
  history::RedirectList saved_redirects_;

  // For history requests.
  base::CancelableTaskTracker tracker_;

  // For saving URL info after a call to QueryURLAndVisits
  history::QueryURLAndVisitsResult query_url_result_;
};

// Simple test that removes a bookmark. This test exercises the code paths in
// History that block till BookmarkModel is loaded.
TEST_F(HistoryServiceTest, RemoveNotification) {
  ASSERT_TRUE(history_service_.get());

  // Add a URL.
  GURL url("http://www.google.com");

  history_service_->AddPage(url, base::Time::Now(), 0, 1, GURL(),
                            RedirectList(), ui::PAGE_TRANSITION_TYPED,
                            SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
                            false);

  // This won't actually delete the URL, rather it'll empty out the visits.
  // This triggers blocking on the BookmarkModel.
  history_service_->DeleteURLs({url});
}

TEST_F(HistoryServiceTest, QueryUrlIds) {
  ASSERT_TRUE(history_service_.get());

  const GURL url_a("http://www.a.com/");
  const GURL url_b("http://www.b.com/");
  const GURL url_unknown("http://www.unknown.com/");

  history_service_->AddPage(url_a, base::Time::Now(), 0, 0, GURL(),
                            history::RedirectList(), ui::PAGE_TRANSITION_LINK,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);
  history_service_->AddPage(url_b, base::Time::Now(), 0, 0, GURL(),
                            history::RedirectList(), ui::PAGE_TRANSITION_LINK,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);

  ASSERT_TRUE(QueryURLAndVisits(url_a));
  const URLID id_a = query_url_result_.row.id();
  ASSERT_NE(0, id_a);
  ASSERT_TRUE(QueryURLAndVisits(url_b));
  const URLID id_b = query_url_result_.row.id();
  ASSERT_NE(0, id_b);

  base::test::TestFuture<std::optional<std::vector<URLID>>> future;
  history_service_->QueryUrlIds({url_a, url_unknown, url_b},
                                future.GetCallback(), &tracker_);
  const std::optional<std::vector<URLID>> ids = future.Take();
  ASSERT_TRUE(ids.has_value());
  EXPECT_THAT(*ids, testing::ElementsAre(id_a, 0, id_b));
}

TEST_F(HistoryServiceTest, QueryUrlIdsEmpty) {
  ASSERT_TRUE(history_service_.get());
  base::test::TestFuture<std::optional<std::vector<URLID>>> future;
  history_service_->QueryUrlIds({}, future.GetCallback(), &tracker_);
  const std::optional<std::vector<URLID>> ids = future.Take();
  ASSERT_TRUE(ids.has_value());
  EXPECT_THAT(*ids, testing::IsEmpty());
}

TEST_F(HistoryServiceTest, AddPage) {
  ASSERT_TRUE(history_service_.get());
  // Add the page once from a child frame.
  const GURL test_url("http://www.google.com/");
  history_service_->AddPage(
      test_url, base::Time::Now(), 0, 0, GURL(), history::RedirectList(),
      ui::PAGE_TRANSITION_MANUAL_SUBFRAME, history::SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false);
  EXPECT_TRUE(QueryURLAndVisits(test_url));
  EXPECT_EQ(1, query_url_result_.row.visit_count());
  EXPECT_EQ(0, query_url_result_.row.typed_count());
  EXPECT_TRUE(
      query_url_result_.row.hidden());  // Hidden because of child frame.

  // Add the page once from the main frame (should unhide it).
  history_service_->AddPage(test_url, base::Time::Now(), 0, 0, GURL(),
                            history::RedirectList(), ui::PAGE_TRANSITION_LINK,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);
  EXPECT_TRUE(QueryURLAndVisits(test_url));
  EXPECT_EQ(2, query_url_result_.row.visit_count());  // Added twice.
  EXPECT_EQ(0, query_url_result_.row.typed_count());  // Never typed.
  EXPECT_FALSE(
      query_url_result_.row.hidden());  // Because loaded in main frame.
}

TEST_F(HistoryServiceTest, AddRedirect) {
  ASSERT_TRUE(history_service_.get());
  history::RedirectList first_redirects = {GURL("http://first.page.com/"),
                                           GURL("http://second.page.com/")};

  // Add the sequence of pages as a server with no referrer. Note that we need
  // to have a non-NULL page ID scope.
  history_service_->AddPage(first_redirects.back(), base::Time::Now(), 1, 0,
                            GURL(), first_redirects, ui::PAGE_TRANSITION_LINK,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, true);

  // The first page should be added once with a link visit type (because we set
  // LINK when we added the original URL, and a referrer of nowhere (0).
  EXPECT_TRUE(QueryURLAndVisits(first_redirects[0]));
  EXPECT_EQ(1, query_url_result_.row.visit_count());
  ASSERT_EQ(1U, query_url_result_.visits.size());
  int64_t first_visit = query_url_result_.visits[0].visit_id;
  EXPECT_TRUE(ui::PageTransitionTypeIncludingQualifiersIs(
      query_url_result_.visits[0].transition,
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_LINK |
                                ui::PAGE_TRANSITION_CHAIN_START)));
  EXPECT_EQ(0, query_url_result_.visits[0].referring_visit);  // No referrer.

  // The second page should be a server redirect type with a referrer of the
  // first page.
  EXPECT_TRUE(QueryURLAndVisits(first_redirects[1]));
  EXPECT_EQ(1, query_url_result_.row.visit_count());
  ASSERT_EQ(1U, query_url_result_.visits.size());
  int64_t second_visit = query_url_result_.visits[0].visit_id;
  EXPECT_TRUE(ui::PageTransitionTypeIncludingQualifiersIs(
      query_url_result_.visits[0].transition,
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_SERVER_REDIRECT |
                                ui::PAGE_TRANSITION_CHAIN_END)));
  EXPECT_EQ(first_visit, query_url_result_.visits[0].referring_visit);

  // Check that the redirect finding function successfully reports it.
  saved_redirects_.clear();
  QueryRedirectsFrom(first_redirects[0]);
  ASSERT_EQ(1U, saved_redirects_.size());
  EXPECT_EQ(first_redirects[1], saved_redirects_[0]);

  // Now add a client redirect from that second visit to a third, client
  // redirects are tracked by the RenderView prior to updating history,
  // so we pass in a CLIENT_REDIRECT qualifier to mock that behavior.
  history::RedirectList second_redirects = {first_redirects[1],
                                            GURL("http://last.page.com/")};
  history_service_->AddPage(
      second_redirects[1], base::Time::Now(), 1, 1, second_redirects[0],
      second_redirects,
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_LINK |
                                ui::PAGE_TRANSITION_CLIENT_REDIRECT),
      history::SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, true);

  // The last page (source of the client redirect) should NOT have an
  // additional visit added, because it was a client redirect (normally it
  // would). We should only have 1 left over from the first sequence.
  EXPECT_TRUE(QueryURLAndVisits(second_redirects[0]));
  EXPECT_EQ(1, query_url_result_.row.visit_count());

  // The final page should be set as a client redirect from the previous visit.
  EXPECT_TRUE(QueryURLAndVisits(second_redirects[1]));
  EXPECT_EQ(1, query_url_result_.row.visit_count());
  ASSERT_EQ(1U, query_url_result_.visits.size());
  EXPECT_TRUE(ui::PageTransitionTypeIncludingQualifiersIs(
      query_url_result_.visits[0].transition,
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_CLIENT_REDIRECT |
                                ui::PAGE_TRANSITION_CHAIN_END)));
  EXPECT_EQ(second_visit, query_url_result_.visits[0].referring_visit);
}

TEST_F(HistoryServiceTest, MakeIntranetURLsTyped) {
  ASSERT_TRUE(history_service_.get());

  // Add a non-typed visit to an intranet URL on an unvisited host.  This should
  // get promoted to a typed visit.
  const GURL test_url("http://intranet_host/path");
  history_service_->AddPage(test_url, base::Time::Now(), 0, 0, GURL(),
                            history::RedirectList(), ui::PAGE_TRANSITION_LINK,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);
  EXPECT_TRUE(QueryURLAndVisits(test_url));
  EXPECT_EQ(1, query_url_result_.row.visit_count());
  EXPECT_EQ(1, query_url_result_.row.typed_count());
  ASSERT_EQ(1U, query_url_result_.visits.size());
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
      query_url_result_.visits[0].transition, ui::PAGE_TRANSITION_TYPED));

  // Add more visits on the same host.  None of these should be promoted since
  // there is already a typed visit.

  // Different path.
  const GURL test_url2("http://intranet_host/different_path");
  history_service_->AddPage(test_url2, base::Time::Now(), 0, 0, GURL(),
                            history::RedirectList(), ui::PAGE_TRANSITION_LINK,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);
  EXPECT_TRUE(QueryURLAndVisits(test_url2));
  EXPECT_EQ(1, query_url_result_.row.visit_count());
  EXPECT_EQ(0, query_url_result_.row.typed_count());
  ASSERT_EQ(1U, query_url_result_.visits.size());
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
      query_url_result_.visits[0].transition, ui::PAGE_TRANSITION_LINK));

  // No path.
  const GURL test_url3("http://intranet_host/");
  history_service_->AddPage(test_url3, base::Time::Now(), 0, 0, GURL(),
                            history::RedirectList(), ui::PAGE_TRANSITION_LINK,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);
  EXPECT_TRUE(QueryURLAndVisits(test_url3));
  EXPECT_EQ(1, query_url_result_.row.visit_count());
  EXPECT_EQ(0, query_url_result_.row.typed_count());
  ASSERT_EQ(1U, query_url_result_.visits.size());
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
      query_url_result_.visits[0].transition, ui::PAGE_TRANSITION_LINK));

  // Different scheme.
  const GURL test_url4("https://intranet_host/");
  history_service_->AddPage(test_url4, base::Time::Now(), 0, 0, GURL(),
                            history::RedirectList(), ui::PAGE_TRANSITION_LINK,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);
  EXPECT_TRUE(QueryURLAndVisits(test_url4));
  EXPECT_EQ(1, query_url_result_.row.visit_count());
  EXPECT_EQ(0, query_url_result_.row.typed_count());
  ASSERT_EQ(1U, query_url_result_.visits.size());
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
      query_url_result_.visits[0].transition, ui::PAGE_TRANSITION_LINK));

  // Different transition.
  const GURL test_url5("http://intranet_host/another_path");
  history_service_->AddPage(
      test_url5, base::Time::Now(), 0, 0, GURL(), history::RedirectList(),
      ui::PAGE_TRANSITION_AUTO_BOOKMARK, history::SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false);
  EXPECT_TRUE(QueryURLAndVisits(test_url5));
  EXPECT_EQ(1, query_url_result_.row.visit_count());
  EXPECT_EQ(0, query_url_result_.row.typed_count());
  ASSERT_EQ(1U, query_url_result_.visits.size());
  EXPECT_TRUE(
      ui::PageTransitionCoreTypeIs(query_url_result_.visits[0].transition,
                                   ui::PAGE_TRANSITION_AUTO_BOOKMARK));

  // Original URL.
  history_service_->AddPage(test_url, base::Time::Now(), 0, 0, GURL(),
                            history::RedirectList(), ui::PAGE_TRANSITION_LINK,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);
  EXPECT_TRUE(QueryURLAndVisits(test_url));
  EXPECT_EQ(2, query_url_result_.row.visit_count());
  EXPECT_EQ(1, query_url_result_.row.typed_count());
  ASSERT_EQ(2U, query_url_result_.visits.size());
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
      query_url_result_.visits[1].transition, ui::PAGE_TRANSITION_LINK));

  // A redirect chain with an intranet URL at the head should be promoted.
  history::RedirectList redirects1 = {GURL("http://intranet1/path"),
                                      GURL("http://second1.com/"),
                                      GURL("http://third1.com/")};
  history_service_->AddPage(redirects1.back(), base::Time::Now(), 0, 0, GURL(),
                            redirects1, ui::PAGE_TRANSITION_LINK,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);
  EXPECT_TRUE(QueryURLAndVisits(redirects1.front()));
  EXPECT_EQ(1, query_url_result_.row.visit_count());
  EXPECT_EQ(1, query_url_result_.row.typed_count());
  ASSERT_EQ(1U, query_url_result_.visits.size());
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
      query_url_result_.visits[0].transition, ui::PAGE_TRANSITION_TYPED));

  // But a chain with an intranet URL at the tail should NOT be promoted.
  history::RedirectList redirects2 = {GURL("http://first2.com/"),
                                      GURL("http://second2.com/"),
                                      GURL("http://intranet2/path")};
  history_service_->AddPage(redirects2.back(), base::Time::Now(), 0, 0, GURL(),
                            redirects2, ui::PAGE_TRANSITION_LINK,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);
  EXPECT_TRUE(QueryURLAndVisits(redirects2.back()));
  EXPECT_EQ(1, query_url_result_.row.visit_count());
  EXPECT_EQ(0, query_url_result_.row.typed_count());
  ASSERT_EQ(1U, query_url_result_.visits.size());
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
      query_url_result_.visits[0].transition, ui::PAGE_TRANSITION_LINK));

  // Nor one with an intranet URL in the middle.
  history::RedirectList redirects3 = {GURL("http://first3.com/"),
                                      GURL("http://intranet3/path"),
                                      GURL("http://third3.com/")};
  history_service_->AddPage(redirects3.back(), base::Time::Now(), 0, 0, GURL(),
                            redirects3, ui::PAGE_TRANSITION_LINK,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);
  EXPECT_TRUE(QueryURLAndVisits(redirects3[1]));
  EXPECT_EQ(1, query_url_result_.row.visit_count());
  EXPECT_EQ(0, query_url_result_.row.typed_count());
  ASSERT_EQ(1U, query_url_result_.visits.size());
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
      query_url_result_.visits[0].transition, ui::PAGE_TRANSITION_LINK));
}

TEST_F(HistoryServiceTest, Typed) {
  const ContextID context_id = 1;

  ASSERT_TRUE(history_service_.get());

  // Add the page once as typed.
  const GURL test_url("http://www.google.com/");
  history_service_->AddPage(test_url, base::Time::Now(), context_id, 0, GURL(),
                            history::RedirectList(), ui::PAGE_TRANSITION_TYPED,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);
  EXPECT_TRUE(QueryURLAndVisits(test_url));

  // We should have the same typed & visit count.
  EXPECT_EQ(1, query_url_result_.row.visit_count());
  EXPECT_EQ(1, query_url_result_.row.typed_count());

  // Add the page again not typed.
  history_service_->AddPage(test_url, base::Time::Now(), context_id, 0, GURL(),
                            history::RedirectList(), ui::PAGE_TRANSITION_LINK,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);
  EXPECT_TRUE(QueryURLAndVisits(test_url));

  // The second time should not have updated the typed count.
  EXPECT_EQ(2, query_url_result_.row.visit_count());
  EXPECT_EQ(1, query_url_result_.row.typed_count());

  // Add the page again as a generated URL.
  history_service_->AddPage(
      test_url, base::Time::Now(), context_id, 0, GURL(),
      history::RedirectList(), ui::PAGE_TRANSITION_GENERATED,
      history::SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false);
  EXPECT_TRUE(QueryURLAndVisits(test_url));

  // This should have worked like a link click.
  EXPECT_EQ(3, query_url_result_.row.visit_count());
  EXPECT_EQ(1, query_url_result_.row.typed_count());

  // Add the page again as a reload.
  history_service_->AddPage(test_url, base::Time::Now(), context_id, 0, GURL(),
                            history::RedirectList(), ui::PAGE_TRANSITION_RELOAD,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);
  EXPECT_TRUE(QueryURLAndVisits(test_url));

  // This should not have incremented any visit counts.
  EXPECT_EQ(3, query_url_result_.row.visit_count());
  EXPECT_EQ(1, query_url_result_.row.typed_count());
}

TEST_F(HistoryServiceTest, SetTitle) {
  ASSERT_TRUE(history_service_.get());

  // Add a URL.
  const GURL existing_url("http://www.google.com/");
  history_service_->AddPage(existing_url, base::Time::Now(),
                            history::SOURCE_BROWSED);

  // Set some title.
  const std::u16string existing_title = u"Google";
  history_service_->SetPageTitle(existing_url, existing_title);

  // Make sure the title got set.
  EXPECT_TRUE(QueryURLAndVisits(existing_url));
  EXPECT_EQ(existing_title, query_url_result_.row.title());

  // set a title on a nonexistent page
  const GURL nonexistent_url("http://news.google.com/");
  const std::u16string nonexistent_title = u"Google News";
  history_service_->SetPageTitle(nonexistent_url, nonexistent_title);

  // Make sure nothing got written.
  EXPECT_FALSE(QueryURLAndVisits(nonexistent_url));
  EXPECT_EQ(std::u16string(), query_url_result_.row.title());

  // TODO(brettw) this should also test redirects, which get the title of the
  // destination page.
}

TEST_F(HistoryServiceTest, MostVisitedURLs) {
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(history_service_.get());

  const GURL url0("http://www.google0.com/");
  const GURL url1("http://www.google1.com/");
  const GURL url2("http://www.google2.com/");
  const GURL url3("http://www.google3.com/");
  const GURL url4("http://www.google4.com/");

  const ContextID context_id = 1;

  // Add two pages.
  history_service_->AddPage(url0, base::Time::Now(), context_id, 0, GURL(),
                            history::RedirectList(), ui::PAGE_TRANSITION_TYPED,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);
  history_service_->AddPage(url1, base::Time::Now(), context_id, 0, GURL(),
                            history::RedirectList(), ui::PAGE_TRANSITION_TYPED,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);

  QueryMostVisitedURLs();
  histogram_tester.ExpectTotalCount("History.QueryMostVisitedURLsTime", 1);

  EXPECT_EQ(2U, most_visited_urls_.size());
  EXPECT_EQ(url0, most_visited_urls_[0].url);
  EXPECT_EQ(url1, most_visited_urls_[1].url);

  // Add another page.
  history_service_->AddPage(url2, base::Time::Now(), context_id, 0, GURL(),
                            history::RedirectList(), ui::PAGE_TRANSITION_TYPED,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);

  QueryMostVisitedURLs();
  histogram_tester.ExpectTotalCount("History.QueryMostVisitedURLsTime", 2);

  EXPECT_EQ(3U, most_visited_urls_.size());
  EXPECT_EQ(url0, most_visited_urls_[0].url);
  EXPECT_EQ(url1, most_visited_urls_[1].url);
  EXPECT_EQ(url2, most_visited_urls_[2].url);

  // Revisit url2, making it the top URL.
  history_service_->AddPage(url2, base::Time::Now(), context_id, 0, GURL(),
                            history::RedirectList(), ui::PAGE_TRANSITION_TYPED,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);

  QueryMostVisitedURLs();
  histogram_tester.ExpectTotalCount("History.QueryMostVisitedURLsTime", 3);

  EXPECT_EQ(3U, most_visited_urls_.size());
  EXPECT_EQ(url2, most_visited_urls_[0].url);
  EXPECT_EQ(url0, most_visited_urls_[1].url);
  EXPECT_EQ(url1, most_visited_urls_[2].url);

  // Revisit url1, making it the top URL.
  history_service_->AddPage(url1, base::Time::Now(), context_id, 0, GURL(),
                            history::RedirectList(), ui::PAGE_TRANSITION_TYPED,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);

  QueryMostVisitedURLs();
  histogram_tester.ExpectTotalCount("History.QueryMostVisitedURLsTime", 4);

  EXPECT_EQ(3U, most_visited_urls_.size());
  EXPECT_EQ(url1, most_visited_urls_[0].url);
  EXPECT_EQ(url2, most_visited_urls_[1].url);
  EXPECT_EQ(url0, most_visited_urls_[2].url);

  // Visit url4 using redirects.
  history::RedirectList redirects = {url3, url4};
  history_service_->AddPage(url4, base::Time::Now(), context_id, 0, GURL(),
                            redirects, ui::PAGE_TRANSITION_TYPED,
                            history::SOURCE_BROWSED,
                            VisitResponseCodeCategory::kNot404, false);

  QueryMostVisitedURLs();
  histogram_tester.ExpectTotalCount("History.QueryMostVisitedURLsTime", 5);

  EXPECT_EQ(4U, most_visited_urls_.size());
  EXPECT_EQ(url1, most_visited_urls_[0].url);
  EXPECT_EQ(url2, most_visited_urls_[1].url);
  EXPECT_EQ(url0, most_visited_urls_[2].url);
  EXPECT_EQ(url3, most_visited_urls_[3].url);
}

TEST_F(HistoryServiceTest, QueryMostRepeatedQueriesForKeyword) {
  ASSERT_TRUE(history_service_.get());

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      history::kOrganicRepeatableQueries,
      {{history::kRepeatableQueriesMaxAgeDays.name, "4"},
       {history::kRepeatableQueriesMinVisitCount.name, "1"},
       {history::kRepeatableQueriesIgnoreDuplicateVisits.name, "true"}});

  const KeywordID first_keyword_id(1);
  const KeywordID second_keyword_id(2);

  struct PageData {
    const GURL url;
    const std::u16string term;
    base::Time time;
    const KeywordID keyword_id;
  };

  PageData page_1 = {GURL("http://www.search.com/?q=First"), u"First",
                     base::Time::Now() - base::Days(4), first_keyword_id};
  PageData page_2 = {GURL("http://www.search.com/?q=Second"), u"Second",
                     base::Time::Now() - base::Days(3), first_keyword_id};
  PageData page_3 = {GURL("http://www.search.com/?q=Second&foo=bar"), u"Second",
                     base::Time::Now() - base::Days(3), first_keyword_id};
  PageData page_4 = {GURL("http://www.search.com/?q=Fourth"), u"Fourth",
                     base::Time::Now() - base::Days(2), first_keyword_id};
  PageData page_5 = {GURL("http://www.search.com/?q=Fifth"), u"Fifth",
                     base::Time::Now() - base::Days(1), second_keyword_id};

  // Add first page from them first keyword.
  history_service_->AddPage(page_1.url, page_1.time, history::SOURCE_BROWSED);
  history_service_->SetKeywordSearchTermsForURL(page_1.url, page_1.keyword_id,
                                                page_1.term);

  // Add second page from the first keyword.
  history_service_->AddPage(page_2.url, page_2.time, history::SOURCE_BROWSED);
  history_service_->SetKeywordSearchTermsForURL(page_2.url, page_2.keyword_id,
                                                page_2.term);

  {
    base::HistogramTester histogram_tester;
    QueryMostRepeatedQueriesForKeyword(first_keyword_id, 1);

    ASSERT_EQ(1U, most_repeated_queries_.size());
    EXPECT_EQ(u"second", most_repeated_queries_[0]->normalized_term);
    EXPECT_EQ(1, most_repeated_queries_[0]->visit_count);

    histogram_tester.ExpectTotalCount("History.QueryMostRepeatedQueriesTimeV2",
                                      1);
  }

  // Add fourth page from the first keyword.
  history_service_->AddPage(page_4.url, page_4.time, history::SOURCE_BROWSED);
  history_service_->SetKeywordSearchTermsForURL(page_4.url, page_4.keyword_id,
                                                page_4.term);

  {
    base::HistogramTester histogram_tester;
    QueryMostRepeatedQueriesForKeyword(first_keyword_id, 1);

    ASSERT_EQ(1U, most_repeated_queries_.size());
    EXPECT_EQ(u"fourth", most_repeated_queries_[0]->normalized_term);
    EXPECT_EQ(1, most_repeated_queries_[0]->visit_count);

    histogram_tester.ExpectTotalCount("History.QueryMostRepeatedQueriesTimeV2",
                                      1);
  }

  // Revisit second page from the first keyword, making it the top page.
  history_service_->AddPage(page_2.url, page_2.time, history::SOURCE_BROWSED);
  history_service_->SetKeywordSearchTermsForURL(page_2.url, page_2.keyword_id,
                                                page_2.term);

  {
    base::HistogramTester histogram_tester;
    QueryMostRepeatedQueriesForKeyword(first_keyword_id, 1);

    ASSERT_EQ(1U, most_repeated_queries_.size());
    EXPECT_EQ(u"second", most_repeated_queries_[0]->normalized_term);
    EXPECT_EQ(2, most_repeated_queries_[0]->visit_count);

    histogram_tester.ExpectTotalCount("History.QueryMostRepeatedQueriesTimeV2",
                                      1);
  }

  // Add third page from the first keyword. This is considered a duplicative
  // vist and will be ignored. This does not change the top page.
  history_service_->AddPage(page_3.url, page_3.time, history::SOURCE_BROWSED);
  history_service_->SetKeywordSearchTermsForURL(page_3.url, page_3.keyword_id,
                                                page_3.term);

  {
    base::HistogramTester histogram_tester;
    QueryMostRepeatedQueriesForKeyword(first_keyword_id, 1);

    ASSERT_EQ(1U, most_repeated_queries_.size());
    EXPECT_EQ(u"second", most_repeated_queries_[0]->normalized_term);
    EXPECT_EQ(2, most_repeated_queries_[0]->visit_count);

    histogram_tester.ExpectTotalCount("History.QueryMostRepeatedQueriesTimeV2",
                                      1);
  }

  // Add fifth page from the second keyword. This does not change the top page.
  history_service_->AddPage(page_5.url, page_5.time, history::SOURCE_BROWSED);
  history_service_->SetKeywordSearchTermsForURL(page_5.url, page_5.keyword_id,
                                                page_5.term);

  {
    base::HistogramTester histogram_tester;
    QueryMostRepeatedQueriesForKeyword(first_keyword_id, 1);

    ASSERT_EQ(1U, most_repeated_queries_.size());
    EXPECT_EQ(u"second", most_repeated_queries_[0]->normalized_term);
    EXPECT_EQ(2, most_repeated_queries_[0]->visit_count);

    histogram_tester.ExpectTotalCount("History.QueryMostRepeatedQueriesTimeV2",
                                      1);
  }
}

namespace {

// A HistoryDBTask implementation. Each time RunOnDBThread is invoked
// invoke_count is increment. When invoked kWantInvokeCount times, true is
// returned from RunOnDBThread which should stop RunOnDBThread from being
// invoked again. When DoneRunOnMainThread is invoked, done_invoked is set to
// true.
class HistoryDBTaskImpl : public HistoryDBTask {
 public:
  static const int kWantInvokeCount;

  HistoryDBTaskImpl(int* invoke_count,
                    bool* done_invoked,
                    base::OnceClosure quit_closure)
      : invoke_count_(invoke_count),
        done_invoked_(done_invoked),
        quit_closure_(std::move(quit_closure)) {}

  HistoryDBTaskImpl(const HistoryDBTaskImpl&) = delete;
  HistoryDBTaskImpl& operator=(const HistoryDBTaskImpl&) = delete;

  bool RunOnDBThread(HistoryBackend* backend, HistoryDatabase* db) override {
    return (++*invoke_count_ == kWantInvokeCount);
  }

  void DoneRunOnMainThread() override {
    *done_invoked_ = true;
    std::move(quit_closure_).Run();
  }

  raw_ptr<int> invoke_count_;
  raw_ptr<bool> done_invoked_;

 private:
  ~HistoryDBTaskImpl() override = default;
  base::OnceClosure quit_closure_;
};

// static
const int HistoryDBTaskImpl::kWantInvokeCount = 2;

}  // namespace

// Tests that DeleteMatchingURLsForKeyword() synchronously deletes the case and
// whitespace variants of the term from the in-memory database, and only those.
TEST_F(HistoryServiceTest,
       DeleteMatchingURLsForKeywordUpdatesInMemoryDatabase) {
  ASSERT_TRUE(history_service_.get());
  const KeywordID keyword_id(1);
  const KeywordID other_keyword_id(2);
  struct {
    GURL url;
    KeywordID keyword_id;
    std::u16string term;
  } const searches[] = {
      {GURL("https://www.search.com/?q=Foo+Bar"), keyword_id, u"Foo Bar"},
      {GURL("https://www.search.com/?q=+FOO++bar+"), keyword_id, u" FOO  bar "},
      {GURL("https://www.search.com/?q=foo"), keyword_id, u"foo"},
      {GURL("https://www.other.com/?q=Foo+Bar"), other_keyword_id, u"Foo Bar"},
  };
  for (const auto& search : searches) {
    history_service_->AddPage(search.url, base::Time::Now(), SOURCE_BROWSED);
    history_service_->SetKeywordSearchTermsForURL(search.url, search.keyword_id,
                                                  search.term);
  }
  BlockUntilHistoryProcessesPendingRequests(history_service_.get());

  URLDatabase* in_memory_db = history_service_->InMemoryDatabase();
  ASSERT_TRUE(in_memory_db);
  auto count_rows = [&](KeywordID id, const std::u16string& normalized_term) {
    std::vector<KeywordSearchTermRow> rows;
    EXPECT_TRUE(in_memory_db->GetKeywordSearchTermRowsForNormalizedTerm(
        id, normalized_term, rows));
    return rows.size();
  };
  ASSERT_EQ(2u, count_rows(keyword_id, u"foo bar"));

  history_service_->DeleteMatchingURLsForKeyword(keyword_id, u"FOO  bar");

  EXPECT_EQ(0u, count_rows(keyword_id, u"foo bar"));
  EXPECT_EQ(1u, count_rows(keyword_id, u"foo"));
  EXPECT_EQ(1u, count_rows(other_keyword_id, u"foo bar"));

  BlockUntilHistoryProcessesPendingRequests(history_service_.get());

  EXPECT_FALSE(QueryURLAndVisits(searches[0].url));
  EXPECT_FALSE(QueryURLAndVisits(searches[1].url));
  EXPECT_TRUE(QueryURLAndVisits(searches[2].url));
  EXPECT_TRUE(QueryURLAndVisits(searches[3].url));
  EXPECT_EQ(0, in_memory_db->GetRowForURL(searches[0].url, nullptr));
  EXPECT_EQ(0, in_memory_db->GetRowForURL(searches[1].url, nullptr));
  EXPECT_NE(0, in_memory_db->GetRowForURL(searches[2].url, nullptr));
  EXPECT_NE(0, in_memory_db->GetRowForURL(searches[3].url, nullptr));
}

// Tests that DeleteMatchingURLsForKeyword() deletes rows recorded under a UI
// locale with different case mapping (e.g. Turkish 'I' -> 'ı') from both the
// in-memory and on-disk databases after switching locales.
TEST_F(HistoryServiceTest, DeleteMatchingURLsForKeywordAcrossLocaleChange) {
  ASSERT_TRUE(history_service_.get());
  const KeywordID keyword_id(1);
  const GURL turkish_url("https://www.search.com/?q=I++foo");
  const GURL other_url("https://www.search.com/?q=other");

  {
    base::test::ScopedRestoreICUDefaultLocale turkish_locale("tr");
    history_service_->AddPage(turkish_url, base::Time::Now(), SOURCE_BROWSED);
    history_service_->SetKeywordSearchTermsForURL(turkish_url, keyword_id,
                                                  u"I  foo");
    history_service_->AddPage(other_url, base::Time::Now(), SOURCE_BROWSED);
    history_service_->SetKeywordSearchTermsForURL(other_url, keyword_id,
                                                  u"other");
    // Drain the backend thread before restoring the ICU locale.
    BlockUntilHistoryProcessesPendingRequests(history_service_.get());
  }

  URLDatabase* in_memory_db = history_service_->InMemoryDatabase();
  ASSERT_TRUE(in_memory_db);
  const URLID turkish_url_id = in_memory_db->GetRowForURL(turkish_url, nullptr);
  ASSERT_NE(0, turkish_url_id);
  KeywordSearchTermRow stored;
  ASSERT_TRUE(in_memory_db->GetKeywordSearchTermRow(turkish_url_id, &stored));
  ASSERT_EQ(u"\u0131 foo", stored.normalized_term);

  {
    base::test::ScopedRestoreICUDefaultLocale english_locale("en_US");
    history_service_->DeleteMatchingURLsForKeyword(keyword_id, u"I foo");

    // Synchronously removed from the in-memory DB despite the locale change.
    EXPECT_FALSE(
        in_memory_db->GetKeywordSearchTermRow(turkish_url_id, nullptr));

    // Drain the backend thread before restoring the ICU locale.
    BlockUntilHistoryProcessesPendingRequests(history_service_.get());
  }

  EXPECT_FALSE(QueryURLAndVisits(turkish_url));
  EXPECT_TRUE(QueryURLAndVisits(other_url));
  EXPECT_EQ(0, in_memory_db->GetRowForURL(turkish_url, nullptr));
  EXPECT_NE(0, in_memory_db->GetRowForURL(other_url, nullptr));
}

TEST_F(HistoryServiceTest, HistoryDBTask) {
  ASSERT_TRUE(history_service_.get());
  base::CancelableTaskTracker task_tracker;
  int invoke_count = 0;
  bool done_invoked = false;
  base::RunLoop loop;
  history_service_->ScheduleDBTask(
      FROM_HERE,
      std::unique_ptr<history::HistoryDBTask>(new HistoryDBTaskImpl(
          &invoke_count, &done_invoked, loop.QuitWhenIdleClosure())),
      &task_tracker);
  // Run the message loop. When HistoryDBTaskImpl::DoneRunOnMainThread runs,
  // it will stop the message loop. If the test hangs here, it means
  // DoneRunOnMainThread isn't being invoked correctly.
  loop.Run();
  CleanupHistoryService();
  // WARNING: history has now been deleted.
  history_service_.reset();
  ASSERT_EQ(HistoryDBTaskImpl::kWantInvokeCount, invoke_count);
  ASSERT_TRUE(done_invoked);
}

TEST_F(HistoryServiceTest, HistoryDBTaskCanceled) {
  ASSERT_TRUE(history_service_.get());
  base::CancelableTaskTracker task_tracker;
  int invoke_count = 0;
  bool done_invoked = false;
  history_service_->ScheduleDBTask(
      FROM_HERE,
      std::unique_ptr<history::HistoryDBTask>(new HistoryDBTaskImpl(
          &invoke_count, &done_invoked, base::DoNothing())),
      &task_tracker);
  task_tracker.TryCancelAll();
  CleanupHistoryService();
  // WARNING: history has now been deleted.
  history_service_.reset();
  ASSERT_FALSE(done_invoked);
}

// Helper to add a page at specified point of time.
void AddPageAtTime(HistoryService* history,
                   const std::string& url_spec,
                   base::Time time_in_the_past,
                   bool is_404 = false) {
  HistoryAddPageArgs add_page_args;
  add_page_args.url = GURL(url_spec);
  add_page_args.time = time_in_the_past;
  add_page_args.transition = ui::PAGE_TRANSITION_LINK;
  add_page_args.visit_source = history::SOURCE_BROWSED;
  add_page_args.hidden = is_404;
  add_page_args.response_code_category =
      is_404 ? VisitResponseCodeCategory::k404
             : VisitResponseCodeCategory::kNot404;
  add_page_args.context_annotations =
      std::make_optional<VisitContextAnnotations::OnVisitFields>(
          {.response_code = is_404 ? 404 : 200});
  history->AddPage(add_page_args);
}

void AddPageInThePast(HistoryService* history,
                      const std::string& url_spec,
                      int days_back,
                      bool is_404 = false) {
  base::Time time_in_the_past = base::Time::Now() - base::Days(days_back);
  AddPageAtTime(history, url_spec, time_in_the_past, is_404);
}

// Helper to add a synced page at a specified day in the past.
void AddSyncedPageInThePast(HistoryService* history,
                            const std::string& url_spec,
                            int days_back) {
  base::Time time_in_the_past = base::Time::Now() - base::Days(days_back);
  history->AddPage(GURL(url_spec), time_in_the_past, 0, 0, GURL(),
                   history::RedirectList(), ui::PAGE_TRANSITION_LINK,
                   history::SOURCE_SYNCED, VisitResponseCodeCategory::kNot404,
                   false);
}

// Helper to add a page with specified days back in the past.
base::Time GetTimeInThePast(base::Time base_time,
                            int days_back,
                            int hours_since_midnight,
                            int minutes = 0,
                            int seconds = 0) {
  base::Time past_midnight = base_time.LocalMidnightWithOffset(-days_back);

  return past_midnight + base::Hours(hours_since_midnight) +
         base::Minutes(minutes) + base::Seconds(seconds);
}

DomainDiversityResults GetDomainDiversityHelper(
    HistoryService* history,
    base::Time begin_time,
    base::Time end_time,
    DomainMetricBitmaskType metric_type_bitmask,
    VisitQuery404sPolicy policy_for_404_visits,
    base::CancelableTaskTracker* tracker) {
  base::RunLoop run_loop;
  base::TimeDelta dst_rounding_offset = base::Hours(4);

  // Compute the number of days to report metrics for.
  int number_of_days = 0;
  if (begin_time < end_time) {
    number_of_days = (end_time.LocalMidnight() - begin_time.LocalMidnight() +
                      dst_rounding_offset)
                         .InDaysFloored();
  }

  DomainDiversityResults results;
  history->GetDomainDiversity(
      end_time, number_of_days, metric_type_bitmask, policy_for_404_visits,
      base::BindLambdaForTesting([&](DomainDiversityResults result) {
        results = result;
        run_loop.Quit();
      }),
      tracker);
  run_loop.Run();
  return results;
}

// Test one domain visit metric. A negative value indicates that an invalid
// metric is expected.
void TestDomainMetric(const std::optional<DomainMetricCountType>& metric,
                      int expected) {
  if (expected >= 0) {
    ASSERT_TRUE(metric.has_value());
    EXPECT_EQ(expected, metric.value().count);
  } else {
    EXPECT_FALSE(metric.has_value());
  }
}

// Test a set of 1-day, 7-day and 28-day domain visit metrics.
void TestDomainMetricSet(const DomainMetricSet& metric_set,
                         int expected_one_day_metric,
                         int expected_seven_day_metric,
                         int expected_twenty_eight_day_metric) {
  TestDomainMetric(metric_set.one_day_metric, expected_one_day_metric);
  TestDomainMetric(metric_set.seven_day_metric, expected_seven_day_metric);
  TestDomainMetric(metric_set.twenty_eight_day_metric,
                   expected_twenty_eight_day_metric);
}

TEST_F(HistoryServiceTest, GetDomainDiversityShortBasetimeRange) {
  HistoryService* history = history_service_.get();
  ASSERT_TRUE(history);

  base::Time query_time = base::Time::Now();

  // Make sure `query_time` is at least some time past the midnight so that
  // some domain visits can be inserted between `query_time` and midnight
  // for testing.
  query_time =
      std::max(query_time.LocalMidnight() + base::Minutes(10), query_time);

  AddPageAtTime(history, "http://www.google.com/",
                GetTimeInThePast(query_time, /*days_back=*/2,
                                 /*hours_since_midnight=*/12));
  AddPageAtTime(history, "http://www.gmail.com/",
                GetTimeInThePast(query_time, 2, 13));
  AddPageAtTime(history, "http://www.gmail.com/foo",
                GetTimeInThePast(query_time, 2, 14));
  AddPageAtTime(history, "http://images.google.com/foo",
                GetTimeInThePast(query_time, 1, 7));

  // Domains visited on the query day will not be included in the result.
  AddPageAtTime(history, "http://www.youtube.com/", query_time.LocalMidnight());
  AddPageAtTime(history, "http://www.chromium.com/",
                query_time.LocalMidnight() + base::Minutes(5));
  AddPageAtTime(history, "http://www.youtube.com/", query_time);

  // IP addresses, empty strings, non-TLD's should not be counted
  // as domains.
  AddPageAtTime(history, "127.0.0.1", GetTimeInThePast(query_time, 1, 8));
  AddPageAtTime(history, "", GetTimeInThePast(query_time, 1, 13));
  AddPageAtTime(history, "http://localhost/",
                GetTimeInThePast(query_time, 1, 8));
  AddPageAtTime(history, "http://ak/", GetTimeInThePast(query_time, 1, 14));

  // Should return empty result if `begin_time` == `end_time`.
  auto results = GetDomainDiversityHelper(
      history, query_time, query_time,
      history::kEnableLast1DayMetric | history::kEnableLast7DayMetric |
          history::kEnableLast28DayMetric,
      VisitQuery404sPolicy::kInclude404s, &tracker_);
  EXPECT_EQ(0u, results.size());

  // Metrics will be computed for each of the 4 continuous midnights.
  results = GetDomainDiversityHelper(
      history, GetTimeInThePast(query_time, 4, 0), query_time,
      history::kEnableLast1DayMetric | history::kEnableLast7DayMetric |
          history::kEnableLast28DayMetric,
      VisitQuery404sPolicy::kInclude404s, &tracker_);

  ASSERT_EQ(4u, results.size());

  TestDomainMetricSet(results[0], 1, 2, 2);
  TestDomainMetricSet(results[1], 2, 2, 2);
  TestDomainMetricSet(results[2], 0, 0, 0);
  TestDomainMetricSet(results[3], 0, 0, 0);
}

TEST_F(HistoryServiceTest, GetDomainDiversityLongBasetimeRange) {
  HistoryService* history = history_service_.get();
  ASSERT_TRUE(history);

  base::Time query_time = base::Time::Now();

  AddPageAtTime(history, "http://www.google.com/",
                GetTimeInThePast(query_time, /*days_back=*/90,
                                 /*hours_since_midnight=*/6));
  AddPageAtTime(history, "http://maps.google.com/",
                GetTimeInThePast(query_time, 34, 6));
  AddPageAtTime(history, "http://www.google.com/",
                GetTimeInThePast(query_time, 31, 4));
  AddPageAtTime(history, "https://www.google.co.uk/",
                GetTimeInThePast(query_time, 14, 5));
  AddPageAtTime(history, "http://www.gmail.com/",
                GetTimeInThePast(query_time, 10, 13));
  AddPageAtTime(history, "http://www.chromium.org/foo",
                GetTimeInThePast(query_time, 7, 14));
  AddPageAtTime(history, "https://www.youtube.com/",
                GetTimeInThePast(query_time, 2, 12));
  AddPageAtTime(history, "https://www.youtube.com/foo",
                GetTimeInThePast(query_time, 2, 12));
  AddPageAtTime(history, "https://www.chromium.org/",
                GetTimeInThePast(query_time, 1, 13));
  AddPageAtTime(history, "https://www.google.com/",
                GetTimeInThePast(query_time, 1, 13));

  auto results = GetDomainDiversityHelper(
      history, GetTimeInThePast(query_time, 10, 12), query_time,
      history::kEnableLast1DayMetric | history::kEnableLast7DayMetric |
          history::kEnableLast28DayMetric,
      VisitQuery404sPolicy::kInclude404s, &tracker_);
  // Only up to seven days will be considered.
  ASSERT_EQ(7u, results.size());

  TestDomainMetricSet(results[0], 2, 3, 5);
  TestDomainMetricSet(results[1], 1, 2, 4);
  TestDomainMetricSet(results[2], 0, 1, 3);
  TestDomainMetricSet(results[3], 0, 2, 4);
  TestDomainMetricSet(results[4], 0, 2, 4);
  TestDomainMetricSet(results[5], 0, 2, 4);
  TestDomainMetricSet(results[6], 1, 2, 4);
}

TEST_F(HistoryServiceTest, GetDomainDiversityBitmaskTest) {
  HistoryService* history = history_service_.get();
  ASSERT_TRUE(history);

  base::Time query_time = base::Time::Now();

  AddPageAtTime(history, "http://www.google.com/",
                GetTimeInThePast(query_time, /*days_back=*/28,
                                 /*hours_since_midnight=*/6));
  AddPageAtTime(history, "http://www.youtube.com/",
                GetTimeInThePast(query_time, 7, 6));
  AddPageAtTime(history, "http://www.chromium.com/",
                GetTimeInThePast(query_time, 1, 4));

  auto results = GetDomainDiversityHelper(
      history, GetTimeInThePast(query_time, 7, 12), query_time,
      history::kEnableLast1DayMetric | history::kEnableLast7DayMetric,
      VisitQuery404sPolicy::kInclude404s, &tracker_);
  ASSERT_EQ(7u, results.size());

  TestDomainMetricSet(results[0], 1, 2, -1);
  TestDomainMetricSet(results[1], 0, 1, -1);
  TestDomainMetricSet(results[2], 0, 1, -1);
  TestDomainMetricSet(results[3], 0, 1, -1);
  TestDomainMetricSet(results[4], 0, 1, -1);
  TestDomainMetricSet(results[5], 0, 1, -1);
  TestDomainMetricSet(results[6], 1, 1, -1);

  results = GetDomainDiversityHelper(
      history, GetTimeInThePast(query_time, 6, 12), query_time,
      history::kEnableLast28DayMetric | history::kEnableLast7DayMetric,
      VisitQuery404sPolicy::kInclude404s, &tracker_);

  ASSERT_EQ(6u, results.size());

  TestDomainMetricSet(results[0], -1, 2, 3);
  TestDomainMetricSet(results[1], -1, 1, 2);
  TestDomainMetricSet(results[2], -1, 1, 2);
  TestDomainMetricSet(results[3], -1, 1, 2);
  TestDomainMetricSet(results[4], -1, 1, 2);
  TestDomainMetricSet(results[5], -1, 1, 2);
}

TEST_F(HistoryServiceTest, GetDomainDiversity404sTest) {
  HistoryService* history = history_service_.get();
  ASSERT_TRUE(history);

  base::Time query_time = base::Time::Now();

  // Add a few visits, including a 404.
  AddPageAtTime(history, "http://www.google.com/",
                GetTimeInThePast(query_time, /*days_back=*/28,
                                 /*hours_since_midnight=*/6));
  AddPageAtTime(history, "http://www.youtube.com/",
                GetTimeInThePast(query_time, 7, 6));
  AddPageAtTime(history, "http://www.chromium.com/",
                GetTimeInThePast(query_time, 1, 4), /*is_404=*/true);
  // Add an old non-404 visit for the same URL as the 404 visit, to unhide the
  // URL without adding a non-404 visit to our metric window.
  AddPageAtTime(history, "http://www.chromium.com/",
                GetTimeInThePast(query_time, 60, 1));

  // Query including 404 visits.
  auto results = GetDomainDiversityHelper(
      history, GetTimeInThePast(query_time, 7, 12), query_time,
      history::kEnableLast1DayMetric | history::kEnableLast7DayMetric |
          history::kEnableLast28DayMetric,
      VisitQuery404sPolicy::kInclude404s, &tracker_);
  ASSERT_EQ(7u, results.size());

  // The 404 visit should be counted.
  TestDomainMetricSet(results[0], 1, 2, 3);
  TestDomainMetricSet(results[1], 0, 1, 2);
  TestDomainMetricSet(results[2], 0, 1, 2);
  TestDomainMetricSet(results[3], 0, 1, 2);
  TestDomainMetricSet(results[4], 0, 1, 2);
  TestDomainMetricSet(results[5], 0, 1, 2);
  TestDomainMetricSet(results[6], 1, 1, 2);

  // Query excluding 404 visits.
  results = GetDomainDiversityHelper(
      history, GetTimeInThePast(query_time, 7, 12), query_time,
      history::kEnableLast1DayMetric | history::kEnableLast7DayMetric |
          history::kEnableLast28DayMetric,
      VisitQuery404sPolicy::kExclude404s, &tracker_);
  ASSERT_EQ(7u, results.size());

  // The 404 visit should not be counted, but the others should be.
  TestDomainMetricSet(results[0], 0, 1, 2);
  TestDomainMetricSet(results[1], 0, 1, 2);
  TestDomainMetricSet(results[2], 0, 1, 2);
  TestDomainMetricSet(results[3], 0, 1, 2);
  TestDomainMetricSet(results[4], 0, 1, 2);
  TestDomainMetricSet(results[5], 0, 1, 2);
  TestDomainMetricSet(results[6], 1, 1, 2);
}

// Gets unique local and synced domains visited and the last visited domain
// within a time range.
TEST_F(HistoryServiceTest, GetUniqueDomainsVisited) {
  base::Time base_time = base::Time::Now();
  HistoryService* history = history_service_.get();
  ASSERT_TRUE(history);

  // Add local visits to history database at specific days back.
  AddPageInThePast(history, "http://www.test1.com/", 1, /*is_404=*/true);
  AddPageInThePast(history, "http://www.test2.com/test", 2);
  AddPageInThePast(history, "http://www.test2.com/", 3);
  AddPageInThePast(history, "http://www.test3.com/", 4);
  // Add an old non-404 visit for the same URL as the 404 visit, to unhide the
  // URL without adding a non-404 visit to our metric window.
  AddPageInThePast(history, "http://www.test1.com/", 88);

  // Add synced visits to history database at specific days back.
  AddSyncedPageInThePast(history, "http://www.test3.com/", 3);
  AddSyncedPageInThePast(history, "http://www.test4.com/", 5);

  {
    // DomainsVisitedResult should be empty when no domains in range.
    base::test::TestFuture<DomainsVisitedResult> future;

    history->GetUniqueDomainsVisited(
        /*begin_time=*/base_time - base::Days(10),
        /*end_time=*/base_time - base::Days(5),
        VisitQuery404sPolicy::kInclude404s, future.GetCallback(), &tracker_);

    DomainsVisitedResult result = future.Take();

    EXPECT_EQ(0u, result.locally_visited_domains.size());
    EXPECT_EQ(0u, result.all_visited_domains.size());
  }

  {
    // DomainsVisitedResult should be empty when no domains in range had non-404
    // visits and `policy_for_404_visits` is set to exclude 404s.
    base::test::TestFuture<DomainsVisitedResult> future;

    history->GetUniqueDomainsVisited(
        /*begin_time=*/base_time - base::Days(1),
        /*end_time=*/base_time, VisitQuery404sPolicy::kExclude404s,
        future.GetCallback(), &tracker_);

    DomainsVisitedResult result = future.Take();

    EXPECT_EQ(0u, result.locally_visited_domains.size());
    EXPECT_EQ(0u, result.all_visited_domains.size());
  }

  {
    // DomainsVisitedResult should include unique domains in range in
    // reverse-chronological order. Should include domains that only had 404
    // visits when `policy_for_404_visits` is set to include 404s.
    base::test::TestFuture<DomainsVisitedResult> future;

    history->GetUniqueDomainsVisited(
        /*begin_time=*/base_time - base::Days(2), /*end_time=*/base_time,
        VisitQuery404sPolicy::kInclude404s, future.GetCallback(), &tracker_);

    std::vector<std::string> expected_local_result({"test1.com", "test2.com"});
    std::vector<std::string> expected_synced_result({"test1.com", "test2.com"});

    DomainsVisitedResult result = future.Take();

    EXPECT_EQ(expected_local_result, result.locally_visited_domains);
    EXPECT_EQ(expected_synced_result, result.all_visited_domains);
  }

  {
    // DomainsVisitedResult should exclude domains that only had 404 visits in
    // the specified range when `policy_for_404_visits` is set to exclude 404s.
    base::test::TestFuture<DomainsVisitedResult> future;

    history->GetUniqueDomainsVisited(
        /*begin_time=*/base_time - base::Days(2), /*end_time=*/base_time,
        VisitQuery404sPolicy::kExclude404s, future.GetCallback(), &tracker_);

    std::vector<std::string> expected_local_result({"test2.com"});
    std::vector<std::string> expected_synced_result({"test2.com"});

    DomainsVisitedResult result = future.Take();

    EXPECT_EQ(expected_local_result, result.locally_visited_domains);
    EXPECT_EQ(expected_synced_result, result.all_visited_domains);
  }

  {
    // DomainsVisitedResult should not include duplicate domains in range.
    base::test::TestFuture<DomainsVisitedResult> future;

    history->GetUniqueDomainsVisited(
        /*begin_time=*/base_time - base::Days(4), /*end_time=*/base_time,
        VisitQuery404sPolicy::kInclude404s, future.GetCallback(), &tracker_);

    std::vector<std::string> expected_local_result(
        {"test1.com", "test2.com", "test3.com"});
    std::vector<std::string> expected_synced_result(
        {"test1.com", "test2.com", "test3.com"});

    DomainsVisitedResult result = future.Take();

    EXPECT_EQ(expected_local_result, result.locally_visited_domains);
    EXPECT_EQ(expected_synced_result, result.all_visited_domains);
  }

  {
    // local domains should not include synced visits in range.
    base::test::TestFuture<DomainsVisitedResult> future;

    history->GetUniqueDomainsVisited(
        /*begin_time=*/base_time - base::Days(5), /*end_time=*/base_time,
        VisitQuery404sPolicy::kInclude404s, future.GetCallback(), &tracker_);

    std::vector<std::string> expected_local_result(
        {"test1.com", "test2.com", "test3.com"});
    std::vector<std::string> expected_synced_result(
        {"test1.com", "test2.com", "test3.com", "test4.com"});

    DomainsVisitedResult result = future.Take();

    EXPECT_EQ(expected_local_result, result.locally_visited_domains);
    EXPECT_EQ(expected_synced_result, result.all_visited_domains);
  }
}

namespace {

class AddSyncedVisitTask : public HistoryDBTask {
 public:
  AddSyncedVisitTask(base::RunLoop* run_loop,
                     const GURL& url,
                     const VisitRow& visit)
      : run_loop_(run_loop), url_(url), visit_(visit) {}

  AddSyncedVisitTask(const AddSyncedVisitTask&) = delete;
  AddSyncedVisitTask& operator=(const AddSyncedVisitTask&) = delete;

  ~AddSyncedVisitTask() override = default;

  bool RunOnDBThread(HistoryBackend* backend, HistoryDatabase* db) override {
    VisitID visit_id = backend->AddSyncedVisit(
        url_, u"Title", /*hidden=*/false, visit_, std::nullopt, std::nullopt);
    EXPECT_NE(visit_id, kInvalidVisitID);
    LOG(ERROR) << "Added visit!";
    return true;
  }

  void DoneRunOnMainThread() override { run_loop_->QuitWhenIdle(); }

 private:
  raw_ptr<base::RunLoop> run_loop_;

  GURL url_;
  VisitRow visit_;
};

}  // namespace

TEST_F(HistoryServiceTest, GetDomainDiversityLocalVsSynced) {
  HistoryService* history = history_service_.get();
  ASSERT_TRUE(history);

  base::Time query_time = base::Time::Now();

  // Make sure `query_time` is at least some time past the midnight so that
  // some domain visits can be inserted between `query_time` and midnight
  // for testing.
  query_time =
      std::max(query_time.LocalMidnight() + base::Minutes(10), query_time);

  // Add a local visit.
  history->AddPage(GURL("https://www.local.com/"),
                   GetTimeInThePast(query_time, /*days_back=*/1,
                                    /*hours_since_midnight=*/12),
                   0, 0, GURL(), history::RedirectList(),
                   ui::PAGE_TRANSITION_LINK, history::SOURCE_BROWSED,
                   VisitResponseCodeCategory::kNot404, false);

  // Add a synced visit, as it would be created by HISTORY sync. The API to do
  // this isn't exposed in HistoryService (only HistoryBackend).
  {
    VisitRow visit;
    visit.visit_time = GetTimeInThePast(query_time, /*days_back=*/1,
                                        /*hours_since_midnight=*/14);
    visit.originator_cache_guid = "some_originator";
    visit.transition = ui::PageTransitionFromInt(
        ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_CHAIN_START |
        ui::PAGE_TRANSITION_CHAIN_END);
    visit.is_known_to_sync = true;

    base::RunLoop run_loop;
    history->ScheduleDBTask(
        FROM_HERE,
        std::make_unique<AddSyncedVisitTask>(
            &run_loop, GURL("https://www.synced.com/"), visit),
        &tracker_);
    run_loop.Run();
  }

  auto results =
      GetDomainDiversityHelper(history, GetTimeInThePast(query_time, 1, 0),
                               query_time, history::kEnableLast1DayMetric,
                               VisitQuery404sPolicy::kInclude404s, &tracker_);

  // The synced visit should be ignored; only the local visit should be counted.
  ASSERT_EQ(1u, results.size());
  TestDomainMetricSet(results[0], 1, -1, -1);
}

TEST_F(HistoryServiceTest, GetMostRecentVisitsForGurl) {
  HistoryService* history = history_service_.get();
  ASSERT_TRUE(history);

  // Should not return older visits.
  AddPageInThePast(history, "http://www.google.com/", 6);
  // Should not return visits to a different URL.
  AddPageInThePast(history, "http://www.not-google.com/", 1);
  AddPageInThePast(history, "http://www.google.com/", 1);
  // Should return visits in order of visit time.
  AddPageInThePast(history, "http://www.google.com/", 3);
  AddPageInThePast(history, "http://www.google.com/", 2);
  // Should not return older visits.
  AddPageInThePast(history, "http://www.google.com/", 6);
  // Should include or ignore 404s based on `policy_for_404_visits`.
  AddPageInThePast(history, "http://www.google.com/", 2, /*is_404=*/true);

  base::test::TestFuture<QueryURLAndVisitsResult> future;
  history->GetMostRecentVisitsForGurl(GURL("http://www.google.com/"), 3,
                                      VisitQuery404sPolicy::kInclude404s,
                                      future.GetCallback(), &tracker_);
  auto result = future.Take();
  EXPECT_EQ(result.row.id(), 1);
  // We specified that 404s should be included, so the 404 visit should be
  // returned.
  EXPECT_THAT(result.visits,
              testing::ElementsAre(
                  testing::AllOf(testing::Field(&VisitRow::url_id, 1),
                                 testing::Field(&VisitRow::visit_id, 3)),
                  testing::AllOf(testing::Field(&VisitRow::url_id, 1),
                                 testing::Field(&VisitRow::visit_id, 7)),
                  testing::AllOf(testing::Field(&VisitRow::url_id, 1),
                                 testing::Field(&VisitRow::visit_id, 5))));

  history->GetMostRecentVisitsForGurl(GURL("http://www.google.com/"), 3,
                                      VisitQuery404sPolicy::kExclude404s,
                                      future.GetCallback(), &tracker_);
  result = future.Take();
  EXPECT_EQ(result.row.id(), 1);
  // We specified that 404s should be excluded, so the non-404 visit from 3 days
  // ago should get returned instead instead of the 404 from 2 days ago.
  EXPECT_THAT(result.visits,
              testing::ElementsAre(
                  testing::AllOf(testing::Field(&VisitRow::url_id, 1),
                                 testing::Field(&VisitRow::visit_id, 3)),
                  testing::AllOf(testing::Field(&VisitRow::url_id, 1),
                                 testing::Field(&VisitRow::visit_id, 5)),
                  testing::AllOf(testing::Field(&VisitRow::url_id, 1),
                                 testing::Field(&VisitRow::visit_id, 4))));
}

namespace {

class AddJourneysDBTask : public HistoryDBTask {
 public:
  explicit AddJourneysDBTask(std::vector<journeys::JourneyRow> journeys)
      : journeys_(std::move(journeys)) {}

  bool RunOnDBThread(HistoryBackend* backend, HistoryDatabase* db) override {
    backend->AddOrUpdateJourneyRows(journeys_);
    return true;
  }

  void DoneRunOnMainThread() override {}

 private:
  std::vector<journeys::JourneyRow> journeys_;
};

}  // namespace

TEST_F(HistoryServiceTest, GetAllJourneys) {
  HistoryService* history = history_service_.get();
  ASSERT_TRUE(history);

  // When no journeys exist, GetAllJourneys returns an empty vector.
  {
    base::test::TestFuture<std::vector<journeys::Journey>> future;
    history->GetAllJourneys(future.GetCallback(), &tracker_);
    EXPECT_THAT(future.Take(), testing::IsEmpty());
  }

  const GURL visited_url("https://www.example.com/test");
  const base::Time visit_time =
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(1000));
  const std::u16string page_title = u"Example Title";

  history->AddPage(visited_url, visit_time, /*context_id=*/0,
                   /*nav_entry_id=*/0, GURL(), history::RedirectList(),
                   ui::PAGE_TRANSITION_LINK, history::SOURCE_BROWSED,
                   VisitResponseCodeCategory::kNot404,
                   /*did_replace_entry=*/false);
  history->SetPageTitle(visited_url, page_title);

  const base::Time creation_time =
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(5000));
  journeys::JourneyRow journey_row(
      "test_journey", "Example Journey", creation_time,
      /*emoji=*/std::nullopt, /*overview=*/std::nullopt,
      /*short_overview=*/std::nullopt,
      /*history_entries=*/{journeys::JourneyHistoryEntry(visit_time)});

  // A journey with an unresolvable visit timestamp must be excluded.
  const base::Time unvisited_time =
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(9999));
  journeys::JourneyRow unresolved_journey_row(
      "unresolved_journey", "Unresolved Journey", creation_time,
      /*emoji=*/std::nullopt, /*overview=*/std::nullopt,
      /*short_overview=*/std::nullopt,
      /*history_entries=*/{journeys::JourneyHistoryEntry(unvisited_time)});

  history->ScheduleDBTask(
      FROM_HERE,
      std::make_unique<AddJourneysDBTask>(std::vector<journeys::JourneyRow>{
          journey_row, unresolved_journey_row}),
      &tracker_);

  base::test::TestFuture<std::vector<journeys::Journey>> future;
  history->GetAllJourneys(future.GetCallback(), &tracker_);

  journeys::Journey expected_journey(
      "test_journey", "Example Journey", creation_time,
      /*emoji=*/std::nullopt, /*overview=*/std::nullopt,
      /*short_overview=*/std::nullopt,
      /*visits=*/
      {journeys::JourneyVisit(visited_url, page_title, visit_time,
                              /*is_foreign=*/false)});
  EXPECT_THAT(future.Take(), testing::ElementsAre(expected_journey));
}

TEST_F(HistoryServiceTest, GetJourney) {
  HistoryService* history = history_service_.get();
  ASSERT_TRUE(history);

  // When the journey doesn't exist, GetJourney returns nullopt.
  {
    base::test::TestFuture<std::optional<journeys::Journey>> future;
    history->GetJourney("test_journey", future.GetCallback(), &tracker_);
    EXPECT_EQ(future.Take(), std::nullopt);
  }

  const GURL visited_url("https://www.example.com/test");
  const base::Time visit_time =
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(1000));
  const std::u16string page_title = u"Example Title";

  history->AddPage(visited_url, visit_time, /*context_id=*/0,
                   /*nav_entry_id=*/0, GURL(), history::RedirectList(),
                   ui::PAGE_TRANSITION_LINK, history::SOURCE_BROWSED,
                   VisitResponseCodeCategory::kNot404,
                   /*did_replace_entry=*/false);
  history->SetPageTitle(visited_url, page_title);

  const base::Time creation_time =
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(5000));
  journeys::JourneyRow journey_row(
      "test_journey", "Example Journey", creation_time,
      /*emoji=*/std::nullopt, /*overview=*/std::nullopt,
      /*short_overview=*/std::nullopt,
      /*history_entries=*/{journeys::JourneyHistoryEntry(visit_time)});

  const base::Time unvisited_time =
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(9999));
  journeys::JourneyRow unresolved_journey_row(
      "unresolved_journey", "Unresolved Journey", creation_time,
      /*emoji=*/std::nullopt, /*overview=*/std::nullopt,
      /*short_overview=*/std::nullopt,
      /*history_entries=*/{journeys::JourneyHistoryEntry(unvisited_time)});

  history->ScheduleDBTask(
      FROM_HERE,
      std::make_unique<AddJourneysDBTask>(std::vector<journeys::JourneyRow>{
          journey_row, unresolved_journey_row}),
      &tracker_);

  {
    base::test::TestFuture<std::optional<journeys::Journey>> future;
    history->GetJourney("test_journey", future.GetCallback(), &tracker_);
    journeys::Journey expected_journey(
        "test_journey", "Example Journey", creation_time,
        /*emoji=*/std::nullopt, /*overview=*/std::nullopt,
        /*short_overview=*/std::nullopt,
        /*visits=*/
        {journeys::JourneyVisit(visited_url, page_title, visit_time,
                                /*is_foreign=*/false)});
    EXPECT_THAT(future.Take(), testing::Optional(expected_journey));
  }

  // A journey with an unresolvable visit timestamp is not returned.
  {
    base::test::TestFuture<std::optional<journeys::Journey>> future;
    history->GetJourney("unresolved_journey", future.GetCallback(), &tracker_);
    EXPECT_EQ(future.Take(), std::nullopt);
  }
}

TEST_F(HistoryServiceTest, GetUnresolvableJourneysCountForFishfood) {
  HistoryService* history = history_service_.get();
  ASSERT_TRUE(history);

  const GURL visited_url("https://www.example.com/test");
  const base::Time visit_time =
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(1000));
  history->AddPage(visited_url, visit_time, /*context_id=*/0,
                   /*nav_entry_id=*/0, GURL(), history::RedirectList(),
                   ui::PAGE_TRANSITION_LINK, history::SOURCE_BROWSED,
                   VisitResponseCodeCategory::kNot404,
                   /*did_replace_entry=*/false);

  const base::Time creation_time =
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(5000));
  journeys::JourneyRow resolved_journey_row(
      "resolved_journey", "Resolved Journey", creation_time,
      /*emoji=*/std::nullopt, /*overview=*/std::nullopt,
      /*short_overview=*/std::nullopt,
      /*history_entries=*/{journeys::JourneyHistoryEntry(visit_time)});

  // A journey whose visit timestamp has no matching local visit.
  const base::Time unvisited_time =
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(9999));
  journeys::JourneyRow unresolved_journey_row(
      "unresolved_journey", "Unresolved Journey", creation_time,
      /*emoji=*/std::nullopt, /*overview=*/std::nullopt,
      /*short_overview=*/std::nullopt,
      /*history_entries=*/{journeys::JourneyHistoryEntry(unvisited_time)});

  history->ScheduleDBTask(
      FROM_HERE,
      std::make_unique<AddJourneysDBTask>(std::vector<journeys::JourneyRow>{
          resolved_journey_row, unresolved_journey_row}),
      &tracker_);

  base::test::TestFuture<size_t> future;
  history->GetUnresolvableJourneysCountForFishfood(future.GetCallback(),
                                                   &tracker_);
  EXPECT_EQ(future.Take(), 1u);
}

namespace {

class NonAddableUrlHistoryClient : public HistoryClientFakeBookmarks {
 public:
  bool CanDeferBackendInit() const override {
    return base::FeatureList::IsEnabled(kDeferHistoryBackendInit);
  }
  CanAddURLCallback GetThreadSafeCanAddURLCallback() const override {
    return base::BindRepeating([](const GURL& url) {
      return url.is_valid() && !url.SchemeIs("chrome") &&
             !url.SchemeIs(url::kAboutScheme) &&
             !url.SchemeIs(url::kJavaScriptScheme);
    });
  }
};

}  // namespace

TEST_F(HistoryServiceTest,
       NonAddableUrlsShortCircuitedInVisitAndFaviconWriteApis) {
  CleanupHistoryService();

  base::test::ScopedFeatureList feature_list(kDeferHistoryBackendInit);

  history_service_ = std::make_unique<history::HistoryService>(
      std::make_unique<NonAddableUrlHistoryClient>(), nullptr, nullptr,
      nullptr);
  history_service_->Init(TestHistoryDatabaseParamsForPath(history_dir_));
  ASSERT_FALSE(history_service_->is_backend_init_scheduled_for_testing());

  const GURL source_url("https://example.com/source");
  const GURL addable_dest("https://example.com/dest");
  const GURL non_addable_dest("chrome://newtab/");
  const GURL icon_url("https://example.com/favicon.ico");
  const std::array<GURL, 3> kNonAddableUrls = {GURL(), non_addable_dest,
                                               GURL("about:blank")};

  for (const GURL& url : kNonAddableUrls) {
    history_service_->SetPageTitle(url, u"title");
    history_service_->UpdateWithPageEndTime(0, 0, url, base::Time::Now());
    history_service_->SetPageLanguageForVisit(0, 0, url, "en");
    history_service_->SetPasswordStateForVisit(
        0, 0, url, VisitContentAnnotations::PasswordState::kHasPasswordField);
    SetFaviconsOutOfDateForPage(url);
    CloneFaviconMappingsForPages(url, {favicon_base::IconType::kFavicon},
                                 {addable_dest});
    CloneFaviconMappingsForPages(source_url, {favicon_base::IconType::kFavicon},
                                 {url});

    base::test::TestFuture<QueryURLResult> query_url_future;
    history_service_->QueryURL(url, query_url_future.GetCallback(), &tracker_);
    base::test::TestFuture<QueryURLAndVisitsResult> query_visits_future;
    history_service_->QueryURLAndVisits(url, VisitQuery404sPolicy::kInclude404s,
                                        query_visits_future.GetCallback(),
                                        &tracker_);
    base::test::TestFuture<QueryURLAndVisitsResult> recent_visits_future;
    history_service_->GetMostRecentVisitsForGurl(
        url, 5, VisitQuery404sPolicy::kInclude404s,
        recent_visits_future.GetCallback(), &tracker_);

    // None of the calls for non-addable URLs should schedule backend tasks or
    // trigger deferred `HistoryBackend` initialization.
    EXPECT_FALSE(history_service_->is_backend_init_scheduled_for_testing());

    EXPECT_FALSE(query_url_future.Get().success);
    EXPECT_EQ(0, query_url_future.Get().row.id());
    EXPECT_FALSE(query_visits_future.Get().success);
    EXPECT_EQ(0, query_visits_future.Get().row.id());
    EXPECT_TRUE(query_visits_future.Get().visits.empty());
    EXPECT_FALSE(recent_visits_future.Get().success);
    EXPECT_EQ(0, recent_visits_future.Get().row.id());
    EXPECT_TRUE(recent_visits_future.Get().visits.empty());
  }

  // Verify `CloneFaviconMappingsForPages()` filters out non-addable destination
  // URLs while preserving addable ones.
  std::set<GURL> changed_page_urls;
  base::CallbackListSubscription subscription =
      history_service_->AddFaviconsChangedCallback(base::BindRepeating(
          [](std::set<GURL>* out_urls, const std::set<GURL>& page_urls,
             const GURL& icon_url) {
            out_urls->insert(page_urls.begin(), page_urls.end());
          },
          &changed_page_urls));

  auto bitmap_data =
      base::MakeRefCounted<base::RefCountedBytes>(std::vector<uint8_t>{1, 2});
  MergeFavicon(source_url, icon_url, favicon_base::IconType::kFavicon,
               bitmap_data, gfx::Size(16, 16));
  CloneFaviconMappingsForPages(source_url, {favicon_base::IconType::kFavicon},
                               {addable_dest, non_addable_dest});
  EXPECT_FALSE(history_service_->is_backend_init_scheduled_for_testing());
  history_service_->EnsureBackendInitScheduled();
  EXPECT_TRUE(history_service_->is_backend_init_scheduled_for_testing());

  base::test::TestFuture<std::vector<favicon_base::FaviconRawBitmapResult>>
      addable_dest_future;
  GetFaviconsForURL(
      addable_dest, {favicon_base::IconType::kFavicon}, {16},
      /*fallback_to_host=*/false,
      addable_dest_future.GetCallback<
          const std::vector<favicon_base::FaviconRawBitmapResult>&>());
  EXPECT_FALSE(addable_dest_future.Get().empty());
  EXPECT_THAT(changed_page_urls,
              testing::UnorderedElementsAre(source_url, addable_dest));
}

TEST_F(HistoryServiceTest,
       ImportedFaviconForNonAddableBookmarkedUrlCanBeRetrieved) {
  CleanupHistoryService();

  base::test::ScopedFeatureList feature_list(kDeferHistoryBackendInit);

  auto client = std::make_unique<NonAddableUrlHistoryClient>();
  const GURL bookmarklet_url("javascript:void(0);");
  client->AddBookmark(bookmarklet_url);

  history_service_ = std::make_unique<history::HistoryService>(
      std::move(client), nullptr, nullptr, nullptr);
  history_service_->Init(TestHistoryDatabaseParamsForPath(history_dir_));
  ASSERT_FALSE(history_service_->is_backend_init_scheduled_for_testing());

  const GURL icon_url("https://example.com/favicon.ico");
  const std::vector<uint8_t> png_data = {1, 2, 3, 4};
  favicon_base::FaviconUsageData usage_data;
  usage_data.favicon_url = icon_url;
  usage_data.png_data = png_data;
  usage_data.urls.insert(bookmarklet_url);
  SetImportedFavicons({usage_data});

  base::test::TestFuture<std::vector<favicon_base::FaviconRawBitmapResult>>
      favicons_future;
  GetFaviconsForURL(
      bookmarklet_url, {favicon_base::IconType::kFavicon},
      /*desired_sizes=*/{0}, /*fallback_to_host=*/false,
      favicons_future.GetCallback<
          const std::vector<favicon_base::FaviconRawBitmapResult>&>());

  base::test::TestFuture<favicon_base::FaviconRawBitmapResult>
      largest_favicon_future;
  const std::vector<favicon_base::IconTypeSet> icon_types = {
      {favicon_base::IconType::kFavicon}};
  GetLargestFaviconForURL(
      bookmarklet_url, icon_types, /*minimum_size_in_pixels=*/0,
      largest_favicon_future
          .GetCallback<const favicon_base::FaviconRawBitmapResult&>());

  // Favicon reads for non-addable URLs should queue behind deferred
  // `HistoryBackend` initialization without triggering it early.
  EXPECT_FALSE(history_service_->is_backend_init_scheduled_for_testing());
  EXPECT_FALSE(favicons_future.IsReady());
  EXPECT_FALSE(largest_favicon_future.IsReady());

  history_service_->EnsureBackendInitScheduled();
  EXPECT_TRUE(history_service_->is_backend_init_scheduled_for_testing());

  const auto& favicons = favicons_future.Get();
  ASSERT_THAT(favicons, testing::SizeIs(1));
  ASSERT_TRUE(favicons[0].is_valid());
  EXPECT_EQ(favicons[0].icon_url, icon_url);
  EXPECT_THAT(base::span(*favicons[0].bitmap_data),
              testing::ElementsAreArray(png_data));

  const auto& largest_favicon = largest_favicon_future.Get();
  ASSERT_TRUE(largest_favicon.is_valid());
  EXPECT_EQ(largest_favicon.icon_url, icon_url);
  EXPECT_THAT(base::span(*largest_favicon.bitmap_data),
              testing::ElementsAreArray(png_data));
}

// This class mocks the VisitDelegate in HistoryService to ensure that
// partitioned visited links are not added immediately, but rather are posted to
// the HistoryBackend before notifying the VisitDelegate.
class OrderingHistoryServiceTest : public HistoryServiceTest {
 public:
  OrderingHistoryServiceTest() = default;
  ~OrderingHistoryServiceTest() override = default;

 protected:
  friend class BackendDelegate;

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    history_dir_ = temp_dir_.GetPath().AppendASCII("HistoryServiceTest");
    ASSERT_TRUE(base::CreateDirectory(history_dir_));

    // Override the VisitDelegate with our mock instance.
    std::unique_ptr<TestVisitDelegate> visit_delegate =
        std::make_unique<TestVisitDelegate>();
    // Wait for the AddVisitedLink task to post to the DB thread and contact the
    // TestVisitDelegate on the main thread. The task will terminate
    // the message loop when the build is done.
    visit_delegate->set_add_complete_task(run_loop_.QuitClosure());
    // Store a weak instance of the VisitDelegate so we can query it in tests.
    weak_visit_delegate_ = visit_delegate->GetWeakPtr();

    // Set up the HistoryService.
    history_service_ = std::make_unique<history::HistoryService>(
        nullptr, std::move(visit_delegate), nullptr, nullptr);
    history_service_->Init(TestHistoryDatabaseParamsForPath(history_dir_));
  }

  base::RunLoop run_loop_;
  base::WeakPtr<TestVisitDelegate> weak_visit_delegate_;
};

TEST_F(OrderingHistoryServiceTest, EnsureCorrectOrder) {
  // Create the components required for our visited link.
  const GURL frame_url("https://local1.url");
  const GURL top_level_url("https://local2.url");
  const GURL client_redirect_url("http://google.com");
  base::Time visit_time = base::Time::Now() - base::Days(1);
  const ContextID context_id1 = 1;

  // Create a VisitedLinkRow containing the top-level site and frame origin.
  VisitedLinkRow deleted_visited_link_row;
  deleted_visited_link_row.top_level_url = top_level_url;
  deleted_visited_link_row.frame_url = frame_url;

  // Create a VisitedLink deletion notification for that same VisitedLink.
  DeletedVisitedLink deleted_visited_link;
  deleted_visited_link.link_url = client_redirect_url;
  deleted_visited_link.visited_link_row = deleted_visited_link_row;

  // Create a Visit deletion notification for that same VisitedLink and a mock
  // corresponding Visit.
  VisitRow deleted_visit_row = VisitRow();
  deleted_visit_row.visit_time = visit_time;
  DeletedVisit deleted_visit(deleted_visit_row, deleted_visited_link);

  // Prepare a mock `AddPage` request for the VisitedLink.
  HistoryAddPageArgs request(
      client_redirect_url, base::Time::Now() - base::Seconds(1), context_id1, 0,
      std::nullopt, GURL(),
      /*redirects=*/{}, ui::PAGE_TRANSITION_LINK, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true,
      VisitContextEphemerality::kNotEphemeral, std::nullopt, top_level_url,
      frame_url);

  // Simulate a user clicking on our VistedLink.
  history_service_->AddPage(request);

  // Check that the visit delegate is not called immediately.
  ASSERT_TRUE(weak_visit_delegate_);
  EXPECT_FALSE(weak_visit_delegate_->visit_delegate_was_called());

  // Wait for the visit delegate to resolve.
  run_loop_.Run();

  // Determine what VisitedLink should be in our mock hashtable.
  VisitedLink expected_link = {client_redirect_url,
                               net::SchemefulSite(top_level_url),
                               url::Origin::Create(frame_url)};
  std::vector<VisitedLink> expected_links = {expected_link};

  // Ensure that we have notified out visit delegate of the added link.
  ASSERT_TRUE(weak_visit_delegate_);
  EXPECT_TRUE(weak_visit_delegate_->visit_delegate_was_called());
  EXPECT_EQ(weak_visit_delegate_->get_added_links(), expected_links);
}

TEST_F(OrderingHistoryServiceTest, EnsureAddPageConstructsSelfLink) {
  // HistoryAPI calls to chrome.history.addUrl() only provide a URL value.
  const GURL link_url("http://google.com");

  // Simulate an extension call to chrome.history.addUrl().
  history_service_->AddPage(link_url, base::Time::Now(),
                            history::SOURCE_EXTENSION);

  // Check that the visit delegate is not called immediately.
  ASSERT_TRUE(weak_visit_delegate_);
  EXPECT_FALSE(weak_visit_delegate_->visit_delegate_was_called());

  // Wait for the visit delegate to resolve.
  run_loop_.Run();

  // Construct a self-link: <link_url, link_url, link_url>.
  VisitedLink self_link = {link_url, net::SchemefulSite(link_url),
                           url::Origin::Create(link_url)};
  std::vector<VisitedLink> expected_links = {self_link};

  // Ensure that our VisitedLink has been added to the mock hashtable AND that
  // link is a self-link.
  ASSERT_TRUE(weak_visit_delegate_);
  EXPECT_TRUE(weak_visit_delegate_->visit_delegate_was_called());
  EXPECT_EQ(weak_visit_delegate_->get_added_links(), expected_links);
}

namespace {

class DeferredInitTestHistoryClient : public HistoryClient {
 public:
  void OnHistoryServiceCreated(HistoryService* history_service) override {}
  bool CanDeferBackendInit() const override {
    return base::FeatureList::IsEnabled(kDeferHistoryBackendInit);
  }
  void Shutdown() override {}
  CanAddURLCallback GetThreadSafeCanAddURLCallback() const override {
    return base::BindRepeating([](const GURL& url) { return url.is_valid(); });
  }
  void NotifyProfileError(sql::InitStatus init_status,
                          const std::string& diagnostics) override {}
  std::unique_ptr<HistoryBackendClient> CreateBackendClient() override {
    return nullptr;
  }
  void UpdateBookmarkLastUsedTime(int64_t bookmark_node_id,
                                  base::Time time) override {}
};

}  // namespace

TEST_F(HistoryServiceTest, DeferredInitWithSyncControllerDelegate) {
  // Tear down the default HistoryService created by SetUp().
  CleanupHistoryService();

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDeferHistoryBackendInit);

  history_service_ = std::make_unique<history::HistoryService>(
      std::make_unique<DeferredInitTestHistoryClient>(), nullptr, nullptr,
      nullptr);
  history_service_->Init(TestHistoryDatabaseParamsForPath(history_dir_));

  // The backend init should not be scheduled yet because init is deferred.
  EXPECT_FALSE(history_service_->is_backend_init_scheduled_for_testing());
  EXPECT_FALSE(history_service_->backend_loaded());

  // Getting the sync controller delegate or invoking methods on it while
  // deferred queues the tasks behind backend init rather than triggering init
  // immediately.
  auto delegate = history_service_->GetHistorySyncControllerDelegate();
  ASSERT_TRUE(delegate);
  delegate->ClearMetadataIfStopped();
  base::test::TestFuture<base::ListValue> future;
  delegate->GetAllNodesForDebugging(future.GetCallback());
  EXPECT_FALSE(history_service_->is_backend_init_scheduled_for_testing());
  EXPECT_FALSE(history_service_->backend_loaded());
  EXPECT_FALSE(future.IsReady());

  // Scheduling backend init runs Init followed by the queued delegate tasks.
  history_service_->EnsureBackendInitScheduled();
  EXPECT_TRUE(future.Wait());
  EXPECT_TRUE(history_service_->backend_loaded());
}

TEST_F(HistoryServiceTest, DeferredInitNotTriggeredByEarlyCallsAndShutdown) {
  // Tear down the default HistoryService created by SetUp().
  CleanupHistoryService();

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDeferHistoryBackendInit);

  TestDeviceInfoTracker device_info_tracker;
  TestLocalDeviceInfoProvider local_device_info_provider;
  history_service_ = std::make_unique<history::HistoryService>(
      std::make_unique<DeferredInitTestHistoryClient>(), nullptr,
      &device_info_tracker, &local_device_info_provider);
  history_service_->Init(TestHistoryDatabaseParamsForPath(history_dir_));

  // Init() notifies device info and local device cache GUID, which should not
  // cause backend init to be scheduled.
  EXPECT_FALSE(history_service_->is_backend_init_scheduled_for_testing());
  EXPECT_FALSE(history_service_->backend_loaded());

  // In-memory early calls should also not trigger backend initialization.
  history_service_->SetCanAddForeignVisitsToSegmentsOnBackend(true);
  EXPECT_FALSE(history_service_->is_backend_init_scheduled_for_testing());

  history_service_->SetSyncTransportState(
      syncer::SyncService::TransportState::INITIALIZING);
  EXPECT_FALSE(history_service_->is_backend_init_scheduled_for_testing());

  history_service_->ClearCachedDataForContextID(0);
  EXPECT_FALSE(history_service_->is_backend_init_scheduled_for_testing());

  // Setting the destroy task and shutting down should also not trigger backend
  // initialization.
  base::RunLoop run_loop;
  history_service_->SetOnBackendDestroyTask(run_loop.QuitClosure());
  EXPECT_FALSE(history_service_->is_backend_init_scheduled_for_testing());

  history_service_->Shutdown();
  history_service_.reset();
  run_loop.Run();
}

TEST_F(HistoryServiceTest,
       BackendTasksAndQueriesDeferredUntilEnsureBackendInitScheduled) {
  CleanupHistoryService();

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDeferHistoryBackendInit);

  history_service_ = std::make_unique<history::HistoryService>(
      std::make_unique<DeferredInitTestHistoryClient>(), nullptr, nullptr,
      nullptr);
  history_service_->Init(TestHistoryDatabaseParamsForPath(history_dir_));

  EXPECT_FALSE(history_service_->is_backend_init_scheduled_for_testing());
  EXPECT_FALSE(history_service_->backend_loaded());

  // Scheduling a DB task via `ScheduleDBTask()` or querying
  // `GetNextDownloadId()` / `QueryDownloads()` should queue the work behind
  // init without scheduling `HistoryBackend::Init()` immediately.
  int invoke_count = 0;
  bool done_invoked = false;
  base::RunLoop db_task_loop;
  history_service_->ScheduleDBTask(
      FROM_HERE,
      std::unique_ptr<HistoryDBTask>(new HistoryDBTaskImpl(
          &invoke_count, &done_invoked, db_task_loop.QuitClosure())),
      &tracker_);
  EXPECT_FALSE(history_service_->is_backend_init_scheduled_for_testing());

  base::test::TestFuture<uint32_t> download_id_future;
  history_service_->GetNextDownloadId(download_id_future.GetCallback());
  base::test::TestFuture<std::vector<DownloadRow>> query_downloads_future;
  history_service_->QueryDownloads(query_downloads_future.GetCallback());
  EXPECT_FALSE(history_service_->is_backend_init_scheduled_for_testing());
  EXPECT_EQ(0, invoke_count);
  EXPECT_FALSE(done_invoked);
  EXPECT_FALSE(download_id_future.IsReady());
  EXPECT_FALSE(query_downloads_future.IsReady());

  // Once `EnsureBackendInitScheduled()` is invoked, both
  // `HistoryBackend::Init()` and the queued tasks should execute in order.
  history_service_->EnsureBackendInitScheduled();
  EXPECT_TRUE(history_service_->is_backend_init_scheduled_for_testing());

  EXPECT_TRUE(download_id_future.Wait());
  EXPECT_TRUE(query_downloads_future.Wait());
  EXPECT_TRUE(query_downloads_future.Get().empty());
  db_task_loop.Run();
  EXPECT_TRUE(history_service_->backend_loaded());
  EXPECT_EQ(HistoryDBTaskImpl::kWantInvokeCount, invoke_count);
  EXPECT_TRUE(done_invoked);
}

TEST_F(HistoryServiceTest, ShutdownWithQueuedPostInitTasksDropsTasks) {
  CleanupHistoryService();

  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kDeferHistoryBackendInit);

  history_service_ = std::make_unique<history::HistoryService>(
      std::make_unique<DeferredInitTestHistoryClient>(), nullptr, nullptr,
      nullptr);
  history_service_->Init(TestHistoryDatabaseParamsForPath(history_dir_));

  // Queue tasks behind deferred init, then shut down before init is ever
  // scheduled. `~HistoryBackendRunner()` should drop the queued tasks without
  // running them and destroy `HistoryBackend` on the background task runner.
  int invoke_count = 0;
  bool done_invoked = false;
  history_service_->ScheduleDBTask(
      FROM_HERE,
      std::unique_ptr<HistoryDBTask>(new HistoryDBTaskImpl(
          &invoke_count, &done_invoked, base::DoNothing())),
      &tracker_);
  base::test::TestFuture<uint32_t> download_id_future;
  history_service_->GetNextDownloadId(download_id_future.GetCallback());
  base::test::TestFuture<std::vector<DownloadRow>> query_downloads_future;
  history_service_->QueryDownloads(query_downloads_future.GetCallback());
  auto sync_delegate = history_service_->GetHistorySyncControllerDelegate();
  sync_delegate->ClearMetadataIfStopped();
  EXPECT_FALSE(history_service_->is_backend_init_scheduled_for_testing());

  base::RunLoop destroy_loop;
  history_service_->SetOnBackendDestroyTask(destroy_loop.QuitClosure());
  history_service_->Shutdown();
  history_service_.reset();
  destroy_loop.Run();
  EXPECT_EQ(0, invoke_count);
  EXPECT_FALSE(done_invoked);
  EXPECT_FALSE(download_id_future.IsReady());
  EXPECT_FALSE(query_downloads_future.IsReady());
}

}  // namespace history
