// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/history/core/browser/history_backend.h"

#include <stddef.h>

#include <algorithm>
#include <array>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/numerics/safe_conversions.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/gtest_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/favicon/core/favicon_backend.h"
#include "components/favicon/core/favicon_types.h"
#include "components/favicon_base/favicon_usage_data.h"
#include "components/history/core/browser/features.h"
#include "components/history/core/browser/history_backend_client.h"
#include "components/history/core/browser/history_constants.h"
#include "components/history/core/browser/history_database_params.h"
#include "components/history/core/browser/history_db_task.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_service_observer.h"
#include "components/history/core/browser/history_types.h"
#include "components/history/core/browser/in_memory_database.h"
#include "components/history/core/browser/in_memory_history_backend.h"
#include "components/history/core/browser/journeys/journey.h"
#include "components/history/core/browser/journeys/journey_row.h"
#include "components/history/core/browser/keyword_search_term.h"
#include "components/history/core/browser/keyword_search_term_util.h"
#include "components/history/core/browser/page_usage_data.h"
#include "components/history/core/test/database_test_utils.h"
#include "components/history/core/test/history_client_fake_bookmarks.h"
#include "components/history/core/test/test_history_database.h"
#include "components/history/core/test/visit_annotations_test_utils.h"
#include "components/sync/base/features.h"
#include "sql/sqlite_result_code_values.h"
#include "sql/test/test_helpers.h"
#include "sql/transaction.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "url/gurl.h"

// This file only tests functionality where it is most convenient to call the
// backend directly. Most of the history backend functions are tested by the
// history unit test. Because of the elaborate callbacks involved, this is no
// harder than calling it directly for many things.

namespace history {

namespace {

using favicon::FaviconBitmap;
using favicon::FaviconBitmapType;
using favicon::IconMapping;
using favicon_base::IconType;
using favicon_base::IconTypeSet;
using ::testing::_;
using ::testing::ElementsAre;
using ::testing::Pair;
using ::testing::UnorderedElementsAre;
using ::testing::UnorderedElementsAreArray;

const int kSmallEdgeSize = 16;
const int kLargeEdgeSize = 32;

const gfx::Size kSmallSize = gfx::Size(kSmallEdgeSize, kSmallEdgeSize);
const gfx::Size kLargeSize = gfx::Size(kLargeEdgeSize, kLargeEdgeSize);

const int kMaxVisitsToQuery = 1000;

MATCHER_P(HasVisitID, visit_id, "") {
  return arg.visit_id == visit_id;
}

MATCHER_P2(MvuMatches, expected_url, expected_title, "") {
  return arg.url == expected_url && arg.title == expected_title;
}

// Minimal representation of a `Cluster` for verifying 2 clusters are equal.
struct ClusterExpectation {
  ClusterId cluster_id;
  std::vector<VisitID> visit_ids;
};

using SimulateNotificationCallback =
    base::RepeatingCallback<void(const URLRow*, const URLRow*, const URLRow*)>;

void SimulateNotificationURLVisited(
    HistoryServiceObserver* observer,
    const URLRow* row1,
    const URLRow* row2,
    const URLRow* row3,
    VisitResponseCodeCategory response_code_category =
        VisitResponseCodeCategory::kNot404) {
  std::vector<URLRow> rows;
  rows.push_back(*row1);
  if (row2) {
    rows.push_back(*row2);
  }
  if (row3) {
    rows.push_back(*row3);
  }

  for (const URLRow& row : rows) {
    observer->OnURLVisited(
        nullptr,
        std::move(VisitedURLInfo(row, VisitRow(), response_code_category)));
    observer->OnURLVisitedWithNavigationId(
        nullptr, std::move(VisitedURLInfo(
                     row, VisitRow(), response_code_category, std::nullopt)));
  }
}

void SimulateNotificationURLsModified(HistoryServiceObserver* observer,
                                      const URLRow* row1,
                                      const URLRow* row2,
                                      const URLRow* row3) {
  URLRows rows;
  rows.push_back(*row1);
  if (row2) {
    rows.push_back(*row2);
  }
  if (row3) {
    rows.push_back(*row3);
  }

  observer->OnURLsModified(nullptr, rows);
}

VisitContextAnnotations MakeContextAnnotations(bool omnibox_url_copied) {
  VisitContextAnnotations result;
  result.omnibox_url_copied = omnibox_url_copied;
  return result;
}

#if BUILDFLAG(IS_IOS)
// Helper to create a SyncDeviceInfoMap where
// `android_phone_originator_cache_guids` and `ios_phone_originator_cache_guids`
// represent Originator Cache GUIDs that map to Android/Phone and iOS/Phone
// device type/OS, respectively.
SyncDeviceInfoMap MakeSyncDeviceInfo(
    const std::vector<std::string>& android_phone_originator_cache_guids,
    const std::vector<std::string>& ios_phone_originator_cache_guids,
    const std::string& local_ios_phone_originator_cache_guid = "") {
  SyncDeviceInfoMap sync_device_info;

  for (const auto& android_phone_originator_cache_guid :
       android_phone_originator_cache_guids) {
    sync_device_info[android_phone_originator_cache_guid] =
        std::make_pair(syncer::DeviceInfo::OsType::kAndroid,
                       syncer::DeviceInfo::FormFactor::kPhone);
  }

  for (const auto& ios_phone_originator_cache_guid :
       ios_phone_originator_cache_guids) {
    sync_device_info[ios_phone_originator_cache_guid] =
        std::make_pair(syncer::DeviceInfo::OsType::kIOS,
                       syncer::DeviceInfo::FormFactor::kPhone);
  }

  if (!local_ios_phone_originator_cache_guid.empty()) {
    sync_device_info[local_ios_phone_originator_cache_guid] =
        std::make_pair(syncer::DeviceInfo::OsType::kIOS,
                       syncer::DeviceInfo::FormFactor::kPhone);
  }

  return sync_device_info;
}
#endif

}  // namespace

class HistoryBackendTestBase;

// This must be a separate object since HistoryBackend manages its lifetime.
// This just forwards the messages we're interested in to the test object.
class HistoryBackendTestDelegate : public HistoryBackend::Delegate {
 public:
  explicit HistoryBackendTestDelegate(HistoryBackendTestBase* test)
      : test_(test) {}
  HistoryBackendTestDelegate(const HistoryBackendTestDelegate&) = delete;
  HistoryBackendTestDelegate& operator=(const HistoryBackendTestDelegate&) =
      delete;

  bool CanAddURL(const GURL& url) const override;
  void NotifyProfileError(sql::InitStatus init_status,
                          const std::string& diagnostics) override {}
  void SetInMemoryBackend(
      std::unique_ptr<InMemoryHistoryBackend> backend) override;
  void NotifyFaviconsChanged(const std::set<GURL>& page_urls,
                             const GURL& icon_url) override;
  void NotifyURLVisited(const VisitedURLInfo visited_url_info) override;
  void NotifyURLsModified(const URLRows& changed_urls) override;
  void NotifyDeletions(DeletionInfo deletion_info) override;
  void NotifyVisitedLinksAdded(const HistoryAddPageArgs& args) override;
  void NotifyVisitedLinksDeleted(
      const std::vector<DeletedVisitedLink>& links) override;
  void NotifyKeywordSearchTermUpdated(const URLRow& row,
                                      KeywordID keyword_id,
                                      const std::u16string& term) override;
  void NotifyKeywordSearchTermDeleted(URLID url_id) override;
  void DBLoaded() override;

 private:
  // Not owned by us.
  raw_ptr<HistoryBackendTestBase> test_;
};

// Exposes some of `HistoryBackend`'s private methods.
class TestHistoryBackend : public HistoryBackend {
 public:
  using HistoryBackend::AddPageVisit;
  using HistoryBackend::DeleteAllHistory;
  using HistoryBackend::GetDBForTesting;
  using HistoryBackend::HistoryBackend;
  using HistoryBackend::MarkVisitAsKnownToSync;
  using HistoryBackend::UpdateVisitDuration;

  using HistoryBackend::db_;
  using HistoryBackend::expirer_;
  using HistoryBackend::favicon_backend_;
  using HistoryBackend::recent_redirects_;
  using HistoryBackend::singleton_transaction_;

  VisitTracker& visit_tracker() { return tracker_; }

 private:
  ~TestHistoryBackend() override = default;
};

class HistoryBackendTestBase : public testing::Test {
 public:
  typedef std::vector<std::pair<URLRow, VisitRow>> URLVisitedList;
  typedef std::vector<URLRows> URLsModifiedList;
  typedef std::vector<DeletionInfo> URLsDeletedList;

  HistoryBackendTestBase() = default;
  HistoryBackendTestBase(const HistoryBackendTestBase&) = delete;
  HistoryBackendTestBase& operator=(const HistoryBackendTestBase&) = delete;
  ~HistoryBackendTestBase() override = default;

 protected:
  std::vector<GURL> favicon_changed_notifications_page_urls() const {
    return favicon_changed_notifications_page_urls_;
  }

  std::vector<GURL> favicon_changed_notifications_icon_urls() const {
    return favicon_changed_notifications_icon_urls_;
  }

  int num_url_visited_notifications() const {
    return url_visited_notifications_.size();
  }

  const URLVisitedList& url_visited_notifications() const {
    return url_visited_notifications_;
  }

  int num_urls_modified_notifications() const {
    return urls_modified_notifications_.size();
  }

  const URLsModifiedList& urls_modified_notifications() const {
    return urls_modified_notifications_;
  }

  const URLsDeletedList& urls_deleted_notifications() const {
    return urls_deleted_notifications_;
  }

  const std::vector<HistoryAddPageArgs>& links_added_notifications() const {
    return links_added_notifications_;
  }

  int num_links_added_notifications() const {
    return links_added_notifications_.size();
  }

  const std::vector<std::vector<DeletedVisitedLink>>&
  links_deleted_notifications() const {
    return links_deleted_notifications_;
  }

  int num_links_deleted_notifications() const {
    return links_deleted_notifications_.size();
  }

  void ClearBroadcastedNotifications() {
    url_visited_notifications_.clear();
    urls_modified_notifications_.clear();
    urls_deleted_notifications_.clear();
    favicon_changed_notifications_page_urls_.clear();
    favicon_changed_notifications_icon_urls_.clear();
  }

  base::FilePath test_dir() { return test_dir_; }

  void NotifyFaviconsChanged(const std::set<GURL>& page_urls,
                             const GURL& icon_url) {
    favicon_changed_notifications_page_urls_.insert(
        favicon_changed_notifications_page_urls_.end(), page_urls.begin(),
        page_urls.end());
    if (!icon_url.is_empty()) {
      favicon_changed_notifications_icon_urls_.push_back(icon_url);
    }
  }

  void NotifyURLVisited(VisitedURLInfo visited_url_info) {
    // Send the notifications directly to the in-memory database.
    mem_backend_->OnURLVisited(nullptr, visited_url_info);
    url_visited_notifications_.push_back(
        std::make_pair(visited_url_info.url_row, visited_url_info.visit_row));
  }

  void NotifyURLsModified(const URLRows& changed_urls) {
    // Send the notifications directly to the in-memory database.
    mem_backend_->OnURLsModified(nullptr, changed_urls);
    urls_modified_notifications_.push_back(changed_urls);
  }

  void NotifyDeletions(DeletionInfo deletion_info) {
    mem_backend_->OnHistoryDeletions(nullptr, deletion_info);
    urls_deleted_notifications_.push_back(std::move(deletion_info));
  }

  void NotifyVisitedLinksAdded(const HistoryAddPageArgs& args) {
    links_added_notifications_.push_back(args);
  }

  void NotifyVisitedLinksDeleted(const std::vector<DeletedVisitedLink>& links) {
    links_deleted_notifications_.push_back(links);
  }

  void NotifyKeywordSearchTermUpdated(const URLRow& row,
                                      KeywordID keyword_id,
                                      const std::u16string& term) {
    mem_backend_->OnKeywordSearchTermUpdated(nullptr, row, keyword_id, term);
  }

  void NotifyKeywordSearchTermDeleted(URLID url_id) {
    mem_backend_->OnKeywordSearchTermDeleted(nullptr, url_id);
  }

  void AddVisits(const GURL& url,
                 const std::vector<VisitInfo>& visits,
                 VisitSource visit_source) {
    for (const auto& visit : visits) {
      backend_->AddPageVisit(
          url, visit.first, /*referring_visit=*/0,
          /*external_referrer_url=*/GURL(), visit.second,
          /*hidden=*/!ui::PageTransitionIsMainFrame(visit.second), visit_source,
          VisitResponseCodeCategory::kNot404,
          HistoryBackend::IsTypedIncrement(visit.second),
          /*opener_visit=*/0,
          /*consider_for_ntp_most_visited=*/true,
          VisitContextEphemerality::kNotEphemeral,
          /*local_navigation_id=*/std::nullopt);
    }
  }

  base::test::ScopedFeatureList scoped_feature_list_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  HistoryClientFakeBookmarks history_client_;
  scoped_refptr<TestHistoryBackend> backend_;  // Will be NULL on init failure.
  std::unique_ptr<InMemoryHistoryBackend> mem_backend_;
  bool loaded_ = false;

 private:
  friend class HistoryBackendTestDelegate;

  // testing::Test
  void SetUp() override {
    if (!base::CreateNewTempDirectory(FILE_PATH_LITERAL("BackendTest"),
                                      &test_dir_)) {
      return;
    }
    backend_ = base::MakeRefCounted<TestHistoryBackend>(
        std::make_unique<HistoryBackendTestDelegate>(this),
        history_client_.CreateBackendClient(),
        base::SingleThreadTaskRunner::GetCurrentDefault());
    backend_->Init(false, TestHistoryDatabaseParamsForPath(test_dir_));
  }

  void TearDown() override {
    if (backend_) {
      backend_->Closing();
    }
    backend_ = nullptr;
    mem_backend_.reset();
    base::DeletePathRecursively(test_dir_);
    base::RunLoop().RunUntilIdle();
    history_client_.ClearAllBookmarks();
  }

  void SetInMemoryBackend(std::unique_ptr<InMemoryHistoryBackend> backend) {
    mem_backend_.swap(backend);
  }

  // The types and details of notifications which were broadcasted.
  std::vector<GURL> favicon_changed_notifications_page_urls_;
  std::vector<GURL> favicon_changed_notifications_icon_urls_;
  std::vector<HistoryAddPageArgs> links_added_notifications_;
  std::vector<std::vector<DeletedVisitedLink>> links_deleted_notifications_;
  URLVisitedList url_visited_notifications_;
  URLsModifiedList urls_modified_notifications_;
  URLsDeletedList urls_deleted_notifications_;

  base::FilePath test_dir_;
};

bool HistoryBackendTestDelegate::CanAddURL(const GURL& url) const {
  // For the purposes of these tests, accept all valid URLs except "chrome://".
  return url.is_valid() && !url.SchemeIs("chrome");
}

void HistoryBackendTestDelegate::SetInMemoryBackend(
    std::unique_ptr<InMemoryHistoryBackend> backend) {
  test_->SetInMemoryBackend(std::move(backend));
}

void HistoryBackendTestDelegate::NotifyFaviconsChanged(
    const std::set<GURL>& page_urls,
    const GURL& icon_url) {
  test_->NotifyFaviconsChanged(page_urls, icon_url);
}

void HistoryBackendTestDelegate::NotifyURLVisited(
    VisitedURLInfo visited_url_info) {
  test_->NotifyURLVisited(visited_url_info);
}

void HistoryBackendTestDelegate::NotifyURLsModified(
    const URLRows& changed_urls) {
  test_->NotifyURLsModified(changed_urls);
}

void HistoryBackendTestDelegate::NotifyDeletions(DeletionInfo deletion_info) {
  test_->NotifyDeletions(std::move(deletion_info));
}

void HistoryBackendTestDelegate::NotifyVisitedLinksAdded(
    const HistoryAddPageArgs& args) {
  test_->NotifyVisitedLinksAdded(args);
}

void HistoryBackendTestDelegate::NotifyVisitedLinksDeleted(
    const std::vector<DeletedVisitedLink>& links) {
  test_->NotifyVisitedLinksDeleted(links);
}

void HistoryBackendTestDelegate::NotifyKeywordSearchTermUpdated(
    const URLRow& row,
    KeywordID keyword_id,
    const std::u16string& term) {
  test_->NotifyKeywordSearchTermUpdated(row, keyword_id, term);
}

void HistoryBackendTestDelegate::NotifyKeywordSearchTermDeleted(URLID url_id) {
  test_->NotifyKeywordSearchTermDeleted(url_id);
}

void HistoryBackendTestDelegate::DBLoaded() {
  test_->loaded_ = true;
}

class HistoryBackendTest : public HistoryBackendTestBase {
 public:
  HistoryBackendTest() = default;
  HistoryBackendTest(const HistoryBackendTest&) = delete;
  HistoryBackendTest& operator=(const HistoryBackendTest&) = delete;
  ~HistoryBackendTest() override = default;

 protected:
  favicon::FaviconDatabase* favicon_db() {
    return backend_->favicon_backend_ ? backend_->favicon_backend_->db()
                                      : nullptr;
  }

  void AddRedirectChain(base::span<const char*> sequence, int nav_entry_id) {
    AddRedirectChainWithTransitionAndTime(
        sequence, nav_entry_id, ui::PAGE_TRANSITION_LINK, base::Time::Now());
  }

  void AddRedirectChainWithTransitionAndTime(base::span<const char*> sequence,
                                             int nav_entry_id,
                                             ui::PageTransition transition,
                                             base::Time time) {
    RedirectList redirects;
    for (int i = 0; sequence[i] != nullptr; ++i) {
      redirects.push_back(GURL(sequence[i]));
    }

    ContextID context_id = 1;
    HistoryAddPageArgs request(redirects.back(), time, context_id, nav_entry_id,
                               /*local_navigation_id=*/std::nullopt, GURL(),
                               redirects, transition, false, SOURCE_BROWSED,
                               VisitResponseCodeCategory::kNot404, true, true);
    backend_->AddPage(request);
  }

  // Adds CLIENT_REDIRECT page transition.
  // `url1` is the source URL and `url2` is the destination.
  // `did_replace` is true if the transition is non-user initiated and the
  // navigation entry for `url2` has replaced that for `url1`. The possibly
  // updated transition code of the visit records for `url1` and `url2` is
  // returned by filling in `*transition1` and `*transition2`, respectively,
  // unless null. `time` is a time of the redirect.
  void AddClientRedirect(const GURL& url1,
                         const GURL& url2,
                         bool did_replace,
                         base::Time time,
                         int* transition1,
                         int* transition2) {
    ContextID dummy_context_id = 0x87654321;
    RedirectList redirects;
    if (url1.is_valid()) {
      redirects.push_back(url1);
    }
    if (url2.is_valid()) {
      redirects.push_back(url2);
    }
    HistoryAddPageArgs request(
        url2, time, dummy_context_id, 0, std::nullopt, url1, redirects,
        ui::PAGE_TRANSITION_CLIENT_REDIRECT, false, SOURCE_BROWSED,
        VisitResponseCodeCategory::kNot404, did_replace, true);
    backend_->AddPage(request);

    if (transition1) {
      *transition1 = GetTransition(url1);
    }

    if (transition2) {
      *transition2 = GetTransition(url2);
    }
  }

  // Adds SERVER_REDIRECT page transition.
  // `url1` is the source URL and `url2` is the destination.
  // `did_replace` is true if the transition is non-user initiated and the
  // navigation entry for `url2` has replaced that for `url1`. The possibly
  // updated transition code of the visit records for `url1` and `url2` is
  // returned by filling in `*transition1` and `*transition2`, respectively,
  // unless null. `time` is a time of the redirect.
  void AddServerRedirect(const GURL& url1,
                         const GURL& url2,
                         bool did_replace,
                         base::Time time,
                         const std::u16string& page2_title,
                         int& transition1,
                         int& transition2) {
    ContextID dummy_context_id = 0x87654321;
    RedirectList redirects;
    redirects.push_back(url1);
    redirects.push_back(url2);
    ui::PageTransition redirect_transition = ui::PageTransitionFromInt(
        ui::PAGE_TRANSITION_FORM_SUBMIT | ui::PAGE_TRANSITION_SERVER_REDIRECT);
    HistoryAddPageArgs request(url2, time, dummy_context_id, 0, std::nullopt,
                               url1, redirects, redirect_transition, false,
                               SOURCE_BROWSED,
                               VisitResponseCodeCategory::kNot404, did_replace,
                               true, VisitContextEphemerality::kNotEphemeral,
                               std::optional<std::u16string>(page2_title));
    backend_->AddPage(request);

    transition1 = GetTransition(url1);
    transition2 = GetTransition(url2);
  }

  int GetTransition(const GURL& url) {
    if (!url.is_valid()) {
      return 0;
    }
    URLRow row;
    URLID id = backend_->db()->GetRowForURL(url, &row);
    VisitVector visits;
    EXPECT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
    return visits[0].transition;
  }

  // Returns a vector with the small and large edge sizes.
  const std::vector<int> GetEdgeSizesSmallAndLarge() {
    std::vector<int> sizes_small_and_large;
    sizes_small_and_large.push_back(kSmallEdgeSize);
    sizes_small_and_large.push_back(kLargeEdgeSize);
    return sizes_small_and_large;
  }

  // Returns the number of icon mappings of `icon_type` to `page_url`.
  size_t NumIconMappingsForPageURL(const GURL& page_url, IconType icon_type) {
    std::vector<IconMapping> icon_mappings;
    favicon_db()->GetIconMappingsForPageURL(page_url, {icon_type},
                                            &icon_mappings);
    return icon_mappings.size();
  }

  // Returns the icon mappings for `page_url`.
  std::vector<IconMapping> GetIconMappingsForPageURL(const GURL& page_url) {
    std::vector<IconMapping> icon_mappings;
    favicon_db()->GetIconMappingsForPageURL(page_url, &icon_mappings);
    return icon_mappings;
  }

  // Returns the favicon bitmaps for `icon_id` sorted by pixel size in
  // ascending order. Returns true if there is at least one favicon bitmap.
  bool GetSortedFaviconBitmaps(favicon_base::FaviconID icon_id,
                               std::vector<FaviconBitmap>* favicon_bitmaps) {
    if (!favicon_db()->GetFaviconBitmaps(icon_id, favicon_bitmaps)) {
      return false;
    }
    std::sort(favicon_bitmaps->begin(), favicon_bitmaps->end(),
              [](const FaviconBitmap& a, const FaviconBitmap& b) {
                return a.pixel_size.GetArea() < b.pixel_size.GetArea();
              });
    return true;
  }

  // Returns true if there is exactly one favicon bitmap associated to
  // `favicon_id`. If true, returns favicon bitmap in output parameter.
  bool GetOnlyFaviconBitmap(const favicon_base::FaviconID icon_id,
                            FaviconBitmap* favicon_bitmap) {
    std::vector<FaviconBitmap> favicon_bitmaps;
    if (!favicon_db()->GetFaviconBitmaps(icon_id, &favicon_bitmaps)) {
      return false;
    }
    if (favicon_bitmaps.size() != 1) {
      return false;
    }
    *favicon_bitmap = favicon_bitmaps[0];
    return true;
  }

  // Returns true if `bitmap_data` is equal to `expected_data`.
  bool BitmapDataEqual(char expected_data,
                       scoped_refptr<base::RefCountedMemory> bitmap_data) {
    return bitmap_data.get() && bitmap_data->size() == 1u &&
           *bitmap_data->front() == expected_data;
  }

  // Helper to add visit, URL, and context annotation entries to the
  // corresponding databases.
  void AddAnnotatedVisit(int relative_seconds) {
    const auto ids = backend_->AddPageVisit(
        GURL("https://google.com/" + base::NumberToString(relative_seconds)),
        GetRelativeTime(relative_seconds), /*referring_visit=*/0,
        /*external_referrer_url=*/GURL(),
        // Must set this so that the visit is considered 'visible'.
        ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                  ui::PAGE_TRANSITION_CHAIN_START |
                                  ui::PAGE_TRANSITION_CHAIN_END),
        /*hidden=*/false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
        /*should_increment_typed_count=*/true,
        /*opener_visit=*/0, /*consider_for_ntp_most_visited=*/true);
    backend_->AddContextAnnotationsForVisit(ids.second, {});
  }

  // Helper to add a cluster.
  void AddCluster(const std::vector<int64_t>& visit_ids) {
    backend_->db_->AddClusters({CreateCluster(visit_ids)});
  }

  // Verifies a cluster has the expected ID and visit IDs.
  void VerifyCluster(const Cluster& actual,
                     const ClusterExpectation& expected) {
    EXPECT_EQ(actual.cluster_id, expected.cluster_id);
    EXPECT_EQ(GetVisitIds(actual.visits), expected.visit_ids);
  }

  // Verifies clusters have the expected IDs and visit IDs.
  void VerifyClusters(const std::vector<Cluster>& actual,
                      const std::vector<ClusterExpectation>& expected) {
    ASSERT_EQ(actual.size(), expected.size());
    for (size_t i = 0; i < actual.size(); i++) {
      SCOPED_TRACE(i);
      VerifyCluster(actual[i], expected[i]);
    }
  }

  // Helper to get a consistent time; i.e. given the same `relative_seconds`,
  // will return the same `Time`.
  base::Time GetRelativeTime(int relative_seconds) {
    static const base::Time time_now = base::Time::Now();
    return time_now + base::Seconds(relative_seconds);
  }

  // Helper to check if a segment (identified by `segment_id`) exists in
  // `segments`.
  bool HasSegmentWithID(SegmentID segment_id) {
    sql::Statement s(backend_->GetDBForTesting().GetUniqueStatement(
        "SELECT COUNT(*) FROM segments WHERE id = ?"));
    s.BindInt64(0, segment_id);

    if (!s.Step()) {
      return false;
    }

    return s.ColumnInt(0) > 0;
  }

  // Helper to get the total number of visits from segment_usage matching
  // `segment_id`.
  int TotalNumVisitsForSegment(SegmentID segment_id) {
    sql::Statement s(backend_->GetDBForTesting().GetUniqueStatement(
        "SELECT SUM(visit_count) FROM segment_usage WHERE segment_id = ?"));
    s.BindInt64(0, segment_id);

    if (!s.Step()) {
      return 0;
    }

    return s.ColumnInt(0);
  }
};

class InMemoryHistoryBackendTest : public HistoryBackendTestBase,
                                   public testing::WithParamInterface<bool> {
 public:
  InMemoryHistoryBackendTest() {
    scoped_feature_list_.InitWithFeatureState(kHistoryDatabaseWriteAheadLogging,
                                              GetParam());
  }
  InMemoryHistoryBackendTest(const InMemoryHistoryBackendTest&) = delete;
  InMemoryHistoryBackendTest& operator=(const InMemoryHistoryBackendTest&) =
      delete;
  ~InMemoryHistoryBackendTest() override = default;

 protected:
  void SimulateNotificationURLsDeleted(const URLRow* row1,
                                       const URLRow* row2 = nullptr,
                                       const URLRow* row3 = nullptr) {
    URLRows rows;
    rows.push_back(*row1);
    if (row2) {
      rows.push_back(*row2);
    }
    if (row3) {
      rows.push_back(*row3);
    }

    NotifyDeletions(DeletionInfo::ForUrls(rows, std::set<GURL>()));
  }

  size_t GetNumberOfMatchingSearchTerms(const KeywordID keyword_id,
                                        const std::u16string& prefix) {
    URLDatabase* url_db = mem_backend_->db();
    auto enumerator =
        url_db->CreateKeywordSearchTermVisitEnumerator(keyword_id, prefix);
    KeywordSearchTermVisitList matching_terms;
    GetAutocompleteSearchTermsFromEnumerator(*enumerator, /*count=*/SIZE_MAX,
                                             SearchTermRankingPolicy::kRecency,
                                             &matching_terms);
    return matching_terms.size();
  }

  static URLRow CreateTestTypedURL() {
    URLRow url_row(GURL("https://www.google.com/"));
    url_row.set_id(10);
    url_row.set_title(u"Google Search");
    url_row.set_typed_count(1);
    url_row.set_visit_count(1);
    url_row.set_last_visit(base::Time::Now() - base::Hours(1));
    return url_row;
  }

  static URLRow CreateAnotherTestTypedURL() {
    URLRow url_row(GURL("https://maps.google.com/"));
    url_row.set_id(20);
    url_row.set_title(u"Google Maps");
    url_row.set_typed_count(2);
    url_row.set_visit_count(3);
    url_row.set_last_visit(base::Time::Now() - base::Hours(2));
    return url_row;
  }

  static URLRow CreateTestNonTypedURL() {
    URLRow url_row(GURL("https://news.google.com/"));
    url_row.set_id(30);
    url_row.set_title(u"Google News");
    url_row.set_visit_count(5);
    url_row.set_last_visit(base::Time::Now() - base::Hours(3));
    return url_row;
  }

  void PopulateTestURLsAndSearchTerms(URLRow* row1,
                                      URLRow* row2,
                                      const std::u16string& term1,
                                      const std::u16string& term2);

  void TestAddingAndChangingURLRows(
      const SimulateNotificationCallback& callback);

  static const KeywordID kTestKeywordId;
  static const char16_t kTestSearchTerm1[];
  static const char16_t kTestSearchTerm2[];
};

const KeywordID InMemoryHistoryBackendTest::kTestKeywordId(42);
const char16_t InMemoryHistoryBackendTest::kTestSearchTerm1[] = u"banana";
const char16_t InMemoryHistoryBackendTest::kTestSearchTerm2[] = u"orange";

// http://crbug.com/114287
#if BUILDFLAG(IS_WIN)
#define MAYBE_Loaded DISABLED_Loaded
#else
#define MAYBE_Loaded Loaded
#endif  // BUILDFLAG(IS_WIN)
TEST_F(HistoryBackendTest, MAYBE_Loaded) {
  ASSERT_TRUE(backend_.get());
  ASSERT_TRUE(loaded_);
}

TEST_F(HistoryBackendTest, DeleteAll) {
  ASSERT_TRUE(backend_.get());

  // Add two favicons, each with two bitmaps. Note that we add favicon2 before
  // adding favicon1. This is so that favicon1 one gets ID 2 autoassigned to
  // the database, which will change when the other one is deleted. This way
  // we can test that updating works properly.
  GURL favicon_url1("http://www.google.com/favicon.ico");
  GURL favicon_url2("http://news.google.com/favicon.ico");
  favicon_base::FaviconID favicon2 =
      favicon_db()->AddFavicon(favicon_url2, IconType::kFavicon);
  favicon_base::FaviconID favicon1 =
      favicon_db()->AddFavicon(favicon_url1, IconType::kFavicon);

  std::vector<unsigned char> data;
  data.push_back('a');
  EXPECT_TRUE(favicon_db()->AddFaviconBitmap(
      favicon1, new base::RefCountedBytes(data), FaviconBitmapType::ON_VISIT,
      base::Time::Now(), kSmallSize));
  data[0] = 'b';
  EXPECT_TRUE(favicon_db()->AddFaviconBitmap(
      favicon1, new base::RefCountedBytes(data), FaviconBitmapType::ON_VISIT,
      base::Time::Now(), kLargeSize));

  data[0] = 'c';
  EXPECT_TRUE(favicon_db()->AddFaviconBitmap(
      favicon2, new base::RefCountedBytes(data), FaviconBitmapType::ON_VISIT,
      base::Time::Now(), kSmallSize));
  data[0] = 'd';
  EXPECT_TRUE(favicon_db()->AddFaviconBitmap(
      favicon2, new base::RefCountedBytes(data), FaviconBitmapType::ON_VISIT,
      base::Time::Now(), kLargeSize));

  // First visit two URLs.
  URLRow row1(GURL("http://www.google.com/"));
  row1.set_visit_count(2);
  row1.set_typed_count(1);
  row1.set_last_visit(base::Time::Now());
  favicon_db()->AddIconMapping(row1.url(), favicon1,
                               favicon::PageUrlType::kRegular);

  URLRow row2(GURL("http://news.google.com/"));
  row2.set_visit_count(1);
  row2.set_last_visit(base::Time::Now());
  favicon_db()->AddIconMapping(row2.url(), favicon2,
                               favicon::PageUrlType::kRegular);

  URLRows rows;
  rows.push_back(row2);  // Reversed order for the same reason as favicons.
  rows.push_back(row1);
  backend_->AddPagesWithDetails(rows, SOURCE_BROWSED);

  URLID row1_id = backend_->db_->GetRowForURL(row1.url(), nullptr);
  URLID row2_id = backend_->db_->GetRowForURL(row2.url(), nullptr);

  // Get the two visits for the URLs we just added.
  VisitVector visits;
  backend_->db_->GetVisitsForURL(row1_id, &visits);
  ASSERT_EQ(1U, visits.size());

  visits.clear();
  backend_->db_->GetVisitsForURL(row2_id, &visits);
  ASSERT_EQ(1U, visits.size());

  // The in-memory backend should have been set and it should have gotten the
  // typed URL.
  ASSERT_TRUE(mem_backend_.get());
  URLRow outrow1;
  EXPECT_TRUE(mem_backend_->db_->GetRowForURL(row1.url(), nullptr));

  // Star row1.
  history_client_.AddBookmark(row1.url());

  // Now finally clear all history.
  ClearBroadcastedNotifications();
  backend_->DeleteAllHistory();

  // The first URL should be preserved but the time should be cleared.
  EXPECT_TRUE(backend_->db_->GetRowForURL(row1.url(), &outrow1));
  EXPECT_EQ(row1.url(), outrow1.url());
  EXPECT_EQ(0, outrow1.visit_count());
  EXPECT_EQ(0, outrow1.typed_count());
  EXPECT_TRUE(base::Time() == outrow1.last_visit());

  // The second row should be deleted.
  URLRow outrow2;
  EXPECT_FALSE(backend_->db_->GetRowForURL(row2.url(), &outrow2));

  // All visits should be deleted for both URLs.
  VisitVector all_visits;
  backend_->db_->GetAllVisitsInRange(base::Time(), base::Time(), kNoAppIdFilter,
                                     0, &all_visits);
  ASSERT_EQ(0U, all_visits.size());

  // We should have a favicon and favicon bitmaps for the first URL only. We
  // look them up by favicon URL since the IDs may have changed.
  favicon_base::FaviconID out_favicon1 =
      favicon_db()->GetFaviconIDForFaviconURL(favicon_url1, IconType::kFavicon);
  EXPECT_TRUE(out_favicon1);

  std::vector<FaviconBitmap> favicon_bitmaps;
  EXPECT_TRUE(favicon_db()->GetFaviconBitmaps(out_favicon1, &favicon_bitmaps));
  ASSERT_EQ(2u, favicon_bitmaps.size());

  FaviconBitmap favicon_bitmap1 = favicon_bitmaps[0];
  FaviconBitmap favicon_bitmap2 = favicon_bitmaps[1];

  // Favicon bitmaps do not need to be in particular order.
  if (favicon_bitmap1.pixel_size == kLargeSize) {
    FaviconBitmap tmp_favicon_bitmap = favicon_bitmap1;
    favicon_bitmap1 = favicon_bitmap2;
    favicon_bitmap2 = tmp_favicon_bitmap;
  }

  EXPECT_TRUE(BitmapDataEqual('a', favicon_bitmap1.bitmap_data));
  EXPECT_EQ(kSmallSize, favicon_bitmap1.pixel_size);

  EXPECT_TRUE(BitmapDataEqual('b', favicon_bitmap2.bitmap_data));
  EXPECT_EQ(kLargeSize, favicon_bitmap2.pixel_size);

  favicon_base::FaviconID out_favicon2 =
      favicon_db()->GetFaviconIDForFaviconURL(favicon_url2, IconType::kFavicon);
  EXPECT_FALSE(out_favicon2) << "Favicon not deleted";

  // The remaining URL should still reference the same favicon, even if its
  // ID has changed.
  std::vector<IconMapping> mappings;
  EXPECT_TRUE(favicon_db()->GetIconMappingsForPageURL(
      outrow1.url(), {IconType::kFavicon}, &mappings));
  EXPECT_EQ(1u, mappings.size());
  EXPECT_EQ(out_favicon1, mappings[0].icon_id);

  // The first URL should still be bookmarked.
  EXPECT_TRUE(history_client_.IsBookmarked(row1.url()));

  // Check that we fire the notification about all history having been deleted.
  ASSERT_EQ(1u, urls_deleted_notifications().size());
  EXPECT_TRUE(urls_deleted_notifications()[0].IsAllHistory());
  EXPECT_FALSE(urls_deleted_notifications()[0].is_from_expiration());
}

// Test that clearing all history does not delete bookmark favicons in the
// special case that the bookmark page URL is no longer present in the History
// database's urls table.
TEST_F(HistoryBackendTest, DeleteAllURLPreviouslyDeleted) {
  ASSERT_TRUE(backend_.get());

  GURL kPageURL("http://www.google.com");
  GURL kFaviconURL("http://www.google.com/favicon.ico");

  // Setup: Add visit for `kPageURL`.
  URLRow row(kPageURL);
  row.set_visit_count(2);
  row.set_typed_count(1);
  row.set_last_visit(base::Time::Now());
  backend_->AddPagesWithDetails(std::vector<URLRow>(1u, row), SOURCE_BROWSED);

  // Setup: Add favicon for `kPageURL`.
  std::vector<unsigned char> data;
  data.push_back('a');
  favicon_base::FaviconID favicon = favicon_db()->AddFavicon(
      kFaviconURL, IconType::kFavicon, new base::RefCountedBytes(data),
      FaviconBitmapType::ON_VISIT, base::Time::Now(), kSmallSize);
  favicon_db()->AddIconMapping(row.url(), favicon,
                               favicon::PageUrlType::kRegular);

  history_client_.AddBookmark(kPageURL);

  // Test initial state.
  URLID row_id = backend_->db_->GetRowForURL(kPageURL, nullptr);
  ASSERT_NE(0, row_id);
  VisitVector visits;
  backend_->db_->GetVisitsForURL(row_id, &visits);
  ASSERT_EQ(1U, visits.size());

  std::vector<IconMapping> icon_mappings;
  ASSERT_TRUE(favicon_db()->GetIconMappingsForPageURL(
      kPageURL, {IconType::kFavicon}, &icon_mappings));
  ASSERT_EQ(1u, icon_mappings.size());

  // Delete information for `kPageURL`, then clear all browsing data.
  backend_->DeleteURL(kPageURL);
  backend_->DeleteAllHistory();

  // Ensure delete notifications were propagated with the correct reason.
  EXPECT_EQ(2u, urls_deleted_notifications().size());
  for (const DeletionInfo& info : urls_deleted_notifications()) {
    EXPECT_EQ(DeletionInfo::Reason::kOther, info.deletion_reason());
  }

  // Test that the entry in the url table for the bookmark is gone but that the
  // favicon data for the bookmark is still there.
  ASSERT_EQ(0, backend_->db_->GetRowForURL(kPageURL, nullptr));

  icon_mappings.clear();
  EXPECT_TRUE(favicon_db()->GetIconMappingsForPageURL(
      kPageURL, {IconType::kFavicon}, &icon_mappings));
  EXPECT_EQ(1u, icon_mappings.size());
}

// Checks that adding a visit, then calling DeleteAll, and then trying to add
// data for the visited page works.  This can happen when clearing the history
// immediately after visiting a page.
TEST_F(HistoryBackendTest, DeleteAllThenAddData) {
  ASSERT_TRUE(backend_.get());

  base::Time visit_time = base::Time::Now();
  GURL url("http://www.google.com/");
  HistoryAddPageArgs request(
      url, visit_time, 0, 0, std::nullopt, GURL(), RedirectList(),
      ui::PAGE_TRANSITION_KEYWORD_GENERATED, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(request);

  // Check that a row was added.
  URLRow outrow;
  EXPECT_TRUE(backend_->db_->GetRowForURL(url, &outrow));

  // Check that the visit was added.
  VisitVector all_visits;
  backend_->db_->GetAllVisitsInRange(base::Time(), base::Time(), kNoAppIdFilter,
                                     0, &all_visits);
  ASSERT_EQ(1U, all_visits.size());

  // Clear all history.
  backend_->DeleteAllHistory();

  // Ensure delete notifications were propagated with the correct reason.
  ASSERT_EQ(1u, urls_deleted_notifications().size());
  EXPECT_EQ(DeletionInfo::Reason::kOther,
            urls_deleted_notifications()[0].deletion_reason());

  // The row should be deleted.
  EXPECT_FALSE(backend_->db_->GetRowForURL(url, &outrow));

  // The visit should be deleted.
  backend_->db_->GetAllVisitsInRange(base::Time(), base::Time(), kNoAppIdFilter,
                                     0, &all_visits);
  ASSERT_EQ(0U, all_visits.size());

  // Try and set the title.
  backend_->SetPageTitle(url, u"Title");

  // The row should still be deleted.
  EXPECT_FALSE(backend_->db_->GetRowForURL(url, &outrow));

  // The visit should still be deleted.
  backend_->db_->GetAllVisitsInRange(base::Time(), base::Time(), kNoAppIdFilter,
                                     0, &all_visits);
  ASSERT_EQ(0U, all_visits.size());
}

TEST_F(HistoryBackendTest, URLsNoLongerBookmarked) {
  GURL favicon_url1("http://www.google.com/favicon.ico");
  GURL favicon_url2("http://news.google.com/favicon.ico");

  std::vector<unsigned char> data;
  data.push_back('1');
  favicon_base::FaviconID favicon1 = favicon_db()->AddFavicon(
      favicon_url1, IconType::kFavicon, new base::RefCountedBytes(data),
      FaviconBitmapType::ON_VISIT, base::Time::Now(), gfx::Size());

  data[0] = '2';
  favicon_base::FaviconID favicon2 = favicon_db()->AddFavicon(
      favicon_url2, IconType::kFavicon, new base::RefCountedBytes(data),
      FaviconBitmapType::ON_VISIT, base::Time::Now(), gfx::Size());

  // First visit two URLs.
  URLRow row1(GURL("http://www.google.com/"));
  row1.set_visit_count(2);
  row1.set_typed_count(1);
  row1.set_last_visit(base::Time::Now());
  EXPECT_TRUE(favicon_db()->AddIconMapping(row1.url(), favicon1,
                                           favicon::PageUrlType::kRegular));

  URLRow row2(GURL("http://news.google.com/"));
  row2.set_visit_count(1);
  row2.set_last_visit(base::Time::Now());
  EXPECT_TRUE(favicon_db()->AddIconMapping(row2.url(), favicon2,
                                           favicon::PageUrlType::kRegular));

  URLRows rows;
  rows.push_back(row2);  // Reversed order for the same reason as favicons.
  rows.push_back(row1);
  backend_->AddPagesWithDetails(rows, SOURCE_BROWSED);

  URLID row1_id = backend_->db_->GetRowForURL(row1.url(), nullptr);
  URLID row2_id = backend_->db_->GetRowForURL(row2.url(), nullptr);

  // Star the two URLs.
  history_client_.AddBookmark(row1.url());
  history_client_.AddBookmark(row2.url());

  // Delete url 2.
  backend_->expire_backend()->DeleteURL(row2.url(), base::Time::Max());
  EXPECT_FALSE(backend_->db_->GetRowForURL(row2.url(), nullptr));
  VisitVector visits;
  backend_->db_->GetVisitsForURL(row2_id, &visits);
  EXPECT_EQ(0U, visits.size());
  // The favicon should still be valid.
  EXPECT_EQ(favicon2, favicon_db()->GetFaviconIDForFaviconURL(
                          favicon_url2, IconType::kFavicon));

  // Unstar row2.
  history_client_.DelBookmark(row2.url());

  // Tell the backend it was unstarred. We have to explicitly do this as
  // BookmarkModel isn't wired up to the backend during testing.
  std::set<GURL> unstarred_urls;
  unstarred_urls.insert(row2.url());
  backend_->URLsNoLongerBookmarked(unstarred_urls);

  // The URL should still not exist.
  EXPECT_FALSE(backend_->db_->GetRowForURL(row2.url(), nullptr));
  // And the favicon should be deleted.
  EXPECT_EQ(0, favicon_db()->GetFaviconIDForFaviconURL(favicon_url2,
                                                       IconType::kFavicon));

  // Unstar row 1.
  history_client_.DelBookmark(row1.url());

  // Tell the backend it was unstarred. We have to explicitly do this as
  // BookmarkModel isn't wired up to the backend during testing.
  unstarred_urls.clear();
  unstarred_urls.insert(row1.url());
  backend_->URLsNoLongerBookmarked(unstarred_urls);

  // The URL should still exist (because there were visits).
  EXPECT_EQ(row1_id, backend_->db_->GetRowForURL(row1.url(), nullptr));

  // There should still be visits.
  visits.clear();
  backend_->db_->GetVisitsForURL(row1_id, &visits);
  EXPECT_EQ(1U, visits.size());

  // The favicon should still be valid.
  EXPECT_EQ(favicon1, favicon_db()->GetFaviconIDForFaviconURL(
                          favicon_url1, IconType::kFavicon));
}

// Tests a handful of assertions for a navigation with a type of
// KEYWORD_GENERATED.
TEST_F(HistoryBackendTest, KeywordGenerated) {
  ASSERT_TRUE(backend_.get());

  GURL url("http://google.com");

  base::Time visit_time = base::Time::Now() - base::Days(1);
  HistoryAddPageArgs request(
      url, visit_time, 0, 0, std::nullopt, GURL(), RedirectList(),
      ui::PAGE_TRANSITION_KEYWORD_GENERATED, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(request);

  // A row should have been added for the url.
  URLRow row;
  URLID url_id = backend_->db()->GetRowForURL(url, &row);
  ASSERT_NE(0, url_id);

  // The typed count should be 1.
  ASSERT_EQ(1, row.typed_count());

  // KEYWORD_GENERATED urls should not be added to the segment db.
  std::string segment_name = VisitSegmentDatabase::ComputeSegmentName(url);
  EXPECT_EQ(0, backend_->db()->GetSegmentNamed(segment_name));

  // One visit should be added.
  VisitVector visits;
  EXPECT_TRUE(backend_->db()->GetVisitsForURL(url_id, &visits));
  EXPECT_EQ(1U, visits.size());

  // But no visible visits.
  visits.clear();
  QueryOptions query_options;
  query_options.max_count = 1;
  backend_->db()->GetVisibleVisitsInRange(query_options, &visits);
  EXPECT_TRUE(visits.empty());

  // Going back to the same entry should not increment the typed count.
  ui::PageTransition back_transition = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_FORWARD_BACK);
  HistoryAddPageArgs back_request(
      url, visit_time, 0, 0, std::nullopt, GURL(), RedirectList(),
      back_transition, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(back_request);
  url_id = backend_->db()->GetRowForURL(url, &row);
  ASSERT_NE(0, url_id);
  ASSERT_EQ(1, row.typed_count());

  // Expire the visits.
  std::set<GURL> restrict_urls;
  backend_->expire_backend()->ExpireHistoryBetween(
      restrict_urls, kNoAppIdFilter, visit_time, base::Time::Now(),
      /*user_initiated*/ true);

  // The visit should have been nuked.
  visits.clear();
  EXPECT_TRUE(backend_->db()->GetVisitsForURL(url_id, &visits));
  EXPECT_TRUE(visits.empty());

  // As well as the url.
  ASSERT_EQ(0, backend_->db()->GetRowForURL(url, &row));
}

TEST_F(HistoryBackendTest, SegmentsDoNotIncludeRedirects) {
  ASSERT_TRUE(backend_.get());

  base::Time visit_time = base::Time::Now() - base::Days(1);

  // 1. Typed visit (no redirect). A segment should be created.
  GURL typed_url("http://typed-no-redirect.com");
  HistoryAddPageArgs typed_request(
      typed_url, visit_time, 0, 0, std::nullopt, GURL(), RedirectList(),
      ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(typed_request);

  std::string typed_segment_name =
      VisitSegmentDatabase::ComputeSegmentName(typed_url);
  SegmentID typed_segment_id =
      backend_->db()->GetSegmentNamed(typed_segment_name);
  EXPECT_NE(0, typed_segment_id);

  // 2. Client redirect: User visits referrer_url (typed), which then
  // client-redirects to target_url, resulting in two separate AddPage() calls.
  // A segment should be created for referrer_url, but NOT for target_url.
  GURL referrer_url("http://client-redirect-referrer.com");
  HistoryAddPageArgs referrer_request(
      referrer_url, visit_time - base::Seconds(10), 0, 0, std::nullopt, GURL(),
      RedirectList(), ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(referrer_request);

  std::string referrer_segment_name =
      VisitSegmentDatabase::ComputeSegmentName(referrer_url);
  EXPECT_NE(0, backend_->db()->GetSegmentNamed(referrer_segment_name));

  GURL client_redirect_target_url("http://client-redirect-target.com");
  HistoryAddPageArgs client_redirect_request(
      client_redirect_target_url, visit_time, 0, 0, std::nullopt, referrer_url,
      RedirectList{referrer_url, client_redirect_target_url},
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_CLIENT_REDIRECT),
      false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(client_redirect_request);

  std::string client_redirect_target_segment_name =
      VisitSegmentDatabase::ComputeSegmentName(client_redirect_target_url);
  EXPECT_EQ(
      0, backend_->db()->GetSegmentNamed(client_redirect_target_segment_name));

  // 3. Single visit with ui::PAGE_TRANSITION_TYPED |
  // ui::PAGE_TRANSITION_SERVER_REDIRECT (this shouldn't usually happen, but
  // could represent a synced/restored visit). No segment should be created.
  GURL single_server_redirect_url("http://single-server-redirect.com");
  HistoryAddPageArgs single_server_redirect_request(
      single_server_redirect_url, visit_time, 0, 0, std::nullopt, GURL(),
      RedirectList(),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_SERVER_REDIRECT),
      false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(single_server_redirect_request);

  std::string single_server_redirect_segment_name =
      VisitSegmentDatabase::ComputeSegmentName(single_server_redirect_url);
  EXPECT_EQ(
      0, backend_->db()->GetSegmentNamed(single_server_redirect_segment_name));

  // 4. Realistic server redirect chain: User types server_redirect_source_url,
  // which server-redirects to server_redirect_target_url. A segment should be
  // created for the source_url, but NOT for the target_url.
  GURL server_redirect_source_url("http://server-redirect-source.com");
  GURL server_redirect_target_url("http://server-redirect-target.com");
  HistoryAddPageArgs server_redirect_request(
      server_redirect_target_url, visit_time, 0, 0, std::nullopt, GURL(),
      RedirectList{server_redirect_source_url, server_redirect_target_url},
      ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(server_redirect_request);

  std::string server_redirect_source_segment_name =
      VisitSegmentDatabase::ComputeSegmentName(server_redirect_source_url);
  EXPECT_NE(
      0, backend_->db()->GetSegmentNamed(server_redirect_source_segment_name));

  std::string server_redirect_target_segment_name =
      VisitSegmentDatabase::ComputeSegmentName(server_redirect_target_url);
  EXPECT_EQ(
      0, backend_->db()->GetSegmentNamed(server_redirect_target_segment_name));

  // 5. Bookmark non-redirect control.
  // A segment should be created.
  GURL bookmark_url("http://bookmark-no-redirect.com");
  HistoryAddPageArgs bookmark_request(
      bookmark_url, visit_time, 0, 0, std::nullopt, GURL(), RedirectList(),
      ui::PAGE_TRANSITION_AUTO_BOOKMARK, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(bookmark_request);

  std::string bookmark_segment_name =
      VisitSegmentDatabase::ComputeSegmentName(bookmark_url);
  SegmentID bookmark_segment_id =
      backend_->db()->GetSegmentNamed(bookmark_segment_name);
  EXPECT_NE(0, bookmark_segment_id);

  // 6. Bookmark with server redirect (e.g. synced/restored or
  // individually-added redirect visit). No segment should be created.
  GURL bookmark_redirect_url("http://bookmark-server-redirect.com");
  HistoryAddPageArgs bookmark_redirect_request(
      bookmark_redirect_url, visit_time, 0, 0, std::nullopt, GURL(),
      RedirectList(),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_AUTO_BOOKMARK |
                                ui::PAGE_TRANSITION_SERVER_REDIRECT),
      false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(bookmark_redirect_request);

  std::string bookmark_redirect_segment_name =
      VisitSegmentDatabase::ComputeSegmentName(bookmark_redirect_url);
  EXPECT_EQ(0, backend_->db()->GetSegmentNamed(bookmark_redirect_segment_name));
}

TEST_F(HistoryBackendTest, AddPage404) {
  ASSERT_TRUE(backend_.get());

  // Call `AddPage()` with a 404 visit.
  GURL url("http://www.google.com/404");
  const ContextID context_id = 1;
  const int nav_entry_id = 1;
  HistoryAddPageArgs request(
      url, base::Time::Now(), context_id, nav_entry_id,
      /*local_navigation_id=*/std::nullopt, GURL(), RedirectList(),
      ui::PAGE_TRANSITION_TYPED, /*hidden=*/true, SOURCE_BROWSED,
      history::VisitResponseCodeCategory::k404, /*did_replace_entry=*/false,
      /*consider_for_ntp_most_visited=*/false,
      VisitContextEphemerality::kNotEphemeral, /*title=*/std::nullopt,
      std::optional<GURL>(url), std::optional<GURL>(url));
  backend_->AddPage(request);

  // The visit should have been added to the VisitDatabase...
  URLRow url_row;
  ASSERT_TRUE(backend_->GetURL(url, &url_row));
  VisitVector visits;
  ASSERT_TRUE(backend_->db_->GetMostRecentVisitsForURL(
      backend_->db()->GetRowForURL(url, nullptr), kMaxVisitsToQuery,
      VisitQuery404sPolicy::kInclude404s, &visits));
  ASSERT_EQ(1u, visits.size());

  // ... and the VisitedLinkDatabase ...
  VisitRow visit_row = visits.at(0);
  VisitedLinkRow visit_link_row;
  EXPECT_EQ(backend_->db()->GetVisitedLinkRow(visit_row.visited_link_id,
                                              visit_link_row),
            true);
  VisitedLinkID visited_link_id_404 = backend_->db()->GetRowForVisitedLink(
      visit_row.url_id, url, url, visit_link_row);
  EXPECT_EQ(visited_link_id_404, visit_row.visited_link_id);

  // ...but it should not be tracked by `VisitTracker`.
  EXPECT_EQ(
      0, backend_->visit_tracker().GetLastVisit(context_id, nav_entry_id, url));
}

TEST_F(HistoryBackendTest, OpenerWithRedirect) {
  ASSERT_TRUE(backend_.get());

  base::Time visit_time = base::Time::Now() - base::Days(1);
  GURL initial_url("http://google.com/c");
  GURL server_redirect_url("http://google.com/a");
  GURL client_redirect_url("http://google.com/b");

  ContextID context_id1 = 1;
  ContextID context_id2 = 2;

  // Add an initial page.
  int nav_entry_id = 2;
  HistoryAddPageArgs initial_request(
      initial_url, visit_time, context_id1, nav_entry_id,
      /*local_navigation_id=*/std::nullopt, GURL(), RedirectList(),
      ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(initial_request);

  VisitVector visits;
  URLRow row;
  URLID id = backend_->db()->GetRowForURL(initial_url, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  ASSERT_EQ(1U, visits.size());
  VisitID initial_visit_id = visits[0].visit_id;

  // Simulate the initial URL opening a page that then redirects.
  HistoryAddPageArgs request(
      client_redirect_url, base::Time::Now() - base::Seconds(1), context_id2, 0,
      std::nullopt, GURL(),
      /*redirects=*/{server_redirect_url, client_redirect_url},
      ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true,
      VisitContextEphemerality::kNotEphemeral, std::nullopt,
      /*top_level_url*/ std::nullopt,
      /*frame_url*/ std::nullopt,
      Opener(context_id1, nav_entry_id, initial_url));
  backend_->AddPage(request);

  visits.clear();
  backend_->db()->GetAllVisitsInRange(visit_time, base::Time::Now(),
                                      kNoAppIdFilter, 5, &visits);
  // There should be 3 visits: initial visit, server redirect, and client
  // redirect.
  ASSERT_EQ(visits.size(), 3u);
  EXPECT_EQ(visits[1].opener_visit, initial_visit_id);
  // Opener should only be populated on first visit of chain.
  EXPECT_EQ(visits[2].opener_visit, 0);
}

TEST_F(HistoryBackendTest, ClientRedirect) {
  ASSERT_TRUE(backend_.get());

  int transition1;
  int transition2;

  // Initial transition to page A.
  GURL url_a("http://google.com/a");
  AddClientRedirect(GURL(), url_a, false, base::Time(), &transition1,
                    &transition2);
  EXPECT_TRUE(transition2 & ui::PAGE_TRANSITION_CHAIN_END);

  // User initiated redirect to page B.
  GURL url_b("http://google.com/b");
  AddClientRedirect(url_a, url_b, false, base::Time(), &transition1,
                    &transition2);
  EXPECT_TRUE(transition1 & ui::PAGE_TRANSITION_CHAIN_END);
  EXPECT_TRUE(transition2 & ui::PAGE_TRANSITION_CHAIN_END);

  // Non-user initiated redirect to page C.
  GURL url_c("http://google.com/c");
  AddClientRedirect(url_b, url_c, true, base::Time(), &transition1,
                    &transition2);
  EXPECT_FALSE(transition1 & ui::PAGE_TRANSITION_CHAIN_END);
  EXPECT_TRUE(transition2 & ui::PAGE_TRANSITION_CHAIN_END);
}

// Do not update original URL on form submission redirect
TEST_F(HistoryBackendTest, FormSubmitRedirect) {
  ASSERT_TRUE(backend_.get());
  const std::u16string page1_title = u"Form";
  const std::u16string page2_title = u"New Page";

  // User goes to form page.
  GURL url_a("http://www.google.com/a");
  HistoryAddPageArgs request(url_a, base::Time::Now(), 0, 0, std::nullopt,
                             GURL(), RedirectList(), ui::PAGE_TRANSITION_TYPED,
                             false, SOURCE_BROWSED,
                             VisitResponseCodeCategory::kNot404, false, true,
                             VisitContextEphemerality::kNotEphemeral,
                             std::optional<std::u16string>(page1_title));
  backend_->AddPage(request);

  // Check that URL was added.
  ASSERT_EQ(1, num_url_visited_notifications());
  const URLVisitedList& visited_url_list = url_visited_notifications();
  ASSERT_EQ(1u, visited_url_list.size());
  const URLRow& visited_url = visited_url_list[0].first;
  EXPECT_EQ(page1_title, visited_url.title());
  ClearBroadcastedNotifications();

  // User submits form and is redirected.
  int transition1;
  int transition2;
  GURL url_b("http://google.com/b");
  AddServerRedirect(url_a, url_b, false, base::Time::Now(), page2_title,
                    transition1, transition2);
  EXPECT_TRUE(transition1 & ui::PAGE_TRANSITION_CHAIN_START);
  EXPECT_TRUE(transition2 & ui::PAGE_TRANSITION_CHAIN_END);

  // Check that first URL did not change, but the second did.
  ASSERT_EQ(1, num_url_visited_notifications());
  const URLVisitedList& visited_url_list2 = url_visited_notifications();
  ASSERT_EQ(1u, visited_url_list2.size());
  const URLRow& visited_url2 = visited_url_list2[0].first;
  EXPECT_EQ(page2_title, visited_url2.title());
}

TEST_F(HistoryBackendTest, AddPagesWithDetails) {
  ASSERT_TRUE(backend_.get());

  // Import one non-typed URL, and two recent and one expired typed URLs.
  URLRow row1(GURL("https://news.google.com/"));
  row1.set_visit_count(1);
  row1.set_last_visit(base::Time::Now());
  URLRow row2(GURL("https://www.google.com/"));
  row2.set_typed_count(1);
  row2.set_last_visit(base::Time::Now());
  URLRow row3(GURL("https://mail.google.com/"));
  row3.set_visit_count(1);
  row3.set_typed_count(1);
  row3.set_last_visit(base::Time::Now() - base::Days(7 - 1));
  URLRow row4(GURL("https://maps.google.com/"));
  row4.set_visit_count(1);
  row4.set_typed_count(1);
  row4.set_last_visit(base::Time::Now() - base::Days(365 + 2));

  URLRows rows;
  rows.push_back(row1);
  rows.push_back(row2);
  rows.push_back(row3);
  rows.push_back(row4);
  backend_->AddPagesWithDetails(rows, SOURCE_BROWSED);

  // Verify that recent URLs have ended up in the main `db_`, while the already
  // expired URL has been ignored.
  URLRow stored_row1, stored_row2, stored_row3, stored_row4;
  EXPECT_NE(0, backend_->db_->GetRowForURL(row1.url(), &stored_row1));
  EXPECT_NE(0, backend_->db_->GetRowForURL(row2.url(), &stored_row2));
  EXPECT_NE(0, backend_->db_->GetRowForURL(row3.url(), &stored_row3));
  EXPECT_EQ(0, backend_->db_->GetRowForURL(row4.url(), &stored_row4));

  // Ensure that a notification was fired for both typed and non-typed URLs.
  // Further verify that the IDs in the notification are set to those that are
  // in effect in the main database. The InMemoryHistoryBackend relies on this
  // for caching.
  ASSERT_EQ(1, num_urls_modified_notifications());

  const URLRows& changed_urls = urls_modified_notifications()[0];
  EXPECT_EQ(3u, changed_urls.size());

  auto it_row1 =
      std::ranges::find_if(changed_urls, URLRow::URLRowHasURL(row1.url()));
  ASSERT_NE(changed_urls.end(), it_row1);
  EXPECT_EQ(stored_row1.id(), it_row1->id());

  auto it_row2 =
      std::ranges::find_if(changed_urls, URLRow::URLRowHasURL(row2.url()));
  ASSERT_NE(changed_urls.end(), it_row2);
  EXPECT_EQ(stored_row2.id(), it_row2->id());

  auto it_row3 =
      std::ranges::find_if(changed_urls, URLRow::URLRowHasURL(row3.url()));
  ASSERT_NE(changed_urls.end(), it_row3);
  EXPECT_EQ(stored_row3.id(), it_row3->id());
}

// This verifies that a notification is fired. In-depth testing of logic should
// be done in HistoryTest.SetTitle.
TEST_F(HistoryBackendTest, SetPageTitleFiresNotificationWithCorrectDetails) {
  const char16_t kTestUrlTitle[] = u"Google Search";

  ASSERT_TRUE(backend_.get());

  // Add two pages, then change the title of the second one.
  URLRow row1(GURL("https://news.google.com/"));
  row1.set_typed_count(1);
  row1.set_last_visit(base::Time::Now());
  URLRow row2(GURL("https://www.google.com/"));
  row2.set_visit_count(2);
  row2.set_last_visit(base::Time::Now());

  URLRows rows;
  rows.push_back(row1);
  rows.push_back(row2);
  backend_->AddPagesWithDetails(rows, SOURCE_BROWSED);

  ClearBroadcastedNotifications();
  backend_->SetPageTitle(row2.url(), kTestUrlTitle);

  // Ensure that a notification was fired, and further verify that the IDs in
  // the notification are set to those that are in effect in the main database.
  // The InMemoryHistoryBackend relies on this for caching.
  URLRow stored_row2;
  EXPECT_TRUE(backend_->GetURL(row2.url(), &stored_row2));
  ASSERT_EQ(1, num_urls_modified_notifications());

  const URLRows& changed_urls = urls_modified_notifications()[0];
  ASSERT_EQ(1u, changed_urls.size());
  EXPECT_EQ(kTestUrlTitle, changed_urls[0].title());
  EXPECT_EQ(stored_row2.id(), changed_urls[0].id());
}

// There's no importer on Android.
#if !BUILDFLAG(IS_ANDROID)
TEST_F(HistoryBackendTest, ImportedFaviconsTest) {
  // Setup test data - two Urls in the history, one with favicon assigned and
  // one without.
  GURL favicon_url1("http://www.google.com/favicon.ico");
  std::vector<unsigned char> data;
  data.push_back('1');
  favicon_base::FaviconID favicon1 = favicon_db()->AddFavicon(
      favicon_url1, IconType::kFavicon,
      base::MakeRefCounted<base::RefCountedBytes>(std::move(data)),
      FaviconBitmapType::ON_VISIT, base::Time::Now(), gfx::Size());
  URLRow row1(GURL("http://www.google.com/"));
  row1.set_visit_count(1);
  row1.set_last_visit(base::Time::Now());
  EXPECT_TRUE(favicon_db()->AddIconMapping(row1.url(), favicon1,
                                           favicon::PageUrlType::kRegular));

  URLRow row2(GURL("http://news.google.com/"));
  row2.set_visit_count(1);
  row2.set_last_visit(base::Time::Now());
  URLRows rows;
  rows.push_back(row1);
  rows.push_back(row2);
  backend_->AddPagesWithDetails(rows, SOURCE_BROWSED);
  URLRow url_row1, url_row2;
  EXPECT_NE(0, backend_->db_->GetRowForURL(row1.url(), &url_row1));
  EXPECT_NE(0, backend_->db_->GetRowForURL(row2.url(), &url_row2));
  EXPECT_EQ(1u, NumIconMappingsForPageURL(row1.url(), IconType::kFavicon));
  EXPECT_EQ(0u, NumIconMappingsForPageURL(row2.url(), IconType::kFavicon));

  // Now provide one imported favicon for both URLs already in the registry.
  // The new favicon should only be used with the URL that doesn't already have
  // a favicon.
  favicon_base::FaviconUsageDataList favicons;
  favicon_base::FaviconUsageData favicon;
  favicon.favicon_url = GURL("http://news.google.com/favicon.ico");
  favicon.png_data.push_back('2');
  favicon.urls.insert(row1.url());
  favicon.urls.insert(row2.url());
  favicons.push_back(favicon);
  backend_->SetImportedFavicons(favicons);
  EXPECT_NE(0, backend_->db_->GetRowForURL(row1.url(), &url_row1));
  EXPECT_NE(0, backend_->db_->GetRowForURL(row2.url(), &url_row2));

  std::vector<IconMapping> mappings;
  EXPECT_TRUE(favicon_db()->GetIconMappingsForPageURL(
      row1.url(), {IconType::kFavicon}, &mappings));
  EXPECT_EQ(1u, mappings.size());
  EXPECT_EQ(favicon1, mappings[0].icon_id);
  EXPECT_EQ(favicon_url1, mappings[0].icon_url);

  mappings.clear();
  EXPECT_TRUE(favicon_db()->GetIconMappingsForPageURL(
      row2.url(), {IconType::kFavicon}, &mappings));
  EXPECT_EQ(1u, mappings.size());
  EXPECT_EQ(favicon.favicon_url, mappings[0].icon_url);

  // A URL should not be added to history (to store favicon), if
  // the URL is not bookmarked.
  GURL url3("http://mail.google.com");
  favicons.clear();
  favicon.favicon_url = GURL("http://mail.google.com/favicon.ico");
  favicon.png_data.push_back('3');
  favicon.urls.insert(url3);
  favicons.push_back(favicon);
  backend_->SetImportedFavicons(favicons);
  URLRow url_row3;
  EXPECT_EQ(0, backend_->db_->GetRowForURL(url3, &url_row3));

  // If the URL is bookmarked, it should get added to history with 0 visits.
  history_client_.AddBookmark(url3);
  backend_->SetImportedFavicons(favicons);
  EXPECT_NE(0, backend_->db_->GetRowForURL(url3, &url_row3));
  EXPECT_EQ(0, url_row3.visit_count());
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(HistoryBackendTest, StripUsernamePasswordTest) {
  ASSERT_TRUE(backend_.get());

  GURL url("http://anyuser:anypass@www.google.com");
  GURL stripped_url("http://www.google.com");

  // Clear all history.
  backend_->DeleteAllHistory();

  // Visit the url with username, password.
  backend_->AddPageVisit(url, base::Time::Now(), /*referring_visit=*/0,
                         /*external_referrer_url=*/GURL(),
                         ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
                         VisitResponseCodeCategory::kNot404, true, false, true);

  // Fetch the row information about stripped url from history db.
  VisitVector visits;
  URLID row_id = backend_->db_->GetRowForURL(stripped_url, nullptr);
  backend_->db_->GetVisitsForURL(row_id, &visits);

  // Check if stripped url is stored in database.
  ASSERT_EQ(1U, visits.size());
}

TEST_F(HistoryBackendTest, AddPageVisitBackForward) {
  ASSERT_TRUE(backend_.get());

  GURL url("http://www.google.com");

  // Clear all history.
  backend_->DeleteAllHistory();

  // Visit the url after typing it.
  backend_->AddPageVisit(url, base::Time::Now(), /*referring_visit=*/0,
                         /*external_referrer_url=*/GURL(),
                         ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
                         VisitResponseCodeCategory::kNot404, true, false, true);

  // Ensure both the typed count and visit count are 1.
  VisitVector visits;
  URLRow row;
  URLID id = backend_->db()->GetRowForURL(url, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  EXPECT_EQ(1, row.typed_count());
  EXPECT_EQ(1, row.visit_count());

  // Visit the url again via back/forward.
  backend_->AddPageVisit(
      url, base::Time::Now(), /*referring_visit=*/0,
      /*external_referrer_url=*/GURL(),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_FORWARD_BACK),
      false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false, false,
      true);

  // Ensure the typed count is still 1 but the visit count is 2.
  id = backend_->db()->GetRowForURL(url, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  EXPECT_EQ(1, row.typed_count());
  EXPECT_EQ(2, row.visit_count());
}

TEST_F(HistoryBackendTest, AddPageVisitRedirectBackForward) {
  ASSERT_TRUE(backend_.get());

  GURL url1("http://www.google.com");
  GURL url2("http://www.chromium.org");

  // Clear all history.
  backend_->DeleteAllHistory();

  // Visit a typed URL with a redirect.
  backend_->AddPageVisit(url1, base::Time::Now(), /*referring_visit=*/0,
                         /*external_referrer_url=*/GURL(),
                         ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
                         VisitResponseCodeCategory::kNot404, true, false, true);
  backend_->AddPageVisit(
      url2, base::Time::Now(), /*referring_visit=*/0,
      /*external_referrer_url=*/GURL(),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_CLIENT_REDIRECT),
      false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false, false,
      true);

  // Ensure the redirected URL does not count as typed.
  VisitVector visits;
  URLRow row;
  URLID id = backend_->db()->GetRowForURL(url2, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  EXPECT_EQ(0, row.typed_count());
  EXPECT_EQ(1, row.visit_count());

  // Visit the redirected url again via back/forward.
  backend_->AddPageVisit(
      url2, base::Time::Now(), /*referring_visit=*/0,
      /*external_referrer_url=*/GURL(),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_FORWARD_BACK |
                                ui::PAGE_TRANSITION_CLIENT_REDIRECT),
      false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false, false,
      true);

  // Ensure the typed count is still 1 but the visit count is 2.
  id = backend_->db()->GetRowForURL(url2, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  EXPECT_EQ(0, row.typed_count());
  EXPECT_EQ(2, row.visit_count());
}

TEST_F(HistoryBackendTest, AddPageVisitSource) {
  ASSERT_TRUE(backend_.get());

  GURL url("http://www.google.com");

  // Clear all history.
  backend_->DeleteAllHistory();

  // Assume visiting the url from an extension.
  backend_->AddPageVisit(url, base::Time::Now(), /*referring_visit=*/0,
                         /*external_referrer_url=*/GURL(),
                         ui::PAGE_TRANSITION_TYPED, false, SOURCE_EXTENSION,
                         VisitResponseCodeCategory::kNot404, true, false, true);
  // Assume the url is imported from Firefox.
  backend_->AddPageVisit(url, base::Time::Now(), /*referring_visit=*/0,
                         /*external_referrer_url=*/GURL(),
                         ui::PAGE_TRANSITION_TYPED, false,
                         SOURCE_FIREFOX_IMPORTED,
                         VisitResponseCodeCategory::kNot404, true, false, true);
  // Assume this url is also synced.
  backend_->AddPageVisit(url, base::Time::Now(), /*referring_visit=*/0,
                         /*external_referrer_url=*/GURL(),
                         ui::PAGE_TRANSITION_TYPED, false, SOURCE_SYNCED,
                         VisitResponseCodeCategory::kNot404, true, false, true);
  // Assume this url is actor-caused.
  backend_->AddPageVisit(url, base::Time::Now(), /*referring_visit=*/0,
                         /*external_referrer_url=*/GURL(),
                         ui::PAGE_TRANSITION_TYPED, false, SOURCE_ACTOR,
                         VisitResponseCodeCategory::kNot404, true, false, true);

  // Fetch the row information about the url from history db.
  VisitVector visits;
  URLID row_id = backend_->db_->GetRowForURL(url, nullptr);
  backend_->db_->GetVisitsForURL(row_id, &visits);

  // Check if all the visits to the url are stored in database.
  ASSERT_EQ(4U, visits.size());
  VisitSourceMap visit_sources;
  ASSERT_TRUE(backend_->GetVisitsSource(visits, &visit_sources));
  ASSERT_EQ(4U, visit_sources.size());

  EXPECT_THAT(visit_sources,
              UnorderedElementsAre(
                  Pair(_, SOURCE_EXTENSION), Pair(_, SOURCE_FIREFOX_IMPORTED),
                  Pair(_, SOURCE_SYNCED), Pair(_, SOURCE_ACTOR)));
}

TEST_F(HistoryBackendTest, AddPageVisitNotLastVisit) {
  ASSERT_TRUE(backend_.get());

  GURL url("http://www.google.com");

  // Clear all history.
  backend_->DeleteAllHistory();

  // Create visit times
  base::Time recent_time = base::Time::Now();
  base::TimeDelta visit_age = base::Days(3);
  base::Time older_time = recent_time - visit_age;

  // Visit the url with recent time.
  backend_->AddPageVisit(url, recent_time, /*referring_visit=*/0,
                         /*external_referrer_url=*/GURL(),
                         ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
                         VisitResponseCodeCategory::kNot404, true, false, true);

  // Add to the url a visit with older time (could be syncing from another
  // client, etc.).
  backend_->AddPageVisit(url, older_time, /*referring_visit=*/0,
                         /*external_referrer_url=*/GURL(),
                         ui::PAGE_TRANSITION_TYPED, false, SOURCE_SYNCED,
                         VisitResponseCodeCategory::kNot404, true, false, true);

  // Fetch the row information about url from history db.
  VisitVector visits;
  URLRow row;
  URLID row_id = backend_->db_->GetRowForURL(url, &row);
  backend_->db_->GetVisitsForURL(row_id, &visits);

  // Last visit time should be the most recent time, not the most recently added
  // visit.
  ASSERT_EQ(2U, visits.size());
  ASSERT_EQ(recent_time, row.last_visit());
}

TEST_F(HistoryBackendTest, AddPageVisitFiresNotificationWithCorrectDetails) {
  ASSERT_TRUE(backend_.get());

  GURL url1("http://www.google.com");
  GURL url2("http://maps.google.com");

  // Clear all history.
  backend_->DeleteAllHistory();
  ClearBroadcastedNotifications();

  // Visit two distinct URLs, the second one twice.
  backend_->AddPageVisit(
      url1, base::Time::Now(), /*referring_visit=*/0,
      /*external_referrer_url=*/GURL(), ui::PAGE_TRANSITION_LINK, false,
      SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false, false, true);
  for (int i = 0; i < 2; ++i) {
    backend_->AddPageVisit(
        url2, base::Time::Now(), /*referring_visit=*/0,
        /*external_referrer_url=*/GURL(), ui::PAGE_TRANSITION_TYPED, false,
        SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, true, false, true);
  }

  URLRow stored_row1, stored_row2;
  EXPECT_NE(0, backend_->db_->GetRowForURL(url1, &stored_row1));
  EXPECT_NE(0, backend_->db_->GetRowForURL(url2, &stored_row2));

  // Expect that HistoryServiceObserver::OnURLVisited has been called 3 times,
  // and that each time the URLRows have the correct URLs and IDs set.
  ASSERT_EQ(3, num_url_visited_notifications());
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
      url_visited_notifications()[0].second.transition,
      ui::PAGE_TRANSITION_LINK));
  EXPECT_EQ(stored_row1.id(), url_visited_notifications()[0].first.id());
  EXPECT_EQ(stored_row1.url(), url_visited_notifications()[0].first.url());

  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
      url_visited_notifications()[1].second.transition,
      ui::PAGE_TRANSITION_TYPED));
  EXPECT_EQ(stored_row2.id(), url_visited_notifications()[1].first.id());
  EXPECT_EQ(stored_row2.url(), url_visited_notifications()[1].first.url());

  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(
      url_visited_notifications()[2].second.transition,
      ui::PAGE_TRANSITION_TYPED));
  EXPECT_EQ(stored_row2.id(), url_visited_notifications()[2].first.id());
  EXPECT_EQ(stored_row2.url(), url_visited_notifications()[2].first.url());
}

TEST_F(HistoryBackendTest, AddPageArgsSource) {
  ASSERT_TRUE(backend_.get());

  GURL url("http://testpageargs.com");

  // Assume this page is browsed by user.
  HistoryAddPageArgs request1(
      url, base::Time::Now(), 0, 0, std::nullopt, GURL(), RedirectList(),
      ui::PAGE_TRANSITION_KEYWORD_GENERATED, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(request1);
  // Assume this page is synced.
  HistoryAddPageArgs request2(url, base::Time::Now(), 0, 0, std::nullopt,
                              GURL(), RedirectList(), ui::PAGE_TRANSITION_LINK,
                              false, SOURCE_SYNCED,
                              VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(request2);
  // Assume this page is browsed again.
  HistoryAddPageArgs request3(url, base::Time::Now(), 0, 0, std::nullopt,
                              GURL(), RedirectList(), ui::PAGE_TRANSITION_TYPED,
                              false, SOURCE_BROWSED,
                              VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(request3);

  // Three visits should be added with proper sources.
  VisitVector visits;
  URLRow row;
  URLID id = backend_->db()->GetRowForURL(url, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  ASSERT_EQ(3U, visits.size());
  VisitSourceMap visit_sources;
  ASSERT_TRUE(backend_->GetVisitsSource(visits, &visit_sources));
  ASSERT_EQ(1U, visit_sources.size());
  EXPECT_EQ(SOURCE_SYNCED, visit_sources.begin()->second);
}

TEST_F(HistoryBackendTest, AddPageArgsConsiderForNewTabPageMostVisited) {
  ASSERT_TRUE(backend_.get());

  GURL url("http://testpageargs.com");

  // Request with `consider_for_ntp_most_visited` as true.
  HistoryAddPageArgs request1(
      url, base::Time::Now() - base::Days(2), 0, 0, std::nullopt, GURL(),
      RedirectList(), ui::PAGE_TRANSITION_KEYWORD_GENERATED, false,
      SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false,
      /*consider_for_ntp_most_visited=*/true);
  backend_->AddPage(request1);

  // Request with `consider_for_ntp_most_visited` as false.
  HistoryAddPageArgs request2(url, base::Time::Now() - base::Days(1), 0, 0,
                              std::nullopt, GURL(), RedirectList(),
                              ui::PAGE_TRANSITION_LINK, false, SOURCE_SYNCED,
                              VisitResponseCodeCategory::kNot404, false,
                              /*consider_for_ntp_most_visited=*/false);
  backend_->AddPage(request2);

  // Request with `consider_for_ntp_most_visited` as true.
  HistoryAddPageArgs request3(url, base::Time::Now(), 0, 0, std::nullopt,
                              GURL(), RedirectList(), ui::PAGE_TRANSITION_TYPED,
                              false, SOURCE_BROWSED,
                              VisitResponseCodeCategory::kNot404, false,
                              /*consider_for_ntp_most_visited=*/true);
  backend_->AddPage(request3);

  // Three visits should be added.
  VisitVector visits;
  URLRow row;
  URLID id = backend_->db()->GetRowForURL(url, &row);

  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  ASSERT_EQ(3U, visits.size());

  // Assert consider_for_ntp_most_visited is correctly set for the visits.
  EXPECT_EQ(visits[0].consider_for_ntp_most_visited, true);
  EXPECT_EQ(visits[1].consider_for_ntp_most_visited, false);
  EXPECT_EQ(visits[2].consider_for_ntp_most_visited, true);
}

TEST_F(HistoryBackendTest, UntypedIntranetHostPromotion) {
  ASSERT_TRUE(backend_.get());

  // 1. An untyped intranet host should be promoted to TYPED.
  {
    GURL intranet_url("http://myhost");
    HistoryAddPageArgs request(intranet_url, base::Time::Now(), 0, 0,
                               std::nullopt, GURL(), RedirectList(),
                               ui::PAGE_TRANSITION_LINK, false, SOURCE_BROWSED,
                               VisitResponseCodeCategory::kNot404, false, true);
    backend_->AddPage(request);

    VisitVector visits;
    URLRow row;
    URLID id = backend_->db()->GetRowForURL(intranet_url, &row);
    ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
    ASSERT_EQ(1U, visits.size());
    // Should be promoted to TYPED.
    EXPECT_TRUE(ui::PageTransitionCoreTypeIs(visits[0].transition,
                                             ui::PAGE_TRANSITION_TYPED));
  }

  // 2. A public IPv4 literal should NOT be promoted to TYPED.
  {
    GURL ipv4_url("https://8.8.8.8");
    HistoryAddPageArgs request(ipv4_url, base::Time::Now(), 0, 0, std::nullopt,
                               GURL(), RedirectList(), ui::PAGE_TRANSITION_LINK,
                               false, SOURCE_BROWSED,
                               VisitResponseCodeCategory::kNot404, false, true);
    backend_->AddPage(request);

    VisitVector visits;
    URLRow row;
    URLID id = backend_->db()->GetRowForURL(ipv4_url, &row);
    ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
    ASSERT_EQ(1U, visits.size());
    // Should NOT be promoted to TYPED (should remain LINK).
    EXPECT_TRUE(ui::PageTransitionCoreTypeIs(visits[0].transition,
                                             ui::PAGE_TRANSITION_LINK));
  }

  // 3. A public IPv6 literal should NOT be promoted to TYPED.
  {
    GURL ipv6_url("https://[2001:4860:4860::8888]");
    HistoryAddPageArgs request(ipv6_url, base::Time::Now(), 0, 0, std::nullopt,
                               GURL(), RedirectList(), ui::PAGE_TRANSITION_LINK,
                               false, SOURCE_BROWSED,
                               VisitResponseCodeCategory::kNot404, false, true);
    backend_->AddPage(request);

    VisitVector visits;
    URLRow row;
    URLID id = backend_->db()->GetRowForURL(ipv6_url, &row);
    ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
    ASSERT_EQ(1U, visits.size());
    // Should NOT be promoted to TYPED (should remain LINK).
    EXPECT_TRUE(ui::PageTransitionCoreTypeIs(visits[0].transition,
                                             ui::PAGE_TRANSITION_LINK));
  }

  // 4. A regular public domain should NOT be promoted to TYPED.
  {
    GURL public_url("https://google.com");
    HistoryAddPageArgs request(public_url, base::Time::Now(), 0, 0,
                               std::nullopt, GURL(), RedirectList(),
                               ui::PAGE_TRANSITION_LINK, false, SOURCE_BROWSED,
                               VisitResponseCodeCategory::kNot404, false, true);
    backend_->AddPage(request);

    VisitVector visits;
    URLRow row;
    URLID id = backend_->db()->GetRowForURL(public_url, &row);
    ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
    ASSERT_EQ(1U, visits.size());
    // Should NOT be promoted to TYPED (should remain LINK).
    EXPECT_TRUE(ui::PageTransitionCoreTypeIs(visits[0].transition,
                                             ui::PAGE_TRANSITION_LINK));
  }
}

TEST_F(HistoryBackendTest, AddContentModelAnnotationsWithNoEntryInVisitTable) {
  ASSERT_TRUE(backend_.get());

  GURL url("http://pagewithvisit.com");
  ContextID context_id = 1;
  int nav_entry_id = 1;

  HistoryAddPageArgs request(url, base::Time::Now(), context_id, nav_entry_id,
                             /*local_navigation_id=*/std::nullopt, GURL(),
                             RedirectList(), ui::PAGE_TRANSITION_TYPED, false,
                             SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
                             false, true);
  backend_->AddPage(request);

  VisitVector visits;
  URLRow row;
  URLID id = backend_->db()->GetRowForURL(url, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  ASSERT_EQ(1U, visits.size());
  VisitID visit_id = visits[0].visit_id;

  // Delete the visit.
  backend_->DeleteURL(url);

  // Try adding the model_annotations. It should be a no-op as there's no
  // matching entry in the visits table.
  VisitContentModelAnnotations model_annotations = {
      0.5f,
      {{/*id=*/"1", /*weight=*/1}, {/*id=*/"2", /*weight=*/1}},
      123,
      {{/*id=*/"entity1", /*weight=*/1}, {/*id=*/"entity2", /*weight=*/1}}};
  backend_->AddContentModelAnnotationsForVisit(visit_id, model_annotations);

  // The content_annotations table should have no entries.
  VisitContentAnnotations got_content_annotations;
  ASSERT_FALSE(backend_->db()->GetContentAnnotationsForVisit(
      visit_id, &got_content_annotations));
}

TEST_F(HistoryBackendTest, AddRelatedSearchesWithNoEntryInVisitTable) {
  ASSERT_TRUE(backend_.get());

  GURL url("http://pagewithvisit.com");
  ContextID context_id = 1;
  int nav_entry_id = 1;

  HistoryAddPageArgs request(url, base::Time::Now(), context_id, nav_entry_id,
                             /*local_navigation_id=*/std::nullopt, GURL(),
                             RedirectList(), ui::PAGE_TRANSITION_TYPED, false,
                             SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
                             false, true);
  backend_->AddPage(request);

  VisitVector visits;
  URLRow row;
  URLID id = backend_->db()->GetRowForURL(url, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  ASSERT_EQ(1U, visits.size());
  VisitID visit_id = visits[0].visit_id;

  // Delete the visit.
  backend_->DeleteURL(url);

  // Try adding the related searches. It should be a no-op as there's no
  // matching entry in the visits table.
  backend_->AddRelatedSearchesForVisit(
      visit_id, {"related searches", "búsquedas relacionadas"});

  // The content_annotations table should have no entries.
  VisitContentAnnotations got_content_annotations;
  ASSERT_FALSE(backend_->db()->GetContentAnnotationsForVisit(
      visit_id, &got_content_annotations));
}

TEST_F(HistoryBackendTest, AddSearchMetadataWithNoEntryInVisitTable) {
  ASSERT_TRUE(backend_.get());

  GURL url("http://pagewithvisit.com?q=search");
  ContextID context_id = 1;
  int nav_entry_id = 1;

  HistoryAddPageArgs request(url, base::Time::Now(), context_id, nav_entry_id,
                             /*local_navigation_id=*/std::nullopt, GURL(),
                             RedirectList(), ui::PAGE_TRANSITION_TYPED, false,
                             SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
                             false, true);
  backend_->AddPage(request);

  VisitVector visits;
  URLRow row;
  URLID id = backend_->db()->GetRowForURL(url, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  ASSERT_EQ(1U, visits.size());
  VisitID visit_id = visits[0].visit_id;

  // Delete the visit.
  backend_->DeleteURL(url);

  // Try adding the search metadata. It should be a no-op as there's no
  // matching entry in the visits table.
  backend_->AddSearchMetadataForVisit(
      visit_id, GURL("http://pagewithvisit.com?q=search"), u"search");

  // The content_annotations table should have no entries.
  VisitContentAnnotations got_content_annotations;
  ASSERT_FALSE(backend_->db()->GetContentAnnotationsForVisit(
      visit_id, &got_content_annotations));
}

TEST_F(HistoryBackendTest, AddContentModelAnnotations) {
  ASSERT_TRUE(backend_.get());

  GURL url("http://pagewithvisit.com");
  ContextID context_id = 1;
  int nav_entry_id = 1;

  HistoryAddPageArgs request(url, base::Time::Now(), context_id, nav_entry_id,
                             /*local_navigation_id=*/std::nullopt, GURL(),
                             RedirectList(), ui::PAGE_TRANSITION_TYPED, false,
                             SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
                             false, true);
  backend_->AddPage(request);

  VisitVector visits;
  URLRow row;
  URLID id = backend_->db()->GetRowForURL(url, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  ASSERT_EQ(1U, visits.size());
  VisitID visit_id = visits[0].visit_id;

  VisitContentModelAnnotations model_annotations_without_entities = {
      0.5f, {{/*id=*/"1", /*weight=*/1}, {/*id=*/"2", /*weight=*/1}}, 123, {}};
  backend_->AddContentModelAnnotationsForVisit(
      visit_id, model_annotations_without_entities);
  VisitContentModelAnnotations model_annotations_only_entities = {
      -1.0f,
      {},
      -1,
      {{/*id=*/"entity1", /*weight=*/1}, {/*id=*/"entity2", /*weight=*/1}}};
  backend_->AddContentModelAnnotationsForVisit(visit_id,
                                               model_annotations_only_entities);

  VisitContentAnnotations got_content_annotations;
  ASSERT_TRUE(backend_->db()->GetContentAnnotationsForVisit(
      visit_id, &got_content_annotations));

  // Model annotations should be merged from both calls.
  EXPECT_EQ(VisitContentAnnotationFlag::kNone,
            got_content_annotations.annotation_flags);
  EXPECT_EQ(0.5f, got_content_annotations.model_annotations.visibility_score);
  EXPECT_THAT(
      got_content_annotations.model_annotations.categories,
      ElementsAre(
          VisitContentModelAnnotations::Category(/*id=*/"1", /*weight=*/1),
          VisitContentModelAnnotations::Category(/*id=*/"2", /*weight=*/1)));
  EXPECT_EQ(
      123, got_content_annotations.model_annotations.page_topics_model_version);
  EXPECT_THAT(got_content_annotations.model_annotations.entities,
              ElementsAre(VisitContentModelAnnotations::Category(
                              /*id=*/"entity1", /*weight=*/1),
                          VisitContentModelAnnotations::Category(
                              /*id=*/"entity2", /*weight=*/1)));

  QueryOptions options;
  options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  QueryResults results = backend_->QueryHistory(/*text_query=*/{}, options);

  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(VisitContentAnnotationFlag::kNone,
            results[0].content_annotations().annotation_flags);
  EXPECT_EQ(
      0.5f,
      results[0].content_annotations().model_annotations.visibility_score);
  EXPECT_THAT(
      results[0].content_annotations().model_annotations.categories,
      ElementsAre(
          VisitContentModelAnnotations::Category(/*id=*/"1", /*weight=*/1),
          VisitContentModelAnnotations::Category(/*id=*/"2", /*weight=*/1)));
  EXPECT_EQ(123, results[0]
                     .content_annotations()
                     .model_annotations.page_topics_model_version);
  EXPECT_THAT(results[0].content_annotations().model_annotations.entities,
              ElementsAre(VisitContentModelAnnotations::Category(
                              /*id=*/"entity1", /*weight=*/1),
                          VisitContentModelAnnotations::Category(
                              /*id=*/"entity2", /*weight=*/1)));

  // Now, delete the URL. Content Annotations should be deleted.
  backend_->DeleteURL(url);
  ASSERT_FALSE(backend_->db()->GetContentAnnotationsForVisit(
      visit_id, &got_content_annotations));
}

TEST_F(HistoryBackendTest, AddRelatedSearches) {
  ASSERT_TRUE(backend_.get());

  GURL url("http://pagewithvisit.com");
  ContextID context_id = 1;
  int nav_entry_id = 1;

  HistoryAddPageArgs request(url, base::Time::Now(), context_id, nav_entry_id,
                             /*local_navigation_id=*/std::nullopt, GURL(),
                             RedirectList(), ui::PAGE_TRANSITION_TYPED, false,
                             SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
                             false, true);
  backend_->AddPage(request);

  VisitVector visits;
  URLRow row;
  URLID id = backend_->db()->GetRowForURL(url, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  ASSERT_EQ(1U, visits.size());
  VisitID visit_id = visits[0].visit_id;

  backend_->AddRelatedSearchesForVisit(
      visit_id, {"related searches", "búsquedas relacionadas"});

  VisitContentAnnotations got_content_annotations;
  ASSERT_TRUE(backend_->db()->GetContentAnnotationsForVisit(
      visit_id, &got_content_annotations));

  EXPECT_EQ(VisitContentAnnotationFlag::kNone,
            got_content_annotations.annotation_flags);
  EXPECT_EQ(-1.0f, got_content_annotations.model_annotations.visibility_score);
  ASSERT_TRUE(got_content_annotations.model_annotations.categories.empty());
  EXPECT_EQ(
      -1, got_content_annotations.model_annotations.page_topics_model_version);
  ASSERT_TRUE(got_content_annotations.model_annotations.entities.empty());
  EXPECT_THAT(got_content_annotations.related_searches,
              ElementsAre("related searches", "búsquedas relacionadas"));

  QueryOptions options;
  options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  QueryResults results = backend_->QueryHistory(/*text_query=*/{}, options);

  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(VisitContentAnnotationFlag::kNone,
            results[0].content_annotations().annotation_flags);
  EXPECT_EQ(VisitContentAnnotationFlag::kNone,
            got_content_annotations.annotation_flags);
  EXPECT_EQ(-1.0f, got_content_annotations.model_annotations.visibility_score);
  ASSERT_TRUE(got_content_annotations.model_annotations.categories.empty());
  EXPECT_EQ(
      -1, got_content_annotations.model_annotations.page_topics_model_version);
  ASSERT_TRUE(got_content_annotations.model_annotations.entities.empty());
  EXPECT_THAT(got_content_annotations.related_searches,
              ElementsAre("related searches", "búsquedas relacionadas"));

  // Now, delete the URL. Content Annotations should be deleted.
  backend_->DeleteURL(url);
  ASSERT_FALSE(backend_->db()->GetContentAnnotationsForVisit(
      visit_id, &got_content_annotations));
}

TEST_F(HistoryBackendTest, AddSearchMetadata) {
  ASSERT_TRUE(backend_.get());

  GURL url("http://pagewithvisit.com?q=search#garbage");
  ContextID context_id = 1;
  int nav_entry_id = 1;

  HistoryAddPageArgs request(url, base::Time::Now(), context_id, nav_entry_id,
                             /*local_navigation_id=*/std::nullopt, GURL(),
                             RedirectList(), ui::PAGE_TRANSITION_TYPED, false,
                             SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
                             false, true);
  backend_->AddPage(request);

  VisitVector visits;
  URLRow row;
  URLID id = backend_->db()->GetRowForURL(url, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  ASSERT_EQ(1U, visits.size());
  VisitID visit_id = visits[0].visit_id;

  backend_->AddSearchMetadataForVisit(
      visit_id, GURL("http://pagewithvisit.com?q=search"), u"search");

  VisitContentAnnotations got_content_annotations;
  ASSERT_TRUE(backend_->db()->GetContentAnnotationsForVisit(
      visit_id, &got_content_annotations));

  EXPECT_EQ(VisitContentAnnotationFlag::kNone,
            got_content_annotations.annotation_flags);
  EXPECT_EQ(-1.0f, got_content_annotations.model_annotations.visibility_score);
  ASSERT_TRUE(got_content_annotations.model_annotations.categories.empty());
  EXPECT_EQ(
      -1, got_content_annotations.model_annotations.page_topics_model_version);
  ASSERT_TRUE(got_content_annotations.model_annotations.entities.empty());
  ASSERT_TRUE(got_content_annotations.related_searches.empty());
  EXPECT_EQ(got_content_annotations.search_normalized_url,
            GURL("http://pagewithvisit.com?q=search"));
  EXPECT_EQ(got_content_annotations.search_terms, u"search");

  QueryOptions options;
  options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  QueryResults results = backend_->QueryHistory(/*text_query=*/{}, options);

  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(VisitContentAnnotationFlag::kNone,
            results[0].content_annotations().annotation_flags);
  EXPECT_EQ(VisitContentAnnotationFlag::kNone,
            got_content_annotations.annotation_flags);
  EXPECT_EQ(-1.0f, got_content_annotations.model_annotations.visibility_score);
  ASSERT_TRUE(got_content_annotations.model_annotations.categories.empty());
  EXPECT_EQ(
      -1, got_content_annotations.model_annotations.page_topics_model_version);
  ASSERT_TRUE(got_content_annotations.model_annotations.entities.empty());
  EXPECT_TRUE(got_content_annotations.related_searches.empty());
  EXPECT_EQ(got_content_annotations.search_normalized_url,
            GURL("http://pagewithvisit.com?q=search"));
  EXPECT_EQ(got_content_annotations.search_terms, u"search");

  // Now, delete the URL. Content Annotations should be deleted.
  backend_->DeleteURL(url);
  ASSERT_FALSE(backend_->db()->GetContentAnnotationsForVisit(
      visit_id, &got_content_annotations));
}

TEST_F(HistoryBackendTest, AddPageMetadata) {
  ASSERT_TRUE(backend_.get());

  GURL url("http://pagewithvisit.com");
  ContextID context_id = 1;
  int nav_entry_id = 1;

  HistoryAddPageArgs request(url, base::Time::Now(), context_id, nav_entry_id,
                             /*local_navigation_id=*/std::nullopt, GURL(),
                             RedirectList(), ui::PAGE_TRANSITION_TYPED, false,
                             SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
                             false, true);
  backend_->AddPage(request);

  VisitVector visits;
  URLRow row;
  URLID id = backend_->db()->GetRowForURL(url, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  ASSERT_EQ(1U, visits.size());
  VisitID visit_id = visits[0].visit_id;

  backend_->AddPageMetadataForVisit(visit_id, "alternative title");

  VisitContentAnnotations got_content_annotations;
  ASSERT_TRUE(backend_->db()->GetContentAnnotationsForVisit(
      visit_id, &got_content_annotations));

  EXPECT_EQ(VisitContentAnnotationFlag::kNone,
            got_content_annotations.annotation_flags);
  EXPECT_EQ(-1.0f, got_content_annotations.model_annotations.visibility_score);
  ASSERT_TRUE(got_content_annotations.model_annotations.categories.empty());
  EXPECT_EQ(
      -1, got_content_annotations.model_annotations.page_topics_model_version);
  ASSERT_TRUE(got_content_annotations.model_annotations.entities.empty());
  ASSERT_TRUE(got_content_annotations.related_searches.empty());
  ASSERT_TRUE(got_content_annotations.search_normalized_url.is_empty());
  ASSERT_TRUE(got_content_annotations.search_terms.empty());
  EXPECT_EQ(got_content_annotations.alternative_title, "alternative title");

  QueryOptions options;
  options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  QueryResults results = backend_->QueryHistory(/*text_query=*/{}, options);

  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(VisitContentAnnotationFlag::kNone,
            results[0].content_annotations().annotation_flags);
  EXPECT_EQ(VisitContentAnnotationFlag::kNone,
            got_content_annotations.annotation_flags);
  EXPECT_EQ(-1.0f, got_content_annotations.model_annotations.visibility_score);
  ASSERT_TRUE(got_content_annotations.model_annotations.categories.empty());
  EXPECT_EQ(
      -1, got_content_annotations.model_annotations.page_topics_model_version);
  ASSERT_TRUE(got_content_annotations.model_annotations.entities.empty());
  ASSERT_TRUE(got_content_annotations.related_searches.empty());
  EXPECT_EQ(got_content_annotations.alternative_title, "alternative title");

  // Now, delete the URL. Content Annotations should be deleted.
  backend_->DeleteURL(url);
  ASSERT_FALSE(backend_->db()->GetContentAnnotationsForVisit(
      visit_id, &got_content_annotations));
}

TEST_F(HistoryBackendTest, QueryHistoryWithEmptyQueryIncludesActorSource) {
  ASSERT_TRUE(backend_.get());

  // Add a SOURCE_BROWSED visit.
  GURL url1("http://pagewithvisit1.com");
  ContextID context_id1 = 1;
  int nav_entry_id1 = 1;

  HistoryAddPageArgs request1(
      url1, base::Time::Now(), context_id1, nav_entry_id1,
      /*local_navigation_id=*/std::nullopt, GURL(), RedirectList(),
      ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(request1);

  // Add a SOURCE_ACTOR visit.
  GURL url2("http://pagewithvisit2.com");
  ContextID context_id2 = 2;
  int nav_entry_id2 = 2;

  HistoryAddPageArgs request2(
      url2, base::Time::Now() + base::Minutes(1), context_id2, nav_entry_id2,
      /*local_navigation_id=*/std::nullopt, GURL(), RedirectList(),
      ui::PAGE_TRANSITION_TYPED, false, SOURCE_ACTOR,
      VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(request2);

  QueryOptions options;
  options.include_actor_visits = true;
  options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  QueryResults results = backend_->QueryHistory(/*text_query=*/{}, options);

  // Both BROWSED and ACTOR visit should be returned.
  EXPECT_THAT(results,
              testing::UnorderedElementsAre(
                  testing::AllOf(
                      testing::Property(&URLResult::url, url1),
                      testing::Property(&URLResult::has_actor_source, false)),
                  testing::AllOf(
                      testing::Property(&URLResult::url, url2),
                      testing::Property(&URLResult::has_actor_source, true))));
}

TEST_F(HistoryBackendTest, QueryHistoryWithTextQueryIncludesActorSource) {
  ASSERT_TRUE(backend_.get());

  // Add a SOURCE_BROWSED visit.
  GURL url1("http://pagewithvisit1.com");
  ContextID context_id1 = 1;
  int nav_entry_id1 = 1;

  HistoryAddPageArgs request1(
      url1, base::Time::Now(), context_id1, nav_entry_id1,
      /*local_navigation_id=*/std::nullopt, GURL(), RedirectList(),
      ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(request1);

  // Add a SOURCE_ACTOR visit.
  GURL url2("http://pagewithvisit2.com");
  ContextID context_id2 = 2;
  int nav_entry_id2 = 2;

  HistoryAddPageArgs request2(
      url2, base::Time::Now() + base::Minutes(1), context_id2, nav_entry_id2,
      /*local_navigation_id=*/std::nullopt, GURL(), RedirectList(),
      ui::PAGE_TRANSITION_TYPED, false, SOURCE_ACTOR,
      VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(request2);

  QueryOptions options;
  options.include_actor_visits = true;
  options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  QueryResults results = backend_->QueryHistory(/*text_query=*/u"com", options);

  // Both BROWSED and ACTOR visit should be returned.
  EXPECT_THAT(results,
              testing::UnorderedElementsAre(
                  testing::AllOf(
                      testing::Property(&URLResult::url, url1),
                      testing::Property(&URLResult::has_actor_source, false)),
                  testing::AllOf(
                      testing::Property(&URLResult::url, url2),
                      testing::Property(&URLResult::has_actor_source, true))));
}

// Tests that text searches record History.QueryHistoryText.Duration, while
// host-only searches record History.QueryHistoryBasic.Duration.
TEST_F(HistoryBackendTest, QueryHistoryTextRecordsDuration) {
  ASSERT_TRUE(backend_.get());

  HistoryAddPageArgs args;
  args.url = GURL("https://www.example.com/");
  args.time = base::Time::Now();
  backend_->AddPage(args);

  QueryOptions options;
  options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;

  {
    base::HistogramTester histogram_tester;
    QueryResults results =
        backend_->QueryHistory(/*text_query=*/u"example", options);
    EXPECT_EQ(1u, results.size());
    histogram_tester.ExpectTotalCount("History.QueryHistoryText.Duration", 1);
    histogram_tester.ExpectTotalCount("History.QueryHistoryBasic.Duration", 0);
  }

  {
    // Host-only searches go through `QueryHistoryBasic()`.
    options.hostname_suffix = "example.com";
    base::HistogramTester histogram_tester;
    QueryResults results = backend_->QueryHistory(/*text_query=*/{}, options);
    EXPECT_EQ(1u, results.size());
    histogram_tester.ExpectTotalCount("History.QueryHistoryText.Duration", 0);
    histogram_tester.ExpectTotalCount("History.QueryHistoryBasic.Duration", 1);
  }
}

// Tests that a text search returns each visit's own content annotations.
TEST_F(HistoryBackendTest,
       QueryHistoryWithTextQueryIncludesContentAnnotations) {
  ASSERT_TRUE(backend_.get());

  const GURL url("http://www.example.com/page");
  const base::Time now = base::Time::Now();
  constexpr size_t kNumVisits = 5;
  for (size_t i = 0; i < kNumVisits; ++i) {
    HistoryAddPageArgs request(
        url, now - base::Minutes(kNumVisits - i), /*context_id=*/1,
        /*nav_entry_id=*/base::checked_cast<int>(i + 1),
        /*local_navigation_id=*/std::nullopt, GURL(), RedirectList(),
        ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
        VisitResponseCodeCategory::kNot404, false, true);
    backend_->AddPage(request);
  }

  URLRow row;
  URLID url_id = backend_->db()->GetRowForURL(url, &row);
  VisitVector visits;
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(url_id, &visits));
  ASSERT_EQ(kNumVisits, visits.size());
  for (const VisitRow& visit : visits) {
    VisitContentAnnotations annotations;
    annotations.alternative_title = base::NumberToString(visit.visit_id);
    backend_->db()->AddContentAnnotationsForVisit(visit.visit_id, annotations);
  }

  QueryOptions options;
  options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  options.max_count = 2;
  QueryResults results = backend_->QueryHistory(u"example", options);

  // Only the two newest visits are returned, and each keeps its annotations.
  ASSERT_EQ(2u, results.size());
  EXPECT_EQ(now - base::Minutes(1), results[0].visit_time());
  EXPECT_EQ(now - base::Minutes(2), results[1].visit_time());
  for (const URLResult& result : results) {
    EXPECT_EQ(base::NumberToString(result.visit_id()),
              result.content_annotations().alternative_title);
  }
}

// Tests that a text search reports more results when the per-URL visit query
// is truncated by `max_count`, even though the merged results don't exceed
// `max_count`.
TEST_F(HistoryBackendTest,
       QueryHistoryTextHasMoreResultsWhenPerUrlVisitsTruncated) {
  ASSERT_TRUE(backend_.get());

  const GURL url("http://www.example.com/page");
  const base::Time now = base::Time::Now();
  constexpr size_t kNumVisits = 3;
  for (size_t i = 0; i < kNumVisits; ++i) {
    HistoryAddPageArgs request(
        url, now - base::Minutes(kNumVisits - i), /*context_id=*/1,
        /*nav_entry_id=*/base::checked_cast<int>(i + 1),
        /*local_navigation_id=*/std::nullopt, GURL(), RedirectList(),
        ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
        VisitResponseCodeCategory::kNot404, false, true);
    backend_->AddPage(request);
  }

  QueryOptions options;
  options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;

  // The only matching URL has more visits than `max_count`, so older visits
  // remain beyond the returned results.
  options.max_count = base::checked_cast<int>(kNumVisits - 1);
  QueryResults results = backend_->QueryHistory(u"example", options);
  EXPECT_EQ(kNumVisits - 1, results.size());
  EXPECT_TRUE(results.has_more_results());

  // All visits fit within `max_count`, so there are no more results.
  options.max_count = base::checked_cast<int>(kNumVisits);
  results = backend_->QueryHistory(u"example", options);
  EXPECT_EQ(kNumVisits, results.size());
  EXPECT_FALSE(results.has_more_results());
}

TEST_F(HistoryBackendTest, QueryHistoryTextEarlyTermination_Equivalence) {
  ASSERT_TRUE(backend_.get());

  // Anchor midday timestamps on two distinct local calendar days so per-day
  // deduplication never straddles midnight. Step across local midnights by 12
  // hours rather than subtracting `base::Days(N)` so a 25-hour DST fall-back
  // day cannot collapse two anchors onto the same calendar day.
  const base::Time today_midnight = base::Time::Now().LocalMidnight();
  const base::Time day3_midnight =
      (today_midnight - base::Hours(12)).LocalMidnight();
  const base::Time day2_midnight =
      (day3_midnight - base::Hours(12)).LocalMidnight();
  const base::Time day1_midnight =
      (day2_midnight - base::Hours(12)).LocalMidnight();
  const base::Time day1 = day1_midnight + base::Hours(12);
  const base::Time day2 = day2_midnight + base::Hours(12);
  ASSERT_LT(day1.LocalMidnight(), day2.LocalMidnight());

  base::flat_set<base::Time> seen_timestamps;
  int next_nav_entry_id = 0;
  auto add_visit = [&](const GURL& url, base::Time time,
                       ui::PageTransition transition, VisitSource source,
                       bool is_404, std::optional<std::string> app_id,
                       std::string_view annotation_title = {}) {
    ASSERT_TRUE(seen_timestamps.insert(time).second)
        << "Duplicate timestamp: " << time;

    HistoryAddPageArgs args;
    args.url = url;
    args.time = time;
    args.context_id = 1;
    args.nav_entry_id = ++next_nav_entry_id;
    args.transition = transition;
    args.hidden = is_404;
    args.visit_source = source;
    args.response_code_category = is_404 ? VisitResponseCodeCategory::k404
                                         : VisitResponseCodeCategory::kNot404;
    args.app_id = std::move(app_id);
    VisitContextAnnotations::OnVisitFields on_visit;
    on_visit.response_code = is_404 ? 404 : 200;
    args.context_annotations = on_visit;
    backend_->AddPage(args);

    if (!annotation_title.empty()) {
      URLRow row;
      URLID url_id = backend_->db()->GetRowForURL(url, &row);
      ASSERT_NE(0, url_id);
      VisitVector visits;
      ASSERT_TRUE(backend_->db()->GetVisitsForURL(url_id, &visits));
      auto it = std::ranges::find(visits, time, &VisitRow::visit_time);
      ASSERT_NE(visits.end(), it);
      VisitContentAnnotations annotations;
      annotations.alternative_title = std::string(annotation_title);
      backend_->db()->AddContentAnnotationsForVisit(it->visit_id, annotations);
    }
  };

  // Non-matching URL.
  add_visit(GURL("https://example.com/unrelated"), day2 + base::Minutes(40),
            ui::PAGE_TRANSITION_TYPED, SOURCE_BROWSED, /*is_404=*/false,
            "com.example.app");

  // Six core multi-visit URLs matching every filter, with two same-day visits
  // on `day1` and one visit on `day2`.
  for (int k = 0; k < 6; ++k) {
    const GURL url(
        base::StringPrintf("https://example.com/project-core-%d", k));
    add_visit(url, day1 + base::Minutes(2 * k), ui::PAGE_TRANSITION_TYPED,
              SOURCE_BROWSED, /*is_404=*/false, "com.example.app",
              base::StringPrintf("d1a_%d", k));
    add_visit(url, day1 + base::Minutes(2 * k + 1), ui::PAGE_TRANSITION_LINK,
              SOURCE_BROWSED, /*is_404=*/false, "com.example.app",
              base::StringPrintf("d1b_%d", k));
    add_visit(url, day2 + base::Minutes(2 * k), ui::PAGE_TRANSITION_TYPED,
              SOURCE_BROWSED, /*is_404=*/false, "com.example.app",
              base::StringPrintf("d2_%d", k));
    if (k < 2) {
      add_visit(url, day2 + base::Minutes(20 + k), ui::PAGE_TRANSITION_TYPED,
                SOURCE_ACTOR, /*is_404=*/false, "com.example.app",
                base::StringPrintf("actor_core_%d", k));
    }
  }

  // URLs whose only visits have non-visible transitions (both newer and older).
  add_visit(GURL("https://example.com/project-subframe-new"),
            day2 + base::Minutes(30), ui::PAGE_TRANSITION_AUTO_SUBFRAME,
            SOURCE_BROWSED, /*is_404=*/false, "com.example.app");
  add_visit(GURL("https://example.com/project-keyword-old"),
            day1 - base::Minutes(10), ui::PAGE_TRANSITION_KEYWORD_GENERATED,
            SOURCE_BROWSED, /*is_404=*/false, "com.example.app");

  // 404-only URL (stays hidden), URL with an older 200 visit before
  // `begin_bound` plus a newer 404 visit in range, and URL with both 200 and
  // 404 visits in range.
  add_visit(GURL("https://example.com/project-404-only"),
            day2 + base::Minutes(31), ui::PAGE_TRANSITION_TYPED, SOURCE_BROWSED,
            /*is_404=*/true, "com.example.app", "only404");
  const GURL range_404_url("https://example.com/project-range-404");
  add_visit(range_404_url, day1 - base::Hours(1), ui::PAGE_TRANSITION_TYPED,
            SOURCE_BROWSED, /*is_404=*/false, "com.example.app", "old200");
  add_visit(range_404_url, day2 + base::Minutes(29), ui::PAGE_TRANSITION_TYPED,
            SOURCE_BROWSED, /*is_404=*/true, "com.example.app", "inrange404");
  const GURL mixed_404_url("https://example.com/project-mixed-404");
  add_visit(mixed_404_url, day1 + base::Minutes(25), ui::PAGE_TRANSITION_TYPED,
            SOURCE_BROWSED, /*is_404=*/false, "com.example.app", "mixed200");
  add_visit(mixed_404_url, day2 + base::Minutes(32), ui::PAGE_TRANSITION_TYPED,
            SOURCE_BROWSED, /*is_404=*/true, "com.example.app", "mixed404");

  // Actor-only URLs.
  add_visit(GURL("https://example.com/project-actor-new"),
            day2 + base::Minutes(33), ui::PAGE_TRANSITION_TYPED, SOURCE_ACTOR,
            /*is_404=*/false, "com.example.app", "actor_new");
  add_visit(GURL("https://example.com/project-actor-old"),
            day1 + base::Minutes(26), ui::PAGE_TRANSITION_TYPED, SOURCE_ACTOR,
            /*is_404=*/false, "com.example.app", "actor_old");

  // Different / absent `app_id` URLs.
  add_visit(GURL("https://example.com/project-other-app-new"),
            day2 + base::Minutes(34), ui::PAGE_TRANSITION_TYPED, SOURCE_BROWSED,
            /*is_404=*/false, "com.other.app", "other_app");
  add_visit(GURL("https://example.com/project-no-app-old"),
            day1 + base::Minutes(27), ui::PAGE_TRANSITION_TYPED, SOURCE_BROWSED,
            /*is_404=*/false, std::nullopt, "no_app");

  // Out-of-time-range URLs (including one newer than `end_bound`).
  const base::Time begin_bound = day1;
  const base::Time end_bound = day2 + base::Minutes(35);
  add_visit(GURL("https://example.com/project-before-range"),
            day1 - base::Hours(2), ui::PAGE_TRANSITION_TYPED, SOURCE_BROWSED,
            /*is_404=*/false, "com.example.app", "before");
  add_visit(GURL("https://example.com/project-after-range"),
            day2 + base::Hours(2), ui::PAGE_TRANSITION_TYPED, SOURCE_BROWSED,
            /*is_404=*/false, "com.example.app", "after");

  // Matching-text URL on another host so `hostname_suffix` filtering actively
  // drops a top-ranked match inside `QueryHistoryText()`.
  const GURL other_host_url("https://other.test/project-other-host");
  add_visit(other_host_url, day2 + base::Minutes(36), ui::PAGE_TRANSITION_TYPED,
            SOURCE_BROWSED, /*is_404=*/false, "com.example.app", "other_host");

  auto run_with_flag = [&](bool enabled, const std::u16string& query,
                           const QueryOptions& options) {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitWithFeatureState(kHistoryQueryTextEarlyTermination,
                                      enabled);
    return backend_->QueryHistory(query, options);
  };

  auto expect_equivalent = [&](const std::u16string& query,
                               const QueryOptions& options) {
    QueryResults off_results = run_with_flag(/*enabled=*/false, query, options);
    QueryResults on_results = run_with_flag(/*enabled=*/true, query, options);

    EXPECT_EQ(off_results.has_more_results(), on_results.has_more_results());
    EXPECT_EQ(base::ToVector(off_results, &URLResult::visit_id),
              base::ToVector(on_results, &URLResult::visit_id));
    ASSERT_EQ(off_results.size(), on_results.size());
    for (size_t i = 0; i < off_results.size(); ++i) {
      EXPECT_EQ(off_results[i].url(), on_results[i].url());
      EXPECT_EQ(off_results[i].visit_time(), on_results[i].visit_time());
      EXPECT_EQ(off_results[i].has_actor_source(),
                on_results[i].has_actor_source());
      EXPECT_EQ(off_results[i].app_id(), on_results[i].app_id());
      EXPECT_EQ(off_results[i].content_annotations().alternative_title,
                on_results[i].content_annotations().alternative_title);
    }
  };

  for (QueryOptions::DuplicateHandling duplicate_policy :
       {QueryOptions::KEEP_ALL_DUPLICATES,
        QueryOptions::REMOVE_DUPLICATES_PER_DAY,
        QueryOptions::REMOVE_ALL_DUPLICATES}) {
    for (VisitQuery404sPolicy policy_404 :
         {VisitQuery404sPolicy::kInclude404s,
          VisitQuery404sPolicy::kExclude404s}) {
      for (bool include_actor : {false, true}) {
        for (bool use_time_bounds : {false, true}) {
          for (std::optional<std::string> app_id :
               {std::optional<std::string>(),
                std::optional<std::string>("com.example.app")}) {
            for (int max_count : {0, 1, 2, 5, 1000}) {
              SCOPED_TRACE(base::StringPrintf(
                  "dup=%d 404=%d actor=%d bounds=%d app=%d max=%d",
                  static_cast<int>(duplicate_policy),
                  static_cast<int>(policy_404), include_actor, use_time_bounds,
                  app_id.has_value(), max_count));
              QueryOptions options;
              options.duplicate_policy = duplicate_policy;
              options.policy_for_404_visits = policy_404;
              options.include_actor_visits = include_actor;
              if (use_time_bounds) {
                options.begin_time = begin_bound;
                options.end_time = end_bound;
              }
              options.app_id = app_id;
              options.max_count = max_count;
              expect_equivalent(u"project", options);
            }
          }
        }
      }
    }
  }

  // Text search with `hostname_suffix` filtering exercises
  // `QueryHistoryText()`'s host pre-filter and drops `other_host_url`.
  QueryOptions host_options;
  host_options.hostname_suffix = "example.com";
  host_options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  host_options.max_count = 5;
  expect_equivalent(u"project", host_options);
  {
    QueryResults host_results =
        run_with_flag(/*enabled=*/true, u"project", host_options);
    EXPECT_EQ(5u, host_results.size());
    for (const URLResult& result : host_results) {
      EXPECT_NE(result.url(), other_host_url);
    }
  }

  // Per-URL `OLDEST_FIRST` truncation still preserves top-`max_count`
  // descending results after `QueryHistoryText` merges and sorts visits.
  QueryOptions oldest_options;
  oldest_options.visit_order = QueryOptions::OLDEST_FIRST;
  oldest_options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  oldest_options.max_count = 2;
  expect_equivalent(u"project", oldest_options);
  oldest_options.begin_time = begin_bound;
  oldest_options.end_time = day2 + base::Minutes(25);
  expect_equivalent(u"project", oldest_options);
}

TEST_F(HistoryBackendTest,
       QueryHistoryTextEarlyTermination_StaleLastVisitFromImport) {
  ASSERT_TRUE(backend_.get());

  const base::Time now = base::Time::Now();
  const GURL stale_url("https://example.com/project-stale");

  // Seed `stale_url` with a very old `last_visit` so it sorts into the final
  // 250-ID exactness-check batch behind >250 newer URLs.
  const base::Time initial_stale_time = now - base::Hours(2);
  HistoryAddPageArgs initial_args;
  initial_args.url = stale_url;
  initial_args.time = initial_stale_time;
  initial_args.context_id = 1;
  initial_args.nav_entry_id = 1;
  initial_args.transition = ui::PAGE_TRANSITION_TYPED;
  backend_->AddPage(initial_args);

  constexpr int kOtherUrls = 260;
  for (int i = 0; i < kOtherUrls; ++i) {
    HistoryAddPageArgs args;
    args.url =
        GURL(base::StringPrintf("https://example.com/project-other-%d", i));
    args.time = now - base::Minutes(10) - base::Seconds(kOtherUrls - i);
    args.context_id = 1;
    args.nav_entry_id = i + 2;
    args.transition = ui::PAGE_TRANSITION_TYPED;
    backend_->AddPage(args);
  }

  // Import a newer visit for the existing `stale_url`. `AddPagesWithDetails()`
  // appends the visit without raising `urls.last_visit_time`.
  const base::Time imported_time = now - base::Minutes(1);
  URLRow imported_row(stale_url);
  imported_row.set_last_visit(imported_time);
  backend_->AddPagesWithDetails({imported_row}, SOURCE_FIREFOX_IMPORTED);

  URLRow stored_row;
  ASSERT_NE(0, backend_->db()->GetRowForURL(stale_url, &stored_row));
  ASSERT_EQ(initial_stale_time, stored_row.last_visit());

  QueryOptions options;
  options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  options.max_count = 3;

  QueryResults off_results;
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(kHistoryQueryTextEarlyTermination);
    off_results = backend_->QueryHistory(u"project", options);
  }

  QueryResults on_results;
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(kHistoryQueryTextEarlyTermination);
    on_results = backend_->QueryHistory(u"project", options);
  }

  ASSERT_EQ(3u, on_results.size());
  EXPECT_EQ(stale_url, on_results[0].url());
  EXPECT_EQ(imported_time, on_results[0].visit_time());
  EXPECT_TRUE(on_results.has_more_results());
  EXPECT_EQ(base::ToVector(off_results, &URLResult::visit_id),
            base::ToVector(on_results, &URLResult::visit_id));
}

TEST_F(HistoryBackendTest,
       QueryHistoryTextEarlyTermination_HasMoreResultsEdge) {
  ASSERT_TRUE(backend_.get());

  const base::Time now = base::Time::Now();

  // Two URLs with one visible visit each, filling `max_count = 2` with no
  // per-URL truncation.
  for (int i = 0; i < 2; ++i) {
    HistoryAddPageArgs args;
    args.url =
        GURL(base::StringPrintf("https://example.com/project-visible-%d", i));
    args.time = now - base::Minutes(i + 1);
    args.context_id = 1;
    args.nav_entry_id = i + 1;
    args.transition = ui::PAGE_TRANSITION_TYPED;
    backend_->AddPage(args);
  }

  // One older non-hidden URL whose only visit is non-visible.
  HistoryAddPageArgs subframe_args;
  subframe_args.url = GURL("https://example.com/project-subframe-old");
  subframe_args.time = now - base::Minutes(10);
  subframe_args.context_id = 1;
  subframe_args.nav_entry_id = 3;
  subframe_args.transition = ui::PAGE_TRANSITION_AUTO_SUBFRAME;
  subframe_args.hidden = false;
  backend_->AddPage(subframe_args);

  QueryOptions options;
  options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  options.max_count = 2;

  QueryResults off_results;
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(kHistoryQueryTextEarlyTermination);
    off_results = backend_->QueryHistory(u"project", options);
  }
  ASSERT_EQ(2u, off_results.size());
  EXPECT_FALSE(off_results.has_more_results());

  QueryResults on_results;
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(kHistoryQueryTextEarlyTermination);
    on_results = backend_->QueryHistory(u"project", options);
  }
  EXPECT_EQ(base::ToVector(off_results, &URLResult::visit_id),
            base::ToVector(on_results, &URLResult::visit_id));
  // Leaving the older zero-visible-visit URL unread conservatively reports
  // `has_more_results = true`; the continuation query then terminates cleanly.
  EXPECT_TRUE(on_results.has_more_results());

  options.end_time = on_results.back().visit_time();
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeature(kHistoryQueryTextEarlyTermination);
    QueryResults next_page = backend_->QueryHistory(u"project", options);
    EXPECT_TRUE(next_page.empty());
    EXPECT_FALSE(next_page.has_more_results());
  }
}

TEST_F(HistoryBackendTest, SetHasUrlKeyedImage) {
  ASSERT_TRUE(backend_.get());

  GURL url("http://pagewithvisit.com");
  ContextID context_id = 1;
  int nav_entry_id = 1;

  HistoryAddPageArgs request(url, base::Time::Now(), context_id, nav_entry_id,
                             /*local_navigation_id=*/std::nullopt, GURL(),
                             RedirectList(), ui::PAGE_TRANSITION_TYPED, false,
                             SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
                             false, true);
  backend_->AddPage(request);

  VisitVector visits;
  URLRow row;
  URLID id = backend_->db()->GetRowForURL(url, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  ASSERT_EQ(1U, visits.size());
  VisitID visit_id = visits[0].visit_id;

  backend_->SetHasUrlKeyedImageForVisit(visit_id, /*has_url_keyed_image=*/true);

  VisitContentAnnotations got_content_annotations;
  EXPECT_TRUE(backend_->db()->GetContentAnnotationsForVisit(
      visit_id, &got_content_annotations));

  EXPECT_EQ(VisitContentAnnotationFlag::kNone,
            got_content_annotations.annotation_flags);
  EXPECT_EQ(-1.0f, got_content_annotations.model_annotations.visibility_score);
  EXPECT_TRUE(got_content_annotations.model_annotations.categories.empty());
  EXPECT_EQ(
      -1, got_content_annotations.model_annotations.page_topics_model_version);
  EXPECT_TRUE(got_content_annotations.model_annotations.entities.empty());
  EXPECT_TRUE(got_content_annotations.related_searches.empty());
  EXPECT_TRUE(got_content_annotations.search_normalized_url.is_empty());
  EXPECT_TRUE(got_content_annotations.search_terms.empty());
  EXPECT_TRUE(got_content_annotations.alternative_title.empty());
  EXPECT_TRUE(got_content_annotations.has_url_keyed_image);

  // Now, delete the URL. Content Annotations should be deleted.
  backend_->DeleteURL(url);
  ASSERT_FALSE(backend_->db()->GetContentAnnotationsForVisit(
      visit_id, &got_content_annotations));
}

TEST_F(HistoryBackendTest, MixedContentAnnotationsRequestTypes) {
  ASSERT_TRUE(backend_.get());

  GURL url("http://pagewithvisit.com");
  ContextID context_id = 1;
  int nav_entry_id = 1;

  HistoryAddPageArgs request(url, base::Time::Now(), context_id, nav_entry_id,
                             /*local_navigation_id=*/std::nullopt, GURL(),
                             RedirectList(), ui::PAGE_TRANSITION_TYPED, false,
                             SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
                             false, true);
  backend_->AddPage(request);

  VisitVector visits;
  URLRow row;
  URLID id = backend_->db()->GetRowForURL(url, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  ASSERT_EQ(1U, visits.size());
  VisitID visit_id = visits[0].visit_id;

  VisitContentModelAnnotations model_annotations = {
      0.5f,
      {{/*id=*/"1", /*weight=*/1}, {/*id=*/"2", /*weight=*/1}},
      123,
      {{/*id=*/"entity1", /*weight=*/1}, {/*id=*/"entity2", /*weight=*/1}}};
  backend_->AddContentModelAnnotationsForVisit(visit_id, model_annotations);

  VisitContentAnnotations got_content_annotations;
  ASSERT_TRUE(backend_->db()->GetContentAnnotationsForVisit(
      visit_id, &got_content_annotations));

  EXPECT_EQ(0.5f, got_content_annotations.model_annotations.visibility_score);
  EXPECT_THAT(
      got_content_annotations.model_annotations.categories,
      ElementsAre(
          VisitContentModelAnnotations::Category(/*id=*/"1", /*weight=*/1),
          VisitContentModelAnnotations::Category(/*id=*/"2", /*weight=*/1)));
  EXPECT_EQ(
      123, got_content_annotations.model_annotations.page_topics_model_version);
  EXPECT_THAT(got_content_annotations.model_annotations.entities,
              ElementsAre(VisitContentModelAnnotations::Category(
                              /*id=*/"entity1", /*weight=*/1),
                          VisitContentModelAnnotations::Category(
                              /*id=*/"entity2", /*weight=*/1)));

  QueryOptions options;
  options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  QueryResults results = backend_->QueryHistory(/*text_query=*/{}, options);

  ASSERT_EQ(results.size(), 1u);
  EXPECT_EQ(
      0.5f,
      results[0].content_annotations().model_annotations.visibility_score);
  EXPECT_THAT(
      results[0].content_annotations().model_annotations.categories,
      ElementsAre(
          VisitContentModelAnnotations::Category(/*id=*/"1", /*weight=*/1),
          VisitContentModelAnnotations::Category(/*id=*/"2", /*weight=*/1)));
  EXPECT_EQ(123, results[0]
                     .content_annotations()
                     .model_annotations.page_topics_model_version);
  EXPECT_THAT(got_content_annotations.model_annotations.entities,
              ElementsAre(VisitContentModelAnnotations::Category(
                              /*id=*/"entity1", /*weight=*/1),
                          VisitContentModelAnnotations::Category(
                              /*id=*/"entity2", /*weight=*/1)));
}

class HistoryBackendQueryHistoryBasicTest
    : public HistoryBackendTest,
      public ::testing::WithParamInterface<bool> {
 public:
  HistoryBackendQueryHistoryBasicTest() {
    feature_list_.InitWithFeatureState(kHistoryQueryBatchedLookups,
                                       IsBatchedLookupsEnabled());
  }

  bool IsBatchedLookupsEnabled() const { return GetParam(); }

 private:
  base::test::ScopedFeatureList feature_list_;
};

TEST_P(HistoryBackendQueryHistoryBasicTest, QueryHistoryBasic_BatchedLookups) {
  ASSERT_TRUE(backend_.get());

  base::Time now = base::Time::Now();
  GURL url1("http://www.example.com/1");
  GURL url2("http://www.example.com/2");

  HistoryAddPageArgs request1(
      url1, now - base::Minutes(2), /*context_id=*/1, /*nav_entry_id=*/1,
      /*local_navigation_id=*/std::nullopt, GURL(), RedirectList(),
      ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(request1);

  HistoryAddPageArgs request2(
      url2, now - base::Minutes(1), /*context_id=*/1, /*nav_entry_id=*/2,
      /*local_navigation_id=*/std::nullopt, GURL(), RedirectList(),
      ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(request2);

  // Add a 2nd visit to url1 to verify URL deduplication across visits.
  HistoryAddPageArgs request3(url1, now, /*context_id=*/1, /*nav_entry_id=*/3,
                              /*local_navigation_id=*/std::nullopt, GURL(),
                              RedirectList(), ui::PAGE_TRANSITION_TYPED, false,
                              SOURCE_BROWSED,
                              VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(request3);

  // Retrieve visit IDs.
  URLRow row1;
  URLID id1 = backend_->db()->GetRowForURL(url1, &row1);
  VisitVector visits1;
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id1, &visits1));
  ASSERT_EQ(2u, visits1.size());

  URLRow row2;
  URLID id2 = backend_->db()->GetRowForURL(url2, &row2);
  VisitVector visits2;
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id2, &visits2));
  ASSERT_EQ(1u, visits2.size());

  // Attach content annotations to visit 1 of url1 and visit of url2, leaving
  // visit 2 of url1 empty.
  VisitContentAnnotations annot1;
  annot1.alternative_title = "Title for URL 1 Visit 1";
  annot1.search_terms = u"search terms 1";
  backend_->db()->AddContentAnnotationsForVisit(visits1[0].visit_id, annot1);

  VisitContentAnnotations annot2;
  annot2.alternative_title = "Title for URL 2";
  annot2.related_searches = {"related 1", "related 2"};
  backend_->db()->AddContentAnnotationsForVisit(visits2[0].visit_id, annot2);

  QueryOptions options;
  options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;

  base::HistogramTester histogram_tester;

  QueryResults results = backend_->QueryHistory(/*text_query=*/{}, options);

  ASSERT_EQ(3u, results.size());

  // Visits are returned in reverse-chronological order: visits1[1] (now),
  // visits2[0] (now - 1 min), visits1[0] (now - 2 min).
  EXPECT_EQ(url1, results[0].url());
  EXPECT_EQ(visits1[1].visit_id, results[0].visit_id());
  EXPECT_TRUE(results[0].content_annotations().alternative_title.empty());

  EXPECT_EQ(url2, results[1].url());
  EXPECT_EQ(visits2[0].visit_id, results[1].visit_id());
  EXPECT_EQ("Title for URL 2",
            results[1].content_annotations().alternative_title);
  EXPECT_THAT(results[1].content_annotations().related_searches,
              ElementsAre("related 1", "related 2"));

  EXPECT_EQ(url1, results[2].url());
  EXPECT_EQ(visits1[0].visit_id, results[2].visit_id());
  EXPECT_EQ("Title for URL 1 Visit 1",
            results[2].content_annotations().alternative_title);
  EXPECT_EQ(u"search terms 1", results[2].content_annotations().search_terms);

  histogram_tester.ExpectTotalCount("History.QueryHistoryBasic.Duration", 1);
  histogram_tester.ExpectUniqueSample("History.QueryHistoryBasic.ResultCount",
                                      3, 1);
}

TEST_P(HistoryBackendQueryHistoryBasicTest,
       QueryHistoryBasic_ExceedsBatchSize) {
  ASSERT_TRUE(backend_.get());

  base::Time now = base::Time::Now();
  constexpr size_t kNumVisits = 260;

  for (size_t i = 0; i < kNumVisits; ++i) {
    GURL url(base::StringPrintf("http://www.batched%zu.com", i));
    HistoryAddPageArgs request(
        url, now - base::Seconds(kNumVisits - i), /*context_id=*/1,
        /*nav_entry_id=*/static_cast<int>(i + 1),
        /*local_navigation_id=*/std::nullopt, GURL(), RedirectList(),
        ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
        VisitResponseCodeCategory::kNot404, false, true);
    backend_->AddPage(request);

    URLRow row;
    URLID id = backend_->db()->GetRowForURL(url, &row);
    VisitVector visits;
    ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
    ASSERT_FALSE(visits.empty());

    VisitContentAnnotations annot;
    annot.alternative_title = base::StringPrintf("Title %zu", i);
    backend_->db()->AddContentAnnotationsForVisit(visits[0].visit_id, annot);
  }

  QueryOptions options;
  options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  options.max_count = 300;

  base::HistogramTester histogram_tester;

  QueryResults results = backend_->QueryHistory(/*text_query=*/{}, options);

  ASSERT_EQ(kNumVisits, results.size());
  for (size_t i = 0; i < kNumVisits; ++i) {
    // Reverse chronological order: index 0 has i = 259, etc.
    size_t original_index = kNumVisits - 1 - i;
    EXPECT_EQ(
        GURL(base::StringPrintf("http://www.batched%zu.com", original_index)),
        results[i].url());
    EXPECT_EQ(base::StringPrintf("Title %zu", original_index),
              results[i].content_annotations().alternative_title);
  }

  histogram_tester.ExpectTotalCount("History.QueryHistoryBasic.Duration", 1);
  histogram_tester.ExpectUniqueSample("History.QueryHistoryBasic.ResultCount",
                                      kNumVisits, 1);
}

INSTANTIATE_TEST_SUITE_P(All,
                         HistoryBackendQueryHistoryBasicTest,
                         ::testing::Bool());

TEST_F(HistoryBackendTest, GetMostRecentVisits) {
  ASSERT_TRUE(backend_.get());

  GURL url1("http://www.cnn.com");
  std::vector<VisitInfo> visits1;
  visits1.emplace_back(base::Time::Now() - base::Days(5),
                       ui::PAGE_TRANSITION_LINK);
  visits1.emplace_back(base::Time::Now() - base::Days(1),
                       ui::PAGE_TRANSITION_LINK);
  visits1.emplace_back(base::Time::Now(), ui::PAGE_TRANSITION_LINK);

  // Clear all history.
  backend_->DeleteAllHistory();

  // Add the visits.
  AddVisits(url1, visits1, SOURCE_IE_IMPORTED);

  // Verify the visits were added with their sources.
  VisitVector visits;
  URLRow row;
  URLID id = backend_->db()->GetRowForURL(url1, &row);
  ASSERT_TRUE(backend_->db()->GetMostRecentVisitsForURL(
      id, 1, VisitQuery404sPolicy::kInclude404s, &visits));
  ASSERT_EQ(1U, visits.size());
  EXPECT_EQ(visits1[2].first, visits[0].visit_time);
}

TEST_F(HistoryBackendTest, RemoveVisitsTransitions) {
  ASSERT_TRUE(backend_.get());

  // Clear all history.
  backend_->DeleteAllHistory();

  GURL url1("http://www.cnn.com");
  VisitInfo typed_visit(base::Time::Now() - base::Days(6),
                        ui::PAGE_TRANSITION_TYPED);
  VisitInfo reload_visit(base::Time::Now() - base::Days(5),
                         ui::PAGE_TRANSITION_RELOAD);
  VisitInfo link_visit(base::Time::Now() - base::Days(4),
                       ui::PAGE_TRANSITION_LINK);
  std::vector<VisitInfo> visits_to_add;
  visits_to_add.push_back(typed_visit);
  visits_to_add.push_back(reload_visit);
  visits_to_add.push_back(link_visit);

  // Add the visits.
  AddVisits(url1, visits_to_add, SOURCE_SYNCED);

  // Verify that the various counts are what we expect.
  VisitVector visits;
  URLRow row;
  URLID id = backend_->db()->GetRowForURL(url1, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  ASSERT_EQ(3U, visits.size());
  ASSERT_EQ(1, row.typed_count());
  ASSERT_EQ(2, row.visit_count());

  // Now, delete the typed visit and verify that typed_count is updated.
  ASSERT_TRUE(backend_->RemoveVisits(VisitVector(1, visits[0]),
                                     DeletionInfo::Reason::kOther));
  id = backend_->db()->GetRowForURL(url1, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  ASSERT_EQ(2U, visits.size());
  ASSERT_EQ(0, row.typed_count());
  ASSERT_EQ(1, row.visit_count());

  // Delete the reload visit now and verify that none of the counts have
  // changed.
  ASSERT_TRUE(backend_->RemoveVisits(VisitVector(1, visits[0]),
                                     DeletionInfo::Reason::kOther));
  id = backend_->db()->GetRowForURL(url1, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  ASSERT_EQ(1U, visits.size());
  ASSERT_EQ(0, row.typed_count());
  ASSERT_EQ(1, row.visit_count());

  // Delete the last visit and verify that we delete the URL.
  ASSERT_TRUE(backend_->RemoveVisits(VisitVector(1, visits[0]),
                                     DeletionInfo::Reason::kOther));
  ASSERT_EQ(0, backend_->db()->GetRowForURL(url1, &row));

  // Ensure delete notifications were propagated with the correct reason.
  EXPECT_EQ(4u, urls_deleted_notifications().size());
  for (const DeletionInfo& info : urls_deleted_notifications()) {
    EXPECT_EQ(DeletionInfo::Reason::kOther, info.deletion_reason());
  }
}

TEST_F(HistoryBackendTest, RemoveVisitsSource) {
  ASSERT_TRUE(backend_.get());

  GURL url1("http://www.cnn.com");
  std::vector<VisitInfo> visits1, visits2;
  visits1.emplace_back(base::Time::Now() - base::Days(5),
                       ui::PAGE_TRANSITION_LINK);
  visits1.emplace_back(base::Time::Now(), ui::PAGE_TRANSITION_LINK);

  GURL url2("http://www.example.com");
  visits2.emplace_back(base::Time::Now() - base::Days(10),
                       ui::PAGE_TRANSITION_LINK);
  visits2.emplace_back(base::Time::Now(), ui::PAGE_TRANSITION_LINK);

  // Clear all history.
  backend_->DeleteAllHistory();

  // Add the visits.
  AddVisits(url1, visits1, SOURCE_IE_IMPORTED);
  AddVisits(url2, visits2, SOURCE_SYNCED);

  // Verify the visits of url1 were added.
  VisitVector visits;
  URLRow row;
  URLID id = backend_->db()->GetRowForURL(url1, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  ASSERT_EQ(2U, visits.size());
  // Remove these visits.
  ASSERT_TRUE(backend_->RemoveVisits(visits, DeletionInfo::Reason::kOther));

  // Ensure delete notifications were propagated with the correct reason.
  EXPECT_EQ(2u, urls_deleted_notifications().size());
  for (const DeletionInfo& info : urls_deleted_notifications()) {
    EXPECT_EQ(DeletionInfo::Reason::kOther, info.deletion_reason());
  }

  // Now check only url2's source in visit_source table.
  VisitSourceMap visit_sources;
  ASSERT_TRUE(backend_->GetVisitsSource(visits, &visit_sources));
  ASSERT_EQ(0U, visit_sources.size());
  id = backend_->db()->GetRowForURL(url2, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
  ASSERT_EQ(2U, visits.size());
  ASSERT_TRUE(backend_->GetVisitsSource(visits, &visit_sources));
  ASSERT_EQ(2U, visit_sources.size());
  for (int i = 0; i < 2; i++) {
    EXPECT_EQ(SOURCE_SYNCED, visit_sources[visits[i].visit_id]);
  }
}

// Test for migration of adding visit_source table.
TEST_F(HistoryBackendTest, MigrationVisitSource) {
  ASSERT_TRUE(backend_.get());
  backend_->Closing();
  backend_ = nullptr;

  base::FilePath old_history_path;
  ASSERT_TRUE(GetTestDataHistoryDir(&old_history_path));
  old_history_path = old_history_path.AppendASCII("HistoryNoSource");

  // Copy history database file to current directory so that it will be deleted
  // in Teardown.
  base::FilePath new_history_path(test_dir());
  base::DeletePathRecursively(new_history_path);
  base::CreateDirectory(new_history_path);
  base::FilePath new_history_file = new_history_path.Append(kHistoryFilename);
  ASSERT_TRUE(base::CopyFile(old_history_path, new_history_file));

  backend_ = base::MakeRefCounted<TestHistoryBackend>(
      std::make_unique<HistoryBackendTestDelegate>(this),
      history_client_.CreateBackendClient(),
      base::SingleThreadTaskRunner::GetCurrentDefault());
  backend_->Init(false, TestHistoryDatabaseParamsForPath(new_history_path));
  backend_->Closing();
  backend_ = nullptr;

  // Now the database should already be migrated.
  // Check version first.
  int cur_version = HistoryDatabase::GetCurrentVersion();
  sql::Database db(sql::test::kTestTag);
  ASSERT_TRUE(db.Open(new_history_file));
  sql::Statement s(
      db.GetUniqueStatement("SELECT value FROM meta WHERE key='version'"));
  ASSERT_TRUE(s.Step());
  int file_version = s.ColumnInt(0);
  EXPECT_EQ(cur_version, file_version);

  // Check visit_source table is created and empty.
  s.Assign(db.GetUniqueStatement(
      "SELECT name FROM sqlite_schema WHERE name='visit_source'"));
  ASSERT_TRUE(s.Step());
  s.Assign(db.GetUniqueStatement("SELECT * FROM visit_source LIMIT 10"));
  EXPECT_FALSE(s.Step());
}

// Test that `recent_redirects_` stores the full redirect chain in case of
// client redirects. In this case, a server-side redirect is followed by a
// client-side one.
TEST_F(HistoryBackendTest, RecentRedirectsForClientRedirects) {
  GURL server_redirect_url("http://google.com/a");
  GURL client_redirect_url("http://google.com/b");
  GURL landing_url("http://google.com/c");
  GURL clicked_url("http://google.com/d");

  // Page A is browsed by user and server redirects to B.
  HistoryAddPageArgs request(
      client_redirect_url, base::Time::Now(), 0, 0, std::nullopt, GURL(),
      /*redirects=*/{server_redirect_url, client_redirect_url},
      ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(request);

  // Client redirect to page C (non-user initiated).
  AddClientRedirect(client_redirect_url, landing_url, /*did_replace=*/true,
                    base::Time(), /*transition1=*/nullptr,
                    /*transition2=*/nullptr);

  EXPECT_THAT(
      backend_->recent_redirects_.Get(landing_url)->second,
      ElementsAre(server_redirect_url, client_redirect_url, landing_url));

  // Navigation to page D (user initiated).
  AddClientRedirect(landing_url, clicked_url, /*did_replace=*/false,
                    base::Time(), /*transition1=*/nullptr,
                    /*transition2=*/nullptr);

  EXPECT_THAT(backend_->recent_redirects_.Get(clicked_url)->second,
              ElementsAre(clicked_url));
}

// Test that adding a favicon for a new icon URL:
// - Sends a notification that the favicon for the page URL has changed.
// - Does not send a notification that the favicon for the icon URL has changed
//   as there are no other page URLs which use the icon URL.
TEST_F(HistoryBackendTest, FaviconChangedNotificationNewFavicon) {
  GURL page_url1("http://www.google.com/a");
  GURL icon_url1("http://www.google.com/favicon1.ico");
  GURL page_url2("http://www.google.com/b");
  GURL icon_url2("http://www.google.com/favicon2.ico");

  // SetFavicons()
  {
    std::vector<SkBitmap> bitmaps = {
        gfx::test::CreateBitmap(kSmallEdgeSize, SK_ColorBLUE)};
    backend_->SetFavicons({page_url1}, IconType::kFavicon, icon_url1, bitmaps);
    ASSERT_EQ(1u, favicon_changed_notifications_page_urls().size());
    EXPECT_EQ(page_url1, favicon_changed_notifications_page_urls()[0]);
    EXPECT_EQ(1u, favicon_changed_notifications_icon_urls().size());
    ClearBroadcastedNotifications();
  }

  // MergeFavicon()
  {
    std::vector<unsigned char> data;
    data.push_back('a');
    scoped_refptr<base::RefCountedBytes> bitmap_data(
        new base::RefCountedBytes(data));
    backend_->MergeFavicon(page_url2, icon_url2, IconType::kFavicon,
                           bitmap_data, kSmallSize);
    ASSERT_EQ(1u, favicon_changed_notifications_page_urls().size());
    EXPECT_EQ(page_url2, favicon_changed_notifications_page_urls()[0]);
    EXPECT_EQ(1u, favicon_changed_notifications_icon_urls().size());
  }
}

// Test that changing the favicon bitmap data for an icon URL:
// - Does not send a notification that the favicon for the page URL has changed.
// - Sends a notification that the favicon for the icon URL has changed (Several
//   page URLs may be mapped to the icon URL).
TEST_F(HistoryBackendTest, FaviconChangedNotificationBitmapDataChanged) {
  GURL page_url("http://www.google.com");
  GURL icon_url("http://www.google.com/favicon.ico");

  // Setup
  {
    std::vector<SkBitmap> bitmaps = {
        gfx::test::CreateBitmap(kSmallEdgeSize, SK_ColorBLUE)};
    backend_->SetFavicons({page_url}, IconType::kFavicon, icon_url, bitmaps);
    ClearBroadcastedNotifications();
  }

  // SetFavicons()
  {
    std::vector<SkBitmap> bitmaps = {
        gfx::test::CreateBitmap(kSmallEdgeSize, SK_ColorWHITE)};
    backend_->SetFavicons({page_url}, IconType::kFavicon, icon_url, bitmaps);
    EXPECT_EQ(0u, favicon_changed_notifications_page_urls().size());
    ASSERT_EQ(1u, favicon_changed_notifications_icon_urls().size());
    EXPECT_EQ(icon_url, favicon_changed_notifications_icon_urls()[0]);
    ClearBroadcastedNotifications();
  }

  // MergeFavicon()
  {
    std::vector<unsigned char> data;
    data.push_back('a');
    scoped_refptr<base::RefCountedBytes> bitmap_data(
        new base::RefCountedBytes(data));
    backend_->MergeFavicon(page_url, icon_url, IconType::kFavicon, bitmap_data,
                           kSmallSize);
    EXPECT_EQ(0u, favicon_changed_notifications_page_urls().size());
    ASSERT_EQ(1u, favicon_changed_notifications_icon_urls().size());
    EXPECT_EQ(icon_url, favicon_changed_notifications_icon_urls()[0]);
  }
}

// Test that changing the page URL -> icon URL mapping:
// - Sends a notification that the favicon for the page URL has changed.
// - Does not send a notification that the favicon for the icon URL has changed.
TEST_F(HistoryBackendTest, FaviconChangedNotificationIconMappingChanged) {
  GURL page_url1("http://www.google.com/a");
  GURL page_url2("http://www.google.com/b");
  GURL page_url3("http://www.google.com/c");
  GURL page_url4("http://www.google.com/d");
  GURL icon_url1("http://www.google.com/favicon1.ico");
  GURL icon_url2("http://www.google.com/favicon2.ico");

  SkBitmap bitmap = gfx::test::CreateBitmap(kSmallEdgeSize, SK_ColorBLUE);
  std::vector<SkBitmap> bitmaps = {bitmap};
  std::optional<std::vector<uint8_t>> png_bytes =
      gfx::PNGCodec::EncodeBGRASkBitmap(bitmap, /*discard_transparency=*/false);

  // Setup
  {
    backend_->SetFavicons({page_url1}, IconType::kFavicon, icon_url1, bitmaps);
    backend_->SetFavicons({page_url2}, IconType::kFavicon, icon_url2, bitmaps);

    // Map `page_url3` to `icon_url1` so that the test does not delete the
    // favicon at `icon_url1`.
    backend_->UpdateFaviconMappingsAndFetch({page_url3}, icon_url1,
                                            IconType::kFavicon,
                                            GetEdgeSizesSmallAndLarge());
    ClearBroadcastedNotifications();
  }

  // SetFavicons()
  backend_->SetFavicons({page_url1}, IconType::kFavicon, icon_url2, bitmaps);
  EXPECT_THAT(favicon_changed_notifications_page_urls(),
              ElementsAre(page_url1));
  EXPECT_EQ(0u, favicon_changed_notifications_icon_urls().size());
  ClearBroadcastedNotifications();

  // MergeFavicon()
  backend_->MergeFavicon(
      page_url1, icon_url1, IconType::kFavicon,
      new base::RefCountedBytes(std::move(png_bytes).value()), kSmallSize);
  EXPECT_THAT(favicon_changed_notifications_page_urls(),
              ElementsAre(page_url1));
  EXPECT_EQ(0u, favicon_changed_notifications_icon_urls().size());
  ClearBroadcastedNotifications();

  // UpdateFaviconMappingsAndFetch()
  {
    backend_->UpdateFaviconMappingsAndFetch({page_url1}, icon_url2,
                                            IconType::kFavicon,
                                            GetEdgeSizesSmallAndLarge());
    EXPECT_THAT(favicon_changed_notifications_page_urls(),
                ElementsAre(page_url1));
    EXPECT_EQ(0u, favicon_changed_notifications_icon_urls().size());
  }
}

// Test that changing the page URL -> icon URL mapping for multiple page URLs
// sends notifications that the favicon for each page URL has changed.
TEST_F(HistoryBackendTest,
       FaviconChangedNotificationIconMappingChangedForMultiplePages) {
  GURL page_url1("http://www.google.com/a");
  GURL page_url2("http://www.google.com/b");
  GURL page_url3("http://www.google.com/c");
  GURL page_url4("http://www.google.com/d");
  GURL icon_url("http://www.google.com/favicon.ico");

  SkBitmap bitmap = gfx::test::CreateBitmap(kSmallEdgeSize, SK_ColorBLUE);
  // Setup
  {
    std::vector<SkBitmap> bitmaps = {bitmap};
    backend_->SetFavicons({page_url4}, IconType::kFavicon, icon_url, bitmaps);
    ClearBroadcastedNotifications();
  }

  // UpdateFaviconMappingsAndFetch() for two page URLs.
  {
    backend_->UpdateFaviconMappingsAndFetch({page_url1, page_url2}, icon_url,
                                            IconType::kFavicon,
                                            GetEdgeSizesSmallAndLarge());
    EXPECT_THAT(favicon_changed_notifications_page_urls(),
                ElementsAre(page_url1, page_url2));
    ClearBroadcastedNotifications();
  }

  // UpdateFaviconMappingsAndFetch() for two page URLs, but only one needs an
  // update.
  {
    backend_->UpdateFaviconMappingsAndFetch({page_url3, page_url4}, icon_url,
                                            IconType::kFavicon,
                                            GetEdgeSizesSmallAndLarge());
    EXPECT_THAT(favicon_changed_notifications_page_urls(),
                ElementsAre(page_url3));
  }
}

// Test that changing both:
// - The page URL -> icon URL mapping
// - The favicon's bitmap data
// sends notifications that the favicon data for both the page URL and the icon
// URL have changed.
TEST_F(HistoryBackendTest,
       FaviconChangedNotificationIconMappingAndBitmapDataChanged) {
  GURL page_url1("http://www.google.com/a");
  GURL page_url2("http://www.google.com/b");
  GURL page_url3("http://www.google.com/c");
  GURL icon_url1("http://www.google.com/favicon1.ico");
  GURL icon_url2("http://www.google.com/favicon2.ico");

  // Setup
  {
    std::vector<SkBitmap> bitmaps = {
        gfx::test::CreateBitmap(kSmallEdgeSize, SK_ColorBLUE)};
    backend_->SetFavicons({page_url1}, IconType::kFavicon, icon_url1, bitmaps);
    backend_->SetFavicons({page_url2}, IconType::kFavicon, icon_url2, bitmaps);

    // Map `page_url3` to `icon_url1` so that the test does not delete the
    // favicon at `icon_url1`.
    backend_->UpdateFaviconMappingsAndFetch({page_url3}, icon_url1,
                                            IconType::kFavicon,
                                            GetEdgeSizesSmallAndLarge());
    ClearBroadcastedNotifications();
  }

  // SetFavicons()
  {
    std::vector<SkBitmap> bitmaps = {
        gfx::test::CreateBitmap(kSmallEdgeSize, SK_ColorWHITE)};
    backend_->SetFavicons({page_url1}, IconType::kFavicon, icon_url2, bitmaps);
    ASSERT_EQ(1u, favicon_changed_notifications_page_urls().size());
    EXPECT_EQ(page_url1, favicon_changed_notifications_page_urls()[0]);
    ASSERT_EQ(1u, favicon_changed_notifications_icon_urls().size());
    EXPECT_EQ(icon_url2, favicon_changed_notifications_icon_urls()[0]);
    ClearBroadcastedNotifications();
  }

  // MergeFavicon()
  {
    std::vector<unsigned char> data;
    data.push_back('a');
    scoped_refptr<base::RefCountedBytes> bitmap_data(
        new base::RefCountedBytes(data));
    backend_->MergeFavicon(page_url1, icon_url1, IconType::kFavicon,
                           bitmap_data, kSmallSize);
    ASSERT_EQ(1u, favicon_changed_notifications_page_urls().size());
    EXPECT_EQ(page_url1, favicon_changed_notifications_page_urls()[0]);
    ASSERT_EQ(1u, favicon_changed_notifications_icon_urls().size());
    EXPECT_EQ(icon_url1, favicon_changed_notifications_icon_urls()[0]);
  }
}

// Test that if MergeFavicon() copies favicon bitmaps from one favicon to
// another that a notification is sent that the favicon at the destination
// icon URL has changed.
TEST_F(HistoryBackendTest, FaviconChangedNotificationsMergeCopy) {
  GURL page_url1("http://www.google.com/a");
  GURL icon_url1("http://www.google.com/favicon1.ico");
  GURL page_url2("http://www.google.com/b");
  GURL icon_url2("http://www.google.com/favicon2.ico");
  std::vector<unsigned char> png_bytes1;
  png_bytes1.push_back('a');
  std::vector<unsigned char> png_bytes2;
  png_bytes2.push_back('b');

  // Setup
  backend_->MergeFavicon(page_url1, icon_url1, IconType::kFavicon,
                         new base::RefCountedBytes(png_bytes1), kSmallSize);
  backend_->MergeFavicon(page_url2, icon_url2, IconType::kFavicon,
                         new base::RefCountedBytes(png_bytes2), kSmallSize);
  backend_->MergeFavicon(page_url2, icon_url2, IconType::kFavicon,
                         new base::RefCountedBytes(png_bytes2), kLargeSize);
  ClearBroadcastedNotifications();

  // Calling MergeFavicon() with `page_url2`, `icon_url1`, `png_bytes1` and
  // `kSmallSize` should cause the large favicon bitmap from `icon_url2` to
  // be copied to `icon_url1`.
  backend_->MergeFavicon(page_url2, icon_url1, IconType::kFavicon,
                         new base::RefCountedBytes(png_bytes1), kSmallSize);

  ASSERT_EQ(1u, favicon_changed_notifications_page_urls().size());
  EXPECT_EQ(page_url2, favicon_changed_notifications_page_urls()[0]);

  // A favicon bitmap was copied to the favicon at `icon_url1`. A notification
  // that the favicon at `icon_url1` has changed should be sent.
  ASSERT_EQ(1u, favicon_changed_notifications_icon_urls().size());
  EXPECT_EQ(icon_url1, favicon_changed_notifications_icon_urls()[0]);
}

// Test that no notifications are broadcast if calling SetFavicons() /
// MergeFavicon() / UpdateFaviconMappingsAndFetch() did not alter the Favicon
// database data (with the exception of the "last updated time").
TEST_F(HistoryBackendTest, NoFaviconChangedNotifications) {
  GURL page_url("http://www.google.com");
  GURL icon_url("http://www.google.com/favicon.ico");

  SkBitmap bitmap = gfx::test::CreateBitmap(kSmallEdgeSize, SK_ColorBLUE);
  std::vector<SkBitmap> bitmaps = {bitmap};
  std::optional<std::vector<uint8_t>> png_bytes =
      gfx::PNGCodec::EncodeBGRASkBitmap(bitmap, /*discard_transparency=*/false);

  // Setup
  backend_->SetFavicons({page_url}, IconType::kFavicon, icon_url, bitmaps);
  ClearBroadcastedNotifications();

  // SetFavicons()
  backend_->SetFavicons({page_url}, IconType::kFavicon, icon_url, bitmaps);

  // MergeFavicon()
  backend_->MergeFavicon(
      page_url, icon_url, IconType::kFavicon,
      new base::RefCountedBytes(std::move(png_bytes).value()), kSmallSize);

  // UpdateFaviconMappingsAndFetch()
  {
    backend_->UpdateFaviconMappingsAndFetch(
        {page_url}, icon_url, IconType::kFavicon, GetEdgeSizesSmallAndLarge());
  }

  EXPECT_EQ(0u, favicon_changed_notifications_page_urls().size());
  EXPECT_EQ(0u, favicon_changed_notifications_icon_urls().size());
}

// Test that CloneFaviconMappingsForPages() propagates favicon mappings to the
// provided pages and their redirects.
TEST_F(HistoryBackendTest, CloneFaviconMappingsForPages) {
  const GURL landing_page_url1("http://www.google.com/landing");
  const GURL landing_page_url2("http://www.google.ca/landing");
  const GURL redirecting_page_url1("http://www.google.com/redirect");
  const GURL redirecting_page_url2("http://www.google.ca/redirect");
  const GURL icon_url("http://www.google.com/icon.png");

  // Setup
  {
    // A mapping exists for `landing_page_url1`.
    backend_->SetFavicons(
        {landing_page_url1}, IconType::kFavicon, icon_url,
        {gfx::test::CreateBitmap(kSmallEdgeSize, SK_ColorBLUE)});

    // Init recent_redirects_.
    backend_->recent_redirects_.Put(
        landing_page_url1,
        RedirectList{redirecting_page_url1, landing_page_url1});
    backend_->recent_redirects_.Put(
        landing_page_url2,
        RedirectList{redirecting_page_url2, landing_page_url2});
    ClearBroadcastedNotifications();
  }

  backend_->CloneFaviconMappingsForPages(
      landing_page_url1, {IconType::kFavicon},
      {landing_page_url1, landing_page_url2});

  EXPECT_THAT(favicon_changed_notifications_page_urls(),
              UnorderedElementsAre(redirecting_page_url1, landing_page_url2,
                                   redirecting_page_url2));

  EXPECT_EQ(1U, GetIconMappingsForPageURL(redirecting_page_url1).size());
  EXPECT_EQ(1U, GetIconMappingsForPageURL(landing_page_url2).size());
  EXPECT_EQ(1U, GetIconMappingsForPageURL(redirecting_page_url2).size());
}

// Check that UpdateFaviconMappingsAndFetch() call back to the UI when there is
// no valid favicon database.
TEST_F(HistoryBackendTest, UpdateFaviconMappingsAndFetchNoDB) {
  backend_->expirer_.SetDatabases(/*main_db=*/nullptr, /*favicon_db=*/nullptr);
  // Make the favicon database invalid.
  backend_->favicon_backend_.reset();

  std::vector<favicon_base::FaviconRawBitmapResult> bitmap_results =
      backend_->UpdateFaviconMappingsAndFetch(
          {GURL()}, GURL(), IconType::kFavicon, GetEdgeSizesSmallAndLarge());

  EXPECT_TRUE(bitmap_results.empty());
}

TEST_F(HistoryBackendTest, GetCountsAndLastVisitForOrigins) {
  base::Time now = base::Time::Now();
  base::Time tomorrow = now + base::Days(1);
  base::Time yesterday = now - base::Days(1);
  base::Time last_week = now - base::Days(7);

  backend_->AddPageVisit(
      GURL("http://cnn.com/intl"), yesterday, /*referring_visit=*/0,
      /*external_referrer_url=*/GURL(), ui::PAGE_TRANSITION_LINK, false,
      SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false, false, true);
  backend_->AddPageVisit(
      GURL("http://cnn.com/us"), last_week, /*referring_visit=*/0,
      /*external_referrer_url=*/GURL(), ui::PAGE_TRANSITION_LINK, false,
      SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false, false, true);
  backend_->AddPageVisit(
      GURL("http://cnn.com/ny"), now, /*referring_visit=*/0,
      /*external_referrer_url=*/GURL(), ui::PAGE_TRANSITION_LINK, false,
      SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false, false, true);
  backend_->AddPageVisit(
      GURL("https://cnn.com/intl"), yesterday, /*referring_visit=*/0,
      /*external_referrer_url=*/GURL(), ui::PAGE_TRANSITION_LINK, false,
      SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false, false, true);
  backend_->AddPageVisit(
      GURL("http://cnn.com:8080/path"), yesterday, /*referring_visit=*/0,
      /*external_referrer_url=*/GURL(), ui::PAGE_TRANSITION_LINK, false,
      SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false, false, true);
  backend_->AddPageVisit(
      GURL("http://dogtopia.com/pups?q=poods"), now, /*referring_visit=*/0,
      /*external_referrer_url=*/GURL(), ui::PAGE_TRANSITION_LINK, false,
      SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false, false, true);

  std::set<GURL> origins;
  origins.insert(GURL("http://cnn.com/"));
  EXPECT_THAT(backend_->GetCountsAndLastVisitForOrigins(origins),
              ElementsAre(std::make_pair(GURL("http://cnn.com/"),
                                         std::make_pair(3, now))));

  origins.insert(GURL("http://dogtopia.com/"));
  origins.insert(GURL("http://cnn.com:8080/"));
  origins.insert(GURL("https://cnn.com/"));
  origins.insert(GURL("http://notpresent.com/"));
  backend_->AddPageVisit(
      GURL("http://cnn.com/"), tomorrow, /*referring_visit=*/0,
      /*external_referrer_url=*/GURL(), ui::PAGE_TRANSITION_LINK, false,
      SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false, false, true);

  EXPECT_THAT(
      backend_->GetCountsAndLastVisitForOrigins(origins),
      ElementsAre(
          std::make_pair(GURL("http://cnn.com/"), std::make_pair(4, tomorrow)),
          std::make_pair(GURL("http://cnn.com:8080/"),
                         std::make_pair(1, yesterday)),
          std::make_pair(GURL("http://dogtopia.com/"), std::make_pair(1, now)),
          std::make_pair(GURL("http://notpresent.com/"),
                         std::make_pair(0, base::Time())),
          std::make_pair(GURL("https://cnn.com/"),
                         std::make_pair(1, yesterday))));
}

TEST_F(HistoryBackendTest, UpdateVisitDuration) {
  // This unit test will test adding and deleting visit details information.
  ASSERT_TRUE(backend_.get());

  GURL url1("http://www.cnn.com");
  std::vector<VisitInfo> visit_info1, visit_info2;
  base::Time start_ts = base::Time::Now() - base::Days(5);
  base::Time end_ts = start_ts + base::Days(2);
  visit_info1.emplace_back(start_ts, ui::PAGE_TRANSITION_LINK);

  GURL url2("http://www.example.com");
  visit_info2.emplace_back(base::Time::Now() - base::Days(10),
                           ui::PAGE_TRANSITION_LINK);

  // Clear all history.
  backend_->DeleteAllHistory();

  // Add the visits.
  AddVisits(url1, visit_info1, SOURCE_BROWSED);
  AddVisits(url2, visit_info2, SOURCE_BROWSED);

  // Verify the entries for both visits were added in visit_details.
  VisitVector visits1, visits2;
  URLRow row;
  URLID url_id1 = backend_->db()->GetRowForURL(url1, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(url_id1, &visits1));
  ASSERT_EQ(1U, visits1.size());
  EXPECT_EQ(0, visits1[0].visit_duration.ToInternalValue());

  URLID url_id2 = backend_->db()->GetRowForURL(url2, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(url_id2, &visits2));
  ASSERT_EQ(1U, visits2.size());
  EXPECT_EQ(0, visits2[0].visit_duration.ToInternalValue());

  // Update the visit to cnn.com.
  backend_->UpdateVisitDuration(visits1[0].visit_id, end_ts);

  // Check the duration for visiting cnn.com was correctly updated.
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(url_id1, &visits1));
  ASSERT_EQ(1U, visits1.size());
  base::TimeDelta expected_duration = end_ts - start_ts;
  EXPECT_EQ(expected_duration.ToInternalValue(),
            visits1[0].visit_duration.ToInternalValue());

  // Remove the visit to cnn.com.
  ASSERT_TRUE(backend_->RemoveVisits(visits1, DeletionInfo::Reason::kOther));
}

TEST_F(HistoryBackendTest, MarkVisitAsKnownToSync) {
  // This unit test will test adding and deleting visit details information.
  ASSERT_TRUE(backend_.get());

  GURL url1("http://www.cnn.com");
  std::vector<VisitInfo> visit_info1;
  base::Time start_ts = base::Time::Now() - base::Days(5);
  visit_info1.emplace_back(start_ts, ui::PAGE_TRANSITION_LINK);

  // Add the visit and verify it doesn't start as being known to sync.
  AddVisits(url1, visit_info1, SOURCE_BROWSED);
  VisitVector visits1;
  URLRow row;
  URLID url_id1 = backend_->db()->GetRowForURL(url1, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(url_id1, &visits1));
  ASSERT_EQ(1U, visits1.size());
  EXPECT_FALSE(visits1[0].is_known_to_sync);

  // Mark that visit as being known to sync, and read it back.
  backend_->MarkVisitAsKnownToSync(visits1[0].visit_id);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(url_id1, &visits1));
  ASSERT_EQ(1U, visits1.size());
  EXPECT_TRUE(visits1[0].is_known_to_sync);
}

// Test for migration of adding visit_duration column.
TEST_F(HistoryBackendTest, MigrationVisitDuration) {
  ASSERT_TRUE(backend_.get());
  backend_->Closing();
  backend_ = nullptr;

  base::FilePath old_history_path, old_history;
  ASSERT_TRUE(GetTestDataHistoryDir(&old_history_path));
  old_history = old_history_path.AppendASCII("HistoryNoDuration");

  // Copy history database file to current directory so that it will be deleted
  // in Teardown.
  base::FilePath new_history_path(test_dir());
  base::DeletePathRecursively(new_history_path);
  base::CreateDirectory(new_history_path);
  base::FilePath new_history_file = new_history_path.Append(kHistoryFilename);
  ASSERT_TRUE(base::CopyFile(old_history, new_history_file));

  backend_ = base::MakeRefCounted<TestHistoryBackend>(
      std::make_unique<HistoryBackendTestDelegate>(this),
      history_client_.CreateBackendClient(),
      base::SingleThreadTaskRunner::GetCurrentDefault());
  backend_->Init(false, TestHistoryDatabaseParamsForPath(new_history_path));
  backend_->Closing();
  backend_ = nullptr;

  // Now the history database should already be migrated.

  // Check version in history database first.
  int cur_version = HistoryDatabase::GetCurrentVersion();
  sql::Database db(sql::test::kTestTag);
  ASSERT_TRUE(db.Open(new_history_file));
  sql::Statement s(
      db.GetUniqueStatement("SELECT value FROM meta WHERE key = 'version'"));
  ASSERT_TRUE(s.Step());
  int file_version = s.ColumnInt(0);
  EXPECT_EQ(cur_version, file_version);

  // Check visit_duration column in visits table is created and set to 0.
  s.Assign(db.GetUniqueStatement("SELECT visit_duration FROM visits LIMIT 1"));
  ASSERT_TRUE(s.Step());
  EXPECT_EQ(0, s.ColumnInt(0));
}

TEST_F(HistoryBackendTest, AddPageNoVisitForBookmark) {
  ASSERT_TRUE(backend_.get());

  GURL url("http://www.google.com");
  std::u16string title(u"Bookmark title");
  backend_->AddPageNoVisitForBookmark(url, title);

  URLRow row;
  backend_->GetURL(url, &row);
  EXPECT_EQ(url, row.url());
  EXPECT_EQ(title, row.title());
  EXPECT_EQ(0, row.visit_count());

  backend_->DeleteURL(url);
  backend_->AddPageNoVisitForBookmark(url, std::u16string());
  backend_->GetURL(url, &row);
  EXPECT_EQ(url, row.url());
  EXPECT_EQ(base::UTF8ToUTF16(url.spec()), row.title());
  EXPECT_EQ(0, row.visit_count());
}

TEST_F(HistoryBackendTest, ExpireHistoryForTimes) {
  ASSERT_TRUE(backend_.get());

  // Make 10 visits, each 1µs apart. All visits have a response code of 200,
  // except for the one at index 5, which has a response code of 404.
  std::array<HistoryAddPageArgs, 10> args;
  for (size_t i = 0; i < std::size(args); ++i) {
    args[i].url =
        GURL("http://example" + std::string((i % 2 == 0 ? ".com" : ".net")));
    args[i].time = base::Time() + base::Microseconds(i);
    args[i].context_annotations = {.response_code = (i == 5 ? 404 : 200)};
    backend_->AddPage(args[i]);
  }

  URLRow row;
  for (auto& arg : args) {
    EXPECT_TRUE(backend_->GetURL(arg.url, &row));
  }

  std::set<base::Time> times;
  times.insert(args[5].time);
  // Invalid time (outside range), should have no effect.
  times.insert(base::Time() + base::Microseconds(10));
  backend_->ExpireHistoryForTimes(times, base::Time() + base::Microseconds(2),
                                  base::Time() + base::Microseconds(8));

  // Visits to http://example.com are untouched.
  VisitVector visit_vector;
  EXPECT_TRUE(backend_->db_->GetMostRecentVisitsForURL(
      backend_->db_->GetRowForURL(GURL("http://example.com"), nullptr),
      kMaxVisitsToQuery, VisitQuery404sPolicy::kInclude404s, &visit_vector));
  ASSERT_EQ(5u, visit_vector.size());
  EXPECT_EQ(base::Time() + base::Microseconds(8), visit_vector[0].visit_time);
  EXPECT_EQ(base::Time() + base::Microseconds(6), visit_vector[1].visit_time);
  EXPECT_EQ(base::Time() + base::Microseconds(4), visit_vector[2].visit_time);
  EXPECT_EQ(base::Time() + base::Microseconds(2), visit_vector[3].visit_time);
  EXPECT_EQ(base::Time(), visit_vector[4].visit_time);

  // Visits to http://example.net between [2,8] are removed, including the 404
  // visit at index 5.
  visit_vector.clear();
  EXPECT_TRUE(backend_->db_->GetMostRecentVisitsForURL(
      backend_->db_->GetRowForURL(GURL("http://example.net"), nullptr),
      kMaxVisitsToQuery, VisitQuery404sPolicy::kInclude404s, &visit_vector));
  ASSERT_EQ(2u, visit_vector.size());
  EXPECT_EQ(base::Time() + base::Microseconds(9), visit_vector[0].visit_time);
  EXPECT_EQ(base::Time() + base::Microseconds(1), visit_vector[1].visit_time);
}

TEST_F(HistoryBackendTest, ExpireHistory) {
  ASSERT_TRUE(backend_.get());
  // Since history operations are dependent on the local timezone, make all
  // entries relative to a fixed, local reference time.
  base::Time reference_time =
      base::Time::UnixEpoch().LocalMidnight() + base::Hours(12);

  // Insert 4 entries into the database.
  std::array<HistoryAddPageArgs, 4> args;
  for (size_t i = 0; i < std::size(args); ++i) {
    args[i].url = GURL("http://example" + base::NumberToString(i) + ".com");
    args[i].time = reference_time + base::Days(i);
    backend_->AddPage(args[i]);
  }

  std::array<URLRow, 4> url_rows;
  for (unsigned int i = 0; i < std::size(args); ++i) {
    ASSERT_TRUE(backend_->GetURL(args[i].url, &url_rows[i]));
  }

  std::vector<ExpireHistoryArgs> expire_list;
  VisitVector visits;

  // Passing an empty map should be a no-op.
  backend_->ExpireHistory(expire_list);
  backend_->db()->GetAllVisitsInRange(base::Time(), base::Time(),
                                      kNoAppIdFilter, 0, &visits);
  EXPECT_EQ(4U, visits.size());

  // Trying to delete an unknown URL with the time of the first visit should
  // also be a no-op.
  expire_list.resize(expire_list.size() + 1);
  expire_list[0].SetTimeRangeForOneDay(args[0].time);
  expire_list[0].urls.insert(GURL("http://google.does-not-exist"));
  backend_->ExpireHistory(expire_list);
  backend_->db()->GetAllVisitsInRange(base::Time(), base::Time(),
                                      kNoAppIdFilter, 0, &visits);
  EXPECT_EQ(4U, visits.size());

  // Now add the first URL with the same time -- it should get deleted.
  expire_list.back().urls.insert(url_rows[0].url());
  backend_->ExpireHistory(expire_list);

  backend_->db()->GetAllVisitsInRange(base::Time(), base::Time(),
                                      kNoAppIdFilter, 0, &visits);
  ASSERT_EQ(3U, visits.size());
  EXPECT_EQ(visits[0].url_id, url_rows[1].id());
  EXPECT_EQ(visits[1].url_id, url_rows[2].id());
  EXPECT_EQ(visits[2].url_id, url_rows[3].id());

  // Now delete the rest of the visits in one call.
  for (unsigned int i = 1; i < std::size(args); ++i) {
    expire_list.resize(expire_list.size() + 1);
    expire_list[i].SetTimeRangeForOneDay(args[i].time);
    expire_list[i].urls.insert(args[i].url);
  }
  backend_->ExpireHistory(expire_list);

  backend_->db()->GetAllVisitsInRange(base::Time(), base::Time(),
                                      kNoAppIdFilter, 0, &visits);
  ASSERT_EQ(0U, visits.size());
}

TEST_F(HistoryBackendTest, DeleteMatchingUrlsForKeyword) {
  // Set up urls and keyword_search_terms
  GURL url1("https://www.bing.com/?q=bar");
  URLRow url_info1(url1);
  url_info1.set_visit_count(0);
  url_info1.set_typed_count(0);
  url_info1.set_last_visit(base::Time());
  url_info1.set_hidden(false);
  const URLID url1_id = backend_->db()->AddURL(url_info1);
  EXPECT_NE(0, url1_id);

  KeywordID keyword_id(1);
  std::u16string keyword = u"bar";
  ASSERT_TRUE(backend_->db()->SetKeywordSearchTermsForURL(url1_id, keyword_id,
                                                          keyword));

  GURL url2("https://www.google.com/?q=bar");
  URLRow url_info2(url2);
  url_info2.set_visit_count(0);
  url_info2.set_typed_count(0);
  url_info2.set_last_visit(base::Time());
  url_info2.set_hidden(false);
  const URLID url2_id = backend_->db()->AddURL(url_info2);
  EXPECT_NE(0, url2_id);

  KeywordID keyword_id2(2);
  ASSERT_TRUE(backend_->db()->SetKeywordSearchTermsForURL(url2_id, keyword_id2,
                                                          keyword));

  // Add another visit to the same URL
  URLRow url_info3(url2);
  url_info3.set_visit_count(0);
  url_info3.set_typed_count(0);
  url_info3.set_last_visit(base::Time());
  url_info3.set_hidden(false);
  const URLID url3_id = backend_->db()->AddURL(url_info3);
  EXPECT_NE(0, url3_id);
  ASSERT_TRUE(backend_->db()->SetKeywordSearchTermsForURL(url3_id, keyword_id2,
                                                          keyword));

  // Add a case and whitespace variant of the term, which autocomplete shows as
  // the same suggestion.
  const URLID url4_id =
      backend_->db()->AddURL(URLRow(GURL("https://www.google.com/?q=BAR+")));
  EXPECT_NE(0, url4_id);
  ASSERT_TRUE(backend_->db()->SetKeywordSearchTermsForURL(url4_id, keyword_id2,
                                                          u" BAR  "));

  // Add a different term for the same keyword.
  const URLID url5_id =
      backend_->db()->AddURL(URLRow(GURL("https://www.google.com/?q=bar+baz")));
  EXPECT_NE(0, url5_id);
  ASSERT_TRUE(backend_->db()->SetKeywordSearchTermsForURL(url5_id, keyword_id2,
                                                          u"bar baz"));

  // Test that deletion works correctly
  backend_->DeleteMatchingURLsForKeyword(keyword_id2, u"Bar");

  // Test that rows 2, 3 and 4 are deleted, while 1 and 5 are intact
  URLRow row;
  EXPECT_TRUE(backend_->db()->GetURLRow(url1_id, &row));
  EXPECT_EQ(url1.spec(), row.url().spec());
  EXPECT_FALSE(backend_->db()->GetURLRow(url2_id, &row));
  EXPECT_FALSE(backend_->db()->GetURLRow(url3_id, &row));
  EXPECT_FALSE(backend_->db()->GetURLRow(url4_id, &row));
  EXPECT_TRUE(backend_->db()->GetURLRow(url5_id, &row));

  // Test that corresponding keyword search terms are deleted for rows 2, 3 and
  // 4, but not for rows 1 and 5
  EXPECT_TRUE(backend_->db()->GetKeywordSearchTermRow(url1_id, nullptr));
  EXPECT_FALSE(backend_->db()->GetKeywordSearchTermRow(url2_id, nullptr));
  EXPECT_FALSE(backend_->db()->GetKeywordSearchTermRow(url3_id, nullptr));
  EXPECT_FALSE(backend_->db()->GetKeywordSearchTermRow(url4_id, nullptr));
  EXPECT_TRUE(backend_->db()->GetKeywordSearchTermRow(url5_id, nullptr));
}

// Tests that calling DatabaseErrorCallback doesn't cause crash. (Regression
// test for https://crbug.com/796138)
TEST_F(HistoryBackendTest, DatabaseError) {
  base::HistogramTester histogram_tester;

  backend_->DatabaseErrorCallback(
      static_cast<int>(sql::SqliteResultCode::kCorrupt), nullptr);
  // Run loop to let any posted callbacks run before TearDown().
  base::RunLoop().RunUntilIdle();

  histogram_tester.ExpectUniqueSample(
      "History.DatabaseSqliteError",
      static_cast<int>(sql::SqliteLoggedResultCode::kCorrupt), 1);
}

// Tests that calling DatabaseErrorCallback results in killing the database and
// notifying the TypedURLSyncBridge at the same time so that no further
// notification from the backend can lead to the bridge. (Regression test for
// https://crbug.com/853395)
TEST_F(HistoryBackendTest, DatabaseErrorSynchronouslyKillAndNotifyBridge) {
  // Notify the backend that a database error occurred.
  backend_->DatabaseErrorCallback(
      static_cast<int>(sql::SqliteResultCode::kCorrupt), nullptr);
  // In-between (before the posted task finishes), we can again delete all
  // history.
  backend_->ExpireHistoryBetween(/*restrict_urls=*/std::set<GURL>(),
                                 /*restrict_app_id=*/kNoAppIdFilter,
                                 /*begin_time=*/base::Time(),
                                 /*end_time=*/base::Time::Max(),
                                 /*user_initiated*/ true);

  // Run loop to let the posted task to kill the DB run.
  base::RunLoop().RunUntilIdle();
  // After DB is destroyed, we can again try to delete all history (with no
  // effect but it should not crash).
  backend_->ExpireHistoryBetween(/*restrict_urls=*/std::set<GURL>(),
                                 /*restrict_app_id=*/kNoAppIdFilter,
                                 /*begin_time=*/base::Time(),
                                 /*end_time=*/base::Time::Max(),
                                 /*user_initiated*/ true);
}

// Tests for https://crbug.com/420369590.
TEST_F(HistoryBackendTest, DatabaseErrorOnClosedDatabase) {
  // Clear the pending transaction to avoid DCHECKs to trigger. This is required
  // since we are closing the raw sqlite database.
  backend_->singleton_transaction_.reset();

  // Close the database. This is simulating a case where the open failed but
  // the database is not poisoned.
  backend_->db()->GetDBForTesting().Close();

  // Retrieve the error diagnostic information.
  std::string result = backend_->db()->GetDiagnosticInfo(
      static_cast<int>(sql::SqliteResultCode::kCorrupt), nullptr, nullptr);
  EXPECT_EQ(result, "Database is not opened.");
}

// Tests that a typed navigation which results in a redirect from HTTP to HTTPS
// will cause the HTTPS URL to accrue the typed count, and the HTTP URL to not.
TEST_F(HistoryBackendTest, RedirectScoring) {
  // Non-typed navigations should not increase the count for either.
  const char* redirect1[] = {"http://foo1.com/page1.html",
                             "https://foo1.com/page1.html", nullptr};
  AddRedirectChainWithTransitionAndTime(redirect1, 0, ui::PAGE_TRANSITION_LINK,
                                        base::Time::Now());
  URLRow url_row;
  ASSERT_TRUE(backend_->GetURL(GURL("http://foo1.com/page1.html"), &url_row));
  EXPECT_EQ(0, url_row.typed_count());
  ASSERT_TRUE(backend_->GetURL(GURL("https://foo1.com/page1.html"), &url_row));
  EXPECT_EQ(0, url_row.typed_count());

  // Typed navigation with a redirect from HTTP to HTTPS should count for the
  // HTTPS URL.
  AddRedirectChainWithTransitionAndTime(redirect1, 1, ui::PAGE_TRANSITION_TYPED,
                                        base::Time::Now());
  ASSERT_TRUE(backend_->GetURL(GURL("http://foo1.com/page1.html"), &url_row));
  EXPECT_EQ(0, url_row.typed_count());
  ASSERT_TRUE(backend_->GetURL(GURL("https://foo1.com/page1.html"), &url_row));
  EXPECT_EQ(1, url_row.typed_count());

  // The HTTPS URL should accrue the typed count, even if it adds a trivial
  // subdomain.
  const char* redirect2[] = {"http://foo2.com", "https://www.foo2.com",
                             nullptr};
  AddRedirectChainWithTransitionAndTime(redirect2, 2, ui::PAGE_TRANSITION_TYPED,
                                        base::Time::Now());
  ASSERT_TRUE(backend_->GetURL(GURL("http://foo2.com"), &url_row));
  EXPECT_EQ(0, url_row.typed_count());
  ASSERT_TRUE(backend_->GetURL(GURL("https://www.foo2.com"), &url_row));
  EXPECT_EQ(1, url_row.typed_count());

  // The HTTPS URL should accrue the typed count, even if it removes a trivial
  // subdomain.
  const char* redirect3[] = {"http://www.foo3.com", "https://foo3.com",
                             nullptr};
  AddRedirectChainWithTransitionAndTime(redirect3, 3, ui::PAGE_TRANSITION_TYPED,
                                        base::Time::Now());
  ASSERT_TRUE(backend_->GetURL(GURL("http://www.foo3.com"), &url_row));
  EXPECT_EQ(0, url_row.typed_count());
  ASSERT_TRUE(backend_->GetURL(GURL("https://foo3.com"), &url_row));
  EXPECT_EQ(1, url_row.typed_count());

  // A typed navigation redirecting to a different URL (not simply HTTP to HTTPS
  // with trivial subdomain changes) should have the first URL accrue the typed
  // count, not the second.
  const char* redirect4[] = {"http://foo4.com", "https://foo4.com/page1.html",
                             nullptr};
  AddRedirectChainWithTransitionAndTime(redirect4, 4, ui::PAGE_TRANSITION_TYPED,
                                        base::Time::Now());
  ASSERT_TRUE(backend_->GetURL(GURL("http://foo4.com"), &url_row));
  EXPECT_EQ(1, url_row.typed_count());
  ASSERT_TRUE(backend_->GetURL(GURL("https://foo4.com/page1.html"), &url_row));
  EXPECT_EQ(0, url_row.typed_count());

  const char* redirect5[] = {"http://bar.com", "https://baz.com", nullptr};
  AddRedirectChainWithTransitionAndTime(redirect5, 5, ui::PAGE_TRANSITION_TYPED,
                                        base::Time::Now());
  ASSERT_TRUE(backend_->GetURL(GURL("http://bar.com"), &url_row));
  EXPECT_EQ(1, url_row.typed_count());
  ASSERT_TRUE(backend_->GetURL(GURL("https://baz.com"), &url_row));
  EXPECT_EQ(0, url_row.typed_count());

  // A typed navigation redirecting from HTTPS to HTTP should have the first URL
  // accrue the typed count, not the second.
  const char* redirect6[] = {"https://foo6.com", "http://foo6.com", nullptr};
  AddRedirectChainWithTransitionAndTime(redirect6, 6, ui::PAGE_TRANSITION_TYPED,
                                        base::Time::Now());
  ASSERT_TRUE(backend_->GetURL(GURL("https://foo6.com"), &url_row));
  EXPECT_EQ(1, url_row.typed_count());
  ASSERT_TRUE(backend_->GetURL(GURL("http://foo6.com"), &url_row));
  EXPECT_EQ(0, url_row.typed_count());

  // A long redirect chain where the first redirect is HTTP to HTTPS should
  // count for the second URL (not the first or later URLs).
  const char* redirect7[] = {"http://foo7.com", "https://foo7.com",
                             "https://foo7.com/page1.html", nullptr};
  AddRedirectChainWithTransitionAndTime(redirect7, 7, ui::PAGE_TRANSITION_TYPED,
                                        base::Time::Now());
  ASSERT_TRUE(backend_->GetURL(GURL("http://foo7.com"), &url_row));
  EXPECT_EQ(0, url_row.typed_count());
  ASSERT_TRUE(backend_->GetURL(GURL("https://foo7.com"), &url_row));
  EXPECT_EQ(1, url_row.typed_count());
  ASSERT_TRUE(backend_->GetURL(GURL("https://foo7.com/page1.html"), &url_row));
  EXPECT_EQ(0, url_row.typed_count());

  // A typed navigation redirecting from HTTP to HTTPS but using non-standard
  // port numbers should have the HTTPS URL accrue the typed count.
  const char* redirect8[] = {"http://foo8.com:1234", "https://foo8.com:9876",
                             nullptr};
  AddRedirectChainWithTransitionAndTime(redirect8, 8, ui::PAGE_TRANSITION_TYPED,
                                        base::Time::Now());
  ASSERT_TRUE(backend_->GetURL(GURL("http://foo8.com:1234"), &url_row));
  EXPECT_EQ(0, url_row.typed_count());
  ASSERT_TRUE(backend_->GetURL(GURL("https://foo8.com:9876"), &url_row));
  EXPECT_EQ(1, url_row.typed_count());
}

TEST_F(HistoryBackendTest, RedirectWithQualifiers) {
  // Create a redirect chain with 3 entries, with a page transition that
  // includes a qualifier.
  const ui::PageTransition page_transition = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_FROM_ADDRESS_BAR);
  const char* redirects[] = {"https://foo.com/page1.html",
                             "https://foo.com/page2.html",
                             "https://foo.com/page3.html", nullptr};
  AddRedirectChainWithTransitionAndTime(redirects, 0, page_transition,
                                        base::Time::Now());

  URLRow url1;
  ASSERT_TRUE(backend_->GetURL(GURL("https://foo.com/page1.html"), &url1));
  URLRow url2;
  ASSERT_TRUE(backend_->GetURL(GURL("https://foo.com/page2.html"), &url2));
  URLRow url3;
  ASSERT_TRUE(backend_->GetURL(GURL("https://foo.com/page3.html"), &url3));

  // Grab the resulting visits.
  VisitVector visits1;
  backend_->db_->GetMostRecentVisitsForURL(url1.id(), kMaxVisitsToQuery,
                                           VisitQuery404sPolicy::kInclude404s,
                                           &visits1);
  ASSERT_EQ(visits1.size(), 1u);
  VisitVector visits2;
  backend_->db_->GetMostRecentVisitsForURL(url2.id(), kMaxVisitsToQuery,
                                           VisitQuery404sPolicy::kInclude404s,
                                           &visits2);
  ASSERT_EQ(visits2.size(), 1u);
  VisitVector visits3;
  backend_->db_->GetMostRecentVisitsForURL(url3.id(), kMaxVisitsToQuery,
                                           VisitQuery404sPolicy::kInclude404s,
                                           &visits3);
  ASSERT_EQ(visits3.size(), 1u);

  // The page transition, including the qualifier, should have been preserved
  // across all the visits. Additionally, the appropriate redirect qualifiers
  // should have been set.
  EXPECT_TRUE(PageTransitionTypeIncludingQualifiersIs(
      visits1[0].transition,
      ui::PageTransitionFromInt(page_transition |
                                ui::PAGE_TRANSITION_CHAIN_START)));
  EXPECT_TRUE(PageTransitionTypeIncludingQualifiersIs(
      visits2[0].transition,
      ui::PageTransitionFromInt(page_transition |
                                ui::PAGE_TRANSITION_SERVER_REDIRECT)));
  EXPECT_TRUE(PageTransitionTypeIncludingQualifiersIs(
      visits3[0].transition,
      ui::PageTransitionFromInt(page_transition |
                                ui::PAGE_TRANSITION_SERVER_REDIRECT |
                                ui::PAGE_TRANSITION_CHAIN_END)));
}

// Tests that a typed navigation will accrue the typed count even when a client
// redirect from HTTP to HTTPS occurs.
TEST_F(HistoryBackendTest, ClientRedirectScoring) {
  const GURL typed_url("http://foo.com");
  const GURL redirected_url("https://foo.com");

  // Initial typed page visit, with no server redirects.
  HistoryAddPageArgs request(typed_url, base::Time::Now(), 0, 0, std::nullopt,
                             GURL(), {}, ui::PAGE_TRANSITION_TYPED, false,
                             SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
                             false, true);
  backend_->AddPage(request);

  // Client redirect to HTTPS (non-user initiated).
  AddClientRedirect(typed_url, redirected_url, /*did_replace=*/true,
                    base::Time::Now(), /*transition1=*/nullptr,
                    /*transition2=*/nullptr);
  URLRow url_row;
  ASSERT_TRUE(backend_->GetURL(typed_url, &url_row));
  EXPECT_EQ(1, url_row.typed_count());
  ASSERT_TRUE(backend_->GetURL(redirected_url, &url_row));
  EXPECT_EQ(0, url_row.typed_count());
}

// The in-memory backend of a freshly initialized HistoryBackend must contain
// what earlier sessions wrote to disk: the URLs that were typed or searched
// for, with their keyword search terms, but not URLs that were only followed.
TEST_P(InMemoryHistoryBackendTest, PopulatedFromDiskOnInit) {
  const GURL typed_url("http://typed.com/");
  const GURL link_url("http://link.com/");
  const GURL search_url("http://search.com/?q=term");
  const base::Time visit_time = base::Time::Now();
  backend_->AddPage(HistoryAddPageArgs(
      typed_url, visit_time, 0, 0, std::nullopt, GURL(), RedirectList(),
      ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true));
  backend_->AddPage(HistoryAddPageArgs(
      link_url, visit_time, 0, 0, std::nullopt, GURL(), RedirectList(),
      ui::PAGE_TRANSITION_LINK, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true));
  backend_->AddPage(HistoryAddPageArgs(
      search_url, visit_time, 0, 0, std::nullopt, GURL(), RedirectList(),
      ui::PAGE_TRANSITION_LINK, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true));
  backend_->SetKeywordSearchTermsForURL(search_url, kTestKeywordId, u"term");

  // Simulate a restart: shut the backend down and initialize a new one on the
  // same directory.
  backend_->Closing();
  backend_ = nullptr;
  mem_backend_.reset();
  backend_ = base::MakeRefCounted<TestHistoryBackend>(
      std::make_unique<HistoryBackendTestDelegate>(this),
      history_client_.CreateBackendClient(),
      base::SingleThreadTaskRunner::GetCurrentDefault());
  backend_->Init(false, TestHistoryDatabaseParamsForPath(test_dir()));
  ASSERT_TRUE(mem_backend_);

  URLRow row;
  ASSERT_NE(0, mem_backend_->db()->GetRowForURL(typed_url, &row));
  EXPECT_EQ(1, row.typed_count());
  EXPECT_EQ(0, mem_backend_->db()->GetRowForURL(link_url, nullptr));
  ASSERT_NE(0, mem_backend_->db()->GetRowForURL(search_url, &row));
  KeywordSearchTermRow term;
  ASSERT_TRUE(mem_backend_->db()->GetKeywordSearchTermRow(row.id(), &term));
  EXPECT_EQ(kTestKeywordId, term.keyword_id);
  EXPECT_EQ(u"term", term.term);
}

// Common implementation for the two tests below, given that the only difference
// between them is the type of the notification sent out.
void InMemoryHistoryBackendTest::TestAddingAndChangingURLRows(
    const SimulateNotificationCallback& callback) {
  const char16_t kTestTypedURLAlternativeTitle[] = u"Google Search Again";
  const char16_t kTestNonTypedURLAlternativeTitle[] = u"Google News Again";

  // Notify the in-memory database that a typed and non-typed URLRow (which were
  // never before seen by the cache) have been modified.
  URLRow row1(CreateTestTypedURL());
  URLRow row2(CreateTestNonTypedURL());
  callback.Run(&row1, &row2, nullptr);

  // The in-memory database should only pick up the typed URL, and should ignore
  // the non-typed one. The typed URL should retain the ID that was present in
  // the notification.
  URLRow cached_row1, cached_row2;
  EXPECT_NE(0, mem_backend_->db()->GetRowForURL(row1.url(), &cached_row1));
  EXPECT_EQ(0, mem_backend_->db()->GetRowForURL(row2.url(), &cached_row2));
  EXPECT_EQ(row1.id(), cached_row1.id());

  // Try changing attributes (other than typed_count) for existing URLRows.
  row1.set_title(kTestTypedURLAlternativeTitle);
  row2.set_title(kTestNonTypedURLAlternativeTitle);
  callback.Run(&row1, &row2, nullptr);

  // URLRows that are cached by the in-memory database should be updated.
  EXPECT_NE(0, mem_backend_->db()->GetRowForURL(row1.url(), &cached_row1));
  EXPECT_EQ(0, mem_backend_->db()->GetRowForURL(row2.url(), &cached_row2));
  EXPECT_EQ(kTestTypedURLAlternativeTitle, cached_row1.title());

  // Now decrease the typed count for the typed URLRow, and increase it for the
  // previously non-typed URLRow.
  row1.set_typed_count(0);
  row2.set_typed_count(2);
  callback.Run(&row1, &row2, nullptr);

  // The in-memory database should stop caching the first URLRow, and start
  // caching the second URLRow.
  EXPECT_EQ(0, mem_backend_->db()->GetRowForURL(row1.url(), &cached_row1));
  EXPECT_NE(0, mem_backend_->db()->GetRowForURL(row2.url(), &cached_row2));
  EXPECT_EQ(row2.id(), cached_row2.id());
  EXPECT_EQ(kTestNonTypedURLAlternativeTitle, cached_row2.title());
}

INSTANTIATE_TEST_SUITE_P(,
                         InMemoryHistoryBackendTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "HistoryDatabaseWalEnabled"
                                             : "HistoryDatabaseWalDisabled";
                         });

TEST_P(InMemoryHistoryBackendTest, OnURLsModified) {
  TestAddingAndChangingURLRows(base::BindRepeating(
      &SimulateNotificationURLsModified, base::Unretained(mem_backend_.get())));
}

TEST_P(InMemoryHistoryBackendTest, OnURLVisited) {
  TestAddingAndChangingURLRows(base::BindRepeating(
      [](HistoryServiceObserver* observer, const URLRow* row1,
         const URLRow* row2, const URLRow* row3) {
        SimulateNotificationURLVisited(observer, row1, row2, row3);
      },
      base::Unretained(mem_backend_.get())));
}

TEST_P(InMemoryHistoryBackendTest, OnURLVisitedWith404DoesNotUpdateExisting) {
  // Add a typed URL.
  URLRow row1 = CreateTestTypedURL();
  SimulateNotificationURLVisited(mem_backend_.get(), &row1, nullptr, nullptr,
                                 VisitResponseCodeCategory::kNot404);

  URLDatabase* url_db = mem_backend_->db();
  URLRow db_row;
  EXPECT_TRUE(url_db->GetRowForURL(row1.url(), &db_row));
  EXPECT_EQ(row1.title(), db_row.title());

  // Simulate a 404 visit to the same URL with a different title.
  URLRow row2 = row1;
  row2.set_title(u"Google Search Again");
  SimulateNotificationURLVisited(mem_backend_.get(), &row2, nullptr, nullptr,
                                 VisitResponseCodeCategory::k404);

  // Expect that the URL was not updated.
  EXPECT_TRUE(url_db->GetRowForURL(row1.url(), &db_row));
  EXPECT_EQ(row1.title(), db_row.title());
}

TEST_P(InMemoryHistoryBackendTest, OnURLsDeletedPiecewise) {
  // Add two typed and one non-typed URLRow to the in-memory database.
  URLRow row1(CreateTestTypedURL());
  URLRow row2(CreateAnotherTestTypedURL());
  URLRow row3(CreateTestNonTypedURL());
  SimulateNotificationURLsModified(mem_backend_.get(), &row1, &row2, &row3);

  // Notify the in-memory database that the second typed URL and the non-typed
  // URL has been deleted.
  SimulateNotificationURLsDeleted(&row2, &row3);

  // Ensure delete notifications were propagated with the correct reason.
  ASSERT_EQ(1u, urls_deleted_notifications().size());
  EXPECT_EQ(DeletionInfo::Reason::kOther,
            urls_deleted_notifications()[0].deletion_reason());

  // Expect that the first typed URL remains intact, the second typed URL is
  // correctly removed, and the non-typed URL does not magically appear.
  URLRow cached_row1;
  EXPECT_NE(0, mem_backend_->db()->GetRowForURL(row1.url(), &cached_row1));
  EXPECT_EQ(0, mem_backend_->db()->GetRowForURL(row2.url(), nullptr));
  EXPECT_EQ(0, mem_backend_->db()->GetRowForURL(row3.url(), nullptr));
  EXPECT_EQ(row1.id(), cached_row1.id());
}

TEST_P(InMemoryHistoryBackendTest, OnURLsDeletedEnMasse) {
  // Add two typed and one non-typed URLRow to the in-memory database.
  URLRow row1(CreateTestTypedURL());
  URLRow row2(CreateAnotherTestTypedURL());
  URLRow row3(CreateTestNonTypedURL());
  SimulateNotificationURLsModified(mem_backend_.get(), &row1, &row2, &row3);

  // Now notify the in-memory database that all history has been deleted.
  mem_backend_->OnHistoryDeletions(nullptr, DeletionInfo::ForAllHistory());

  // Expect that everything goes away.
  EXPECT_EQ(0, mem_backend_->db()->GetRowForURL(row1.url(), nullptr));
  EXPECT_EQ(0, mem_backend_->db()->GetRowForURL(row2.url(), nullptr));
  EXPECT_EQ(0, mem_backend_->db()->GetRowForURL(row3.url(), nullptr));
}

void InMemoryHistoryBackendTest::PopulateTestURLsAndSearchTerms(
    URLRow* row1,
    URLRow* row2,
    const std::u16string& term1,
    const std::u16string& term2) {
  // Add a typed and a non-typed URLRow to the in-memory database. This time,
  // though, do it through the history backend...
  URLRows rows;
  rows.push_back(*row1);
  rows.push_back(*row2);
  backend_->AddPagesWithDetails(rows, SOURCE_BROWSED);
  backend_->db()->GetRowForURL(row1->url(), row1);  // Get effective IDs from
  backend_->db()->GetRowForURL(row2->url(), row2);  // the database.

  // ... so that we can also use that for adding the search terms. This way, we
  // not only test that the notifications involved are handled correctly, but
  // also that they are fired correctly (in the history backend).
  backend_->SetKeywordSearchTermsForURL(row1->url(), kTestKeywordId, term1);
  backend_->SetKeywordSearchTermsForURL(row2->url(), kTestKeywordId, term2);
}

TEST_P(InMemoryHistoryBackendTest, SetKeywordSearchTerms) {
  URLRow row1(CreateTestTypedURL());
  URLRow row2(CreateTestNonTypedURL());
  std::u16string term1(kTestSearchTerm1);
  std::u16string term2(kTestSearchTerm2);
  PopulateTestURLsAndSearchTerms(&row1, &row2, term1, term2);

  // Both URLs now have associated search terms, so the in-memory database
  // should cache both of them, regardless whether they have been typed or not.
  URLRow cached_row1, cached_row2;
  EXPECT_NE(0, mem_backend_->db()->GetRowForURL(row1.url(), &cached_row1));
  EXPECT_NE(0, mem_backend_->db()->GetRowForURL(row2.url(), &cached_row2));
  EXPECT_EQ(row1.id(), cached_row1.id());
  EXPECT_EQ(row2.id(), cached_row2.id());

  // Verify that lookups will actually return both search terms; and also check
  // at the low level that the rows are there.
  EXPECT_EQ(1u, GetNumberOfMatchingSearchTerms(kTestKeywordId, term1));
  EXPECT_EQ(1u, GetNumberOfMatchingSearchTerms(kTestKeywordId, term2));
  EXPECT_TRUE(mem_backend_->db()->GetKeywordSearchTermRow(row1.id(), nullptr));
  EXPECT_TRUE(mem_backend_->db()->GetKeywordSearchTermRow(row2.id(), nullptr));
}

TEST_P(InMemoryHistoryBackendTest, DeleteKeywordSearchTerms) {
  URLRow row1(CreateTestTypedURL());
  URLRow row2(CreateTestNonTypedURL());
  std::u16string term1(kTestSearchTerm1);
  std::u16string term2(kTestSearchTerm2);
  PopulateTestURLsAndSearchTerms(&row1, &row2, term1, term2);

  // Delete both search terms. This should be reflected in the in-memory DB.
  backend_->DeleteKeywordSearchTermForURL(row1.url());
  backend_->DeleteKeywordSearchTermForURL(row2.url());

  // The typed URL should remain intact.
  // Note: we do not need to guarantee anything about the non-typed URL.
  URLRow cached_row1;
  EXPECT_NE(0, mem_backend_->db()->GetRowForURL(row1.url(), &cached_row1));
  EXPECT_EQ(row1.id(), cached_row1.id());

  // Verify that the search terms are no longer returned as results, and also
  // check at the low level that they are gone for good.
  EXPECT_EQ(0u, GetNumberOfMatchingSearchTerms(kTestKeywordId, term1));
  EXPECT_EQ(0u, GetNumberOfMatchingSearchTerms(kTestKeywordId, term2));
  EXPECT_FALSE(mem_backend_->db()->GetKeywordSearchTermRow(row1.id(), nullptr));
  EXPECT_FALSE(mem_backend_->db()->GetKeywordSearchTermRow(row2.id(), nullptr));
}

TEST_P(InMemoryHistoryBackendTest, DeleteAllSearchTermsForKeyword) {
  URLRow row1(CreateTestTypedURL());
  URLRow row2(CreateTestNonTypedURL());
  std::u16string term1(kTestSearchTerm1);
  std::u16string term2(kTestSearchTerm2);
  PopulateTestURLsAndSearchTerms(&row1, &row2, term1, term2);

  // Delete all corresponding search terms from the in-memory database.
  KeywordID id = kTestKeywordId;
  mem_backend_->DeleteAllSearchTermsForKeyword(id);

  // The typed URL should remain intact.
  // Note: we do not need to guarantee anything about the non-typed URL.
  URLRow cached_row1;
  EXPECT_NE(0, mem_backend_->db()->GetRowForURL(row1.url(), &cached_row1));
  EXPECT_EQ(row1.id(), cached_row1.id());

  // Verify that the search terms are no longer returned as results, and also
  // check at the low level that they are gone for good.
  EXPECT_EQ(0u, GetNumberOfMatchingSearchTerms(kTestKeywordId, term1));
  EXPECT_EQ(0u, GetNumberOfMatchingSearchTerms(kTestKeywordId, term2));
  EXPECT_FALSE(mem_backend_->db()->GetKeywordSearchTermRow(row1.id(), nullptr));
  EXPECT_FALSE(mem_backend_->db()->GetKeywordSearchTermRow(row2.id(), nullptr));
}

TEST_P(InMemoryHistoryBackendTest, OnURLsDeletedWithSearchTerms) {
  URLRow row1(CreateTestTypedURL());
  URLRow row2(CreateTestNonTypedURL());
  std::u16string term1(kTestSearchTerm1);
  std::u16string term2(kTestSearchTerm2);
  PopulateTestURLsAndSearchTerms(&row1, &row2, term1, term2);

  // Notify the in-memory database that the second typed URL has been deleted.
  SimulateNotificationURLsDeleted(&row2);

  // Ensure delete notifications were propagated with the correct reason.
  ASSERT_EQ(1u, urls_deleted_notifications().size());
  EXPECT_EQ(DeletionInfo::Reason::kOther,
            urls_deleted_notifications()[0].deletion_reason());

  // Verify that the second term is no longer returned as result, and also check
  // at the low level that it is gone for good. The term corresponding to the
  // first URLRow should not be affected.
  EXPECT_EQ(1u, GetNumberOfMatchingSearchTerms(kTestKeywordId, term1));
  EXPECT_EQ(0u, GetNumberOfMatchingSearchTerms(kTestKeywordId, term2));
  EXPECT_TRUE(mem_backend_->db()->GetKeywordSearchTermRow(row1.id(), nullptr));
  EXPECT_FALSE(mem_backend_->db()->GetKeywordSearchTermRow(row2.id(), nullptr));
}

TEST_F(HistoryBackendTest, QueryMostVisitedURLs) {
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(backend_.get());

  // Pairs from page transitions to consider_for_ntp_most_visited.
  std::vector<std::pair<ui::PageTransition, bool>> pages;
  pages.emplace_back(ui::PAGE_TRANSITION_AUTO_BOOKMARK, true);   // good.
  pages.emplace_back(ui::PAGE_TRANSITION_AUTO_BOOKMARK, false);  // bad.
  pages.emplace_back(ui::PAGE_TRANSITION_LINK, true);            // bad.
  pages.emplace_back(ui::PAGE_TRANSITION_TYPED, false);          // bad.
  pages.emplace_back(ui::PAGE_TRANSITION_TYPED, true);           // good.

  for (size_t i = 0; i < pages.size(); ++i) {
    HistoryAddPageArgs args;
    args.url = GURL("http://example" + base::NumberToString(i + 1) + ".com");
    args.time = base::Time::Now() - base::Days(i + 1);
    args.transition = pages[i].first;
    args.consider_for_ntp_most_visited = pages[i].second;
    backend_->AddPage(args);
  }

  MostVisitedURLList most_visited = backend_->QueryMostVisitedURLs(100);
  histogram_tester.ExpectTotalCount("History.QueryMostVisitedURLsTime", 1);

  const std::u16string kSomeTitle;  // Ignored by equality operator.
  EXPECT_THAT(
      most_visited,
      ElementsAre(MostVisitedURL(GURL("http://example1.com"), kSomeTitle),
                  MostVisitedURL(GURL("http://example5.com"), kSomeTitle)));
}

TEST_F(HistoryBackendTest, ExpireSegmentData) {
  base::HistogramTester histogram_tester;

  ASSERT_TRUE(backend_.get());

  {
    HistoryAddPageArgs args;
    args.url = GURL("http://example.com");
    args.time = base::Time::Now() - base::Days(365);
    args.transition = ui::PAGE_TRANSITION_TYPED;
    args.consider_for_ntp_most_visited = true;
    backend_->AddPage(args);
  }
  {
    HistoryAddPageArgs args;
    args.url = GURL("http://example2.com");
    args.time = base::Time::Now() - base::Days(50);
    args.transition = ui::PAGE_TRANSITION_TYPED;
    args.consider_for_ntp_most_visited = true;
    backend_->AddPage(args);
  }

  EXPECT_EQ(2u, backend_->QueryMostVisitedURLs(100).size());
  backend_->expire_backend()->ExpireOldSegmentData(base::Time::Now() -
                                                   base::Days(100));
  EXPECT_THAT(backend_->QueryMostVisitedURLs(100),
              ElementsAre(MostVisitedURL(GURL("http://example2.com"),
                                         std::u16string())));
  histogram_tester.ExpectTotalCount("History.QueryMostVisitedURLsTime", 2);
}

TEST_F(HistoryBackendTest, QueryMostVisitedURLs_VisualDeduplicationLogic) {
  ASSERT_TRUE(backend_.get());

  struct TestSiteData {
    GURL url;
    std::u16string title;
    base::TimeDelta recency_offset;
  };
  const TestSiteData site1 = {GURL("http://example.com/pageA"),
                              u"DedupeThisTitle_High_Score", base::Days(-1)};
  const TestSiteData site2 = {GURL("http://example.com/pageB"),
                              u"DedupeThisTitle_Medium_Score", base::Days(-3)};
  const TestSiteData site3 = {GURL("http://another.com/pageC"),
                              u"UniqueTitle_Good_Score", base::Days(-2)};
  const TestSiteData site4 = {GURL("http://example.com/pageD"),
                              u"DedupeThisTitle_Low_Score", base::Days(-5)};
  const TestSiteData site5 = {GURL("http://example.com/pageE"),
                              u"DedupeXXXXX_Okay_Score", base::Days(-4)};
  std::vector<TestSiteData> test_sites_data = {site1, site2, site3, site4,
                                               site5};
  base::Time current_time = base::Time::Now();

  for (const auto& data : test_sites_data) {
    HistoryAddPageArgs args;
    args.url = data.url;
    args.time = current_time + data.recency_offset;
    args.transition = ui::PAGE_TRANSITION_TYPED;
    args.consider_for_ntp_most_visited = true;
    backend_->AddPage(args);
    backend_->SetPageTitle(data.url, data.title);
  }

  {
    MostVisitedURLList results =
        backend_->QueryMostVisitedURLs(100, std::nullopt, std::nullopt);

    ASSERT_EQ(3u, results.size());
    EXPECT_THAT(results, ElementsAre(MvuMatches(site1.url, site1.title),
                                     MvuMatches(site3.url, site3.title),
                                     MvuMatches(site5.url, site5.title)));
  }
}

TEST_F(HistoryBackendTest, QueryMostRepeatedQueriesForKeyword) {
  ASSERT_TRUE(backend_.get());

  // Choose the local midnight of today last week as the baseline for the last
  // visit time. All searches are less than 7 days old and are done only once.
  base::Time base_time = base::Time::Now().LocalMidnight() - base::Days(7);
  const size_t result_count = 3;

  const KeywordID first_keyword_id(1);
  for (size_t i = 0; i < result_count * 2; ++i) {
    HistoryAddPageArgs args;
    const std::u16string term = u"First" + base::NumberToString16(i + 1);
    args.url = GURL(u"https://www.google.com/search?q=" + term);
    args.time = base_time + base::Days(i + 1);
    args.transition = ui::PAGE_TRANSITION_TYPED;
    backend_->AddPage(args);
    backend_->SetKeywordSearchTermsForURL(args.url, first_keyword_id, term);
  }

  const KeywordID second_keyword_id(2);
  for (size_t i = 0; i < result_count * 2; ++i) {
    HistoryAddPageArgs args;
    const std::u16string term = u"Second" + base::NumberToString16(i + 1);
    args.url = GURL(u"https://www.example.com/search?q=" + term);
    args.time = base_time + base::Days(i + 1);
    args.transition = ui::PAGE_TRANSITION_TYPED;
    backend_->AddPage(args);
    backend_->SetKeywordSearchTermsForURL(args.url, second_keyword_id, term);
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        history::kOrganicRepeatableQueries,
        {{history::kRepeatableQueriesMaxAgeDays.name, "7"},
         {history::kRepeatableQueriesMinVisitCount.name, "1"}});

    base::HistogramTester histogram_tester;
    KeywordSearchTermVisitList queries =
        backend_->QueryMostRepeatedQueriesForKeyword(first_keyword_id,
                                                     result_count);

    ASSERT_EQ(result_count, queries.size());
    EXPECT_EQ(u"first6", queries[0]->normalized_term);
    EXPECT_EQ(u"first5", queries[1]->normalized_term);
    EXPECT_EQ(u"first4", queries[2]->normalized_term);
    histogram_tester.ExpectTotalCount("History.QueryMostRepeatedQueriesTimeV2",
                                      1);
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        history::kOrganicRepeatableQueries,
        {{history::kRepeatableQueriesMaxAgeDays.name, "2"},
         {history::kRepeatableQueriesMinVisitCount.name, "1"}});

    base::HistogramTester histogram_tester;
    KeywordSearchTermVisitList queries =
        backend_->QueryMostRepeatedQueriesForKeyword(first_keyword_id,
                                                     result_count);
    // Only one search is less than 2 days old.
    ASSERT_EQ(1U, queries.size());
    EXPECT_EQ(u"first6", queries[0]->normalized_term);
    histogram_tester.ExpectTotalCount("History.QueryMostRepeatedQueriesTimeV2",
                                      1);
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        history::kOrganicRepeatableQueries,
        {{history::kRepeatableQueriesMaxAgeDays.name, "7"},
         {history::kRepeatableQueriesMinVisitCount.name, "1"}});

    base::HistogramTester histogram_tester;
    KeywordSearchTermVisitList queries =
        backend_->QueryMostRepeatedQueriesForKeyword(second_keyword_id,
                                                     result_count);

    ASSERT_EQ(result_count, queries.size());
    EXPECT_EQ(u"second6", queries[0]->normalized_term);
    EXPECT_EQ(u"second5", queries[1]->normalized_term);
    EXPECT_EQ(u"second4", queries[2]->normalized_term);

    histogram_tester.ExpectTotalCount("History.QueryMostRepeatedQueriesTimeV2",
                                      1);
  }
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        history::kOrganicRepeatableQueries,
        {{history::kRepeatableQueriesMaxAgeDays.name, "7"},
         {history::kRepeatableQueriesMinVisitCount.name, "2"}});

    base::HistogramTester histogram_tester;
    KeywordSearchTermVisitList queries =
        backend_->QueryMostRepeatedQueriesForKeyword(second_keyword_id,
                                                     result_count);
    // No search is done more than once.
    ASSERT_EQ(0U, queries.size());

    histogram_tester.ExpectTotalCount("History.QueryMostRepeatedQueriesTimeV2",
                                      1);
  }
}

TEST(FormatUrlForRedirectComparisonTest, TestUrlFormatting) {
  // Tests that the formatter removes HTTPS scheme, port, username/password,
  // and trivial "www." subdomain. Domain and path are left unchanged.
  GURL url1("https://foo:bar@www.baz.com:4443/path1.html");
  EXPECT_EQ(u"baz.com/path1.html", FormatUrlForRedirectComparison(url1));

  // Tests that the formatter removes the HTTP scheme.
  GURL url2("http://www.baz.com");
  EXPECT_EQ(u"baz.com/", FormatUrlForRedirectComparison(url2));

  // Tests that the formatter only removes the first subdomain.
  GURL url3("http://www.www.baz.com/");
  EXPECT_EQ(u"www.baz.com/", FormatUrlForRedirectComparison(url3));
}

TEST_F(HistoryBackendTest, ExpireVisitDeletes) {
  ASSERT_TRUE(backend_);

  GURL url("http://www.google.com/");
  const ContextID context_id = 0x1;
  const int navigation_entry_id = 2;
  HistoryAddPageArgs request(url, base::Time::Now(), context_id,
                             navigation_entry_id,
                             /*local_navigation_id=*/std::nullopt, GURL(), {},
                             ui::PAGE_TRANSITION_TYPED, false, SOURCE_BROWSED,
                             VisitResponseCodeCategory::kNot404, false, true);
  backend_->AddPage(request);
  URLRow url_row;
  ASSERT_TRUE(backend_->GetURL(url, &url_row));

  VisitVector visits;
  ASSERT_TRUE(backend_->db_->GetMostRecentVisitsForURL(
      backend_->db_->GetRowForURL(url, nullptr), kMaxVisitsToQuery,
      VisitQuery404sPolicy::kInclude404s, &visits));
  ASSERT_EQ(1u, visits.size());

  const VisitID visit_id = visits[0].visit_id;
  EXPECT_EQ(visit_id, backend_->visit_tracker().GetLastVisit(
                          context_id, navigation_entry_id, url));

  backend_->RemoveVisits(visits, DeletionInfo::Reason::kOther);
  EXPECT_EQ(0, backend_->visit_tracker().GetLastVisit(
                   context_id, navigation_entry_id, url));

  // Ensure delete notifications were propagated with the correct reason.
  ASSERT_EQ(1u, urls_deleted_notifications().size());
  EXPECT_EQ(DeletionInfo::Reason::kOther,
            urls_deleted_notifications()[0].deletion_reason());
}

TEST_F(HistoryBackendTest, AddPageWithContextAnnotations) {
  // Add a page including context annotations.
  base::Time visit_time = base::Time::Now();
  GURL url("https://www.google.com/");
  VisitContextAnnotations::OnVisitFields context_annotations;
  context_annotations.browser_type =
      VisitContextAnnotations::BrowserType::kTabbed;
  context_annotations.window_id = SessionID::FromSerializedValue(2);
  context_annotations.tab_id = SessionID::FromSerializedValue(3);
  context_annotations.task_id = 4;
  context_annotations.root_task_id = 5;
  context_annotations.parent_task_id = 6;
  context_annotations.response_code = 200;
  HistoryAddPageArgs request(
      url, visit_time, /*context_id=*/0,
      /*nav_entry_id=*/0, /*local_navigation_id=*/std::nullopt,
      /*referrer=*/GURL(), RedirectList(), ui::PAGE_TRANSITION_TYPED,
      /*hidden=*/false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
      /*did_replace_entry=*/false, /*consider_for_ntp_most_visited=*/true,
      VisitContextEphemerality::kNotEphemeral,
      /*title=*/std::nullopt,
      /*top_level_url*/ std::nullopt,
      /*frame_url*/ std::nullopt,
      /*opener=*/std::nullopt,
      /*bookmark_id=*/std::nullopt, /*app_id=*/std::nullopt,
      context_annotations);
  backend_->AddPage(request);

  // Read the visit back from the DB and make sure the annotations are there.
  history::QueryOptions query_options;
  query_options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  std::vector<AnnotatedVisit> annotated_visits = backend_->GetAnnotatedVisits(
      query_options, /*compute_redirect_chain_start_properties=*/false,
      /*get_unclustered_visits_only=*/false);
  ASSERT_EQ(annotated_visits.size(), 1u);

  EXPECT_EQ(context_annotations,
            annotated_visits[0].context_annotations.on_visit);
}

TEST_F(HistoryBackendTest, GetAnnotatedVisits) {
  auto last_visit_time = base::Time::Now();
  const auto add_url_and_visit = [&](std::string url) {
    // Each visit should have a unique `visit_time` to avoid deduping visits to
    // the same URL. The exact times don't matter, but we use increasing values
    // to make the test cases easy to reason about.
    last_visit_time += base::Milliseconds(1);
    return backend_->AddPageVisit(
        GURL(url), last_visit_time, /*referring_visit=*/0,
        /*external_referrer_url=*/GURL(),
        // Must set this so that the visit is considered 'visible'.
        ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                  ui::PAGE_TRANSITION_CHAIN_START |
                                  ui::PAGE_TRANSITION_CHAIN_END),
        /*hidden=*/false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
        /*should_increment_typed_count=*/true,
        /*opener_visit=*/0, /*consider_for_ntp_most_visited=*/true);
  };

  const auto delete_url = [&](URLID id) { backend_->db_->DeleteURLRow(id); };
  const auto delete_visit = [&](VisitID id) {
    VisitRow row;
    backend_->db_->GetRowForVisit(id, &row);
    backend_->db_->DeleteVisit(row);
  };

  // For test purposes, keep all the duplicates.
  history::QueryOptions query_options;
  query_options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;

  // Happy path; annotated visits with associated URL & visits.
  ASSERT_EQ(add_url_and_visit("http://1.com/"),
            (std::pair<URLID, VisitID>{1, 1}));
  ASSERT_EQ(add_url_and_visit("http://2.com/"),
            (std::pair<URLID, VisitID>{2, 2}));
  ASSERT_EQ(add_url_and_visit("http://1.com/"),
            (std::pair<URLID, VisitID>{1, 3}));
  backend_->AddContextAnnotationsForVisit(1, MakeContextAnnotations(true));
  backend_->AddContextAnnotationsForVisit(3, MakeContextAnnotations(false));
  backend_->AddContextAnnotationsForVisit(2, MakeContextAnnotations(true));
  EXPECT_EQ(
      backend_
          ->GetAnnotatedVisits(query_options,
                               /*compute_redirect_chain_start_properties=*/true,
                               /*get_unclustered_visits_only=*/false)
          .size(),
      3u);

  // Annotated visits should have a visit IDs.
  EXPECT_DCHECK_DEATH(
      backend_->AddContextAnnotationsForVisit(0, MakeContextAnnotations(true)));
  EXPECT_EQ(
      backend_
          ->GetAnnotatedVisits(query_options,
                               /*compute_redirect_chain_start_properties=*/true,
                               /*get_unclustered_visits_only=*/false)
          .size(),
      3u);

  // `GetAnnotatedVisits()` should still succeed to fetch visits that lack
  // annotations. They just won't have annotations attached.
  EXPECT_EQ(add_url_and_visit("http://3.com/"),
            (std::pair<URLID, VisitID>{3, 4}));
  EXPECT_EQ(
      backend_
          ->GetAnnotatedVisits(query_options,
                               /*compute_redirect_chain_start_properties=*/true,
                               /*get_unclustered_visits_only=*/false)
          .size(),
      4u);

  // Annotations associated with a removed visit should not be added.
  EXPECT_EQ(add_url_and_visit("http://4.com/"),
            (std::pair<URLID, VisitID>{4, 5}));
  delete_visit(5);
  backend_->AddContextAnnotationsForVisit(5, MakeContextAnnotations(true));
  EXPECT_EQ(
      backend_
          ->GetAnnotatedVisits(query_options,
                               /*compute_redirect_chain_start_properties=*/true,
                               /*get_unclustered_visits_only=*/false)
          .size(),
      4u);

  // Verify only the correct annotated visits are retrieved ordered recent
  // visits first.
  auto annotated_visits = backend_->GetAnnotatedVisits(
      query_options, /*compute_redirect_chain_start_properties=*/true,
      /*get_unclustered_visits_only=*/false);
  ASSERT_EQ(annotated_visits.size(), 4u);
  EXPECT_EQ(annotated_visits[0].url_row.id(), 3);
  EXPECT_EQ(annotated_visits[0].url_row.url(), "http://3.com/");
  EXPECT_EQ(annotated_visits[0].visit_row.visit_id, 4);
  EXPECT_EQ(annotated_visits[0].visit_row.url_id, 3);
  EXPECT_EQ(annotated_visits[0].context_annotations.omnibox_url_copied, false);
  EXPECT_EQ(annotated_visits[0].referring_visit_of_redirect_chain_start, 0);
  EXPECT_EQ(annotated_visits[1].url_row.id(), 1);
  EXPECT_EQ(annotated_visits[1].url_row.url(), "http://1.com/");
  EXPECT_EQ(annotated_visits[1].visit_row.visit_id, 3);
  EXPECT_EQ(annotated_visits[1].visit_row.url_id, 1);
  EXPECT_EQ(annotated_visits[1].context_annotations.omnibox_url_copied, false);
  EXPECT_EQ(annotated_visits[1].referring_visit_of_redirect_chain_start, 0);
  EXPECT_EQ(annotated_visits[2].url_row.id(), 2);
  EXPECT_EQ(annotated_visits[2].url_row.url(), "http://2.com/");
  EXPECT_EQ(annotated_visits[2].visit_row.visit_id, 2);
  EXPECT_EQ(annotated_visits[2].visit_row.url_id, 2);
  EXPECT_EQ(annotated_visits[2].context_annotations.omnibox_url_copied, true);
  EXPECT_EQ(annotated_visits[2].referring_visit_of_redirect_chain_start, 0);
  EXPECT_EQ(annotated_visits[3].url_row.id(), 1);
  EXPECT_EQ(annotated_visits[3].url_row.url(), "http://1.com/");
  EXPECT_EQ(annotated_visits[3].visit_row.visit_id, 1);
  EXPECT_EQ(annotated_visits[3].visit_row.url_id, 1);
  EXPECT_EQ(annotated_visits[3].context_annotations.omnibox_url_copied, true);
  EXPECT_EQ(annotated_visits[3].referring_visit_of_redirect_chain_start, 0);

  delete_url(2);
  delete_url(3);
  delete_visit(3);
  // Annotated visits should be unfetchable if their associated URL or visit is
  // removed.
  annotated_visits = backend_->GetAnnotatedVisits(
      query_options, /*compute_redirect_chain_start_properties=*/true,
      /*get_unclustered_visits_only=*/false);
  ASSERT_EQ(annotated_visits.size(), 1u);
  EXPECT_EQ(annotated_visits[0].url_row.id(), 1);
  EXPECT_EQ(annotated_visits[0].url_row.url(), "http://1.com/");
  EXPECT_EQ(annotated_visits[0].visit_row.visit_id, 1);
  EXPECT_EQ(annotated_visits[0].visit_row.url_id, 1);
  EXPECT_EQ(annotated_visits[0].context_annotations.omnibox_url_copied, true);
}

TEST_F(HistoryBackendTest, GetAnnotatedVisits_404s) {
  // Add a 404 visit.
  const auto [url_id, visit_id] = backend_->AddPageVisit(
      GURL("https://google.com/"), GetRelativeTime(0), /*referring_visit=*/0,
      /*external_referrer_url=*/GURL(),
      // Must set this so that the visit is considered 'visible'.
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_CHAIN_START |
                                ui::PAGE_TRANSITION_CHAIN_END),
      /*hidden=*/true, SOURCE_BROWSED, VisitResponseCodeCategory::k404,
      /*should_increment_typed_count=*/true,
      /*opener_visit=*/0, /*consider_for_ntp_most_visited=*/true);
  VisitContextAnnotations context_annotations_404;
  context_annotations_404.on_visit = {.response_code = 404};
  backend_->AddContextAnnotationsForVisit(visit_id, context_annotations_404);

  // Query for annotated visits, excluding 404s.
  QueryOptions options;
  options.policy_for_404_visits = VisitQuery404sPolicy::kExclude404s;
  auto annotated_visits = backend_->GetAnnotatedVisits(
      options, /*compute_redirect_chain_start_properties=*/false,
      /*get_unclustered_visits_only=*/true);

  // The only visit is a 404, so expect no results.
  EXPECT_EQ(annotated_visits.size(), 0u);

  // Query for annotated visits, including 404s this time.
  options.policy_for_404_visits = VisitQuery404sPolicy::kInclude404s;
  annotated_visits = backend_->GetAnnotatedVisits(
      options, /*compute_redirect_chain_start_properties=*/false,
      /*get_unclustered_visits_only=*/true);

  // We should get the 404 visit back this time.
  ASSERT_EQ(annotated_visits.size(), 1u);
  EXPECT_EQ(annotated_visits[0].context_annotations.on_visit.response_code,
            404);
  EXPECT_EQ(annotated_visits[0].visit_row.visit_id, visit_id);
  EXPECT_EQ(annotated_visits[0].visit_row.url_id, url_id);
}

TEST_F(HistoryBackendTest, GetAnnotatedVisits_Unclustered) {
  // Add 1 cluster with multiple visits.
  AddAnnotatedVisit(50);
  AddAnnotatedVisit(20);
  AddAnnotatedVisit(60);
  backend_->ReplaceClusters({}, CreateClusters({{1, 2, 3}}));

  // Add another three visits, but only cluster the last one.
  AddAnnotatedVisit(10);
  AddAnnotatedVisit(70);
  AddAnnotatedVisit(80);
  backend_->ReplaceClusters({}, CreateClusters({{6}}));

  history::QueryOptions query_options;
  query_options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;

  auto result = backend_->GetAnnotatedVisits(
      query_options, /*compute_redirect_chain_start_properties=*/true,
      /*get_unclustered_visits_only=*/false);
  EXPECT_EQ(6U, result.size());

  // Visits 4 and 5 should be unclustered.
  result = backend_->GetAnnotatedVisits(
      query_options, /*compute_redirect_chain_start_properties=*/true,
      /*get_unclustered_visits_only=*/true);
  ASSERT_EQ(2U, result.size());
  EXPECT_EQ(5, result[0].visit_row.visit_id);
  EXPECT_EQ(4, result[1].visit_row.visit_id);
}

TEST_F(HistoryBackendTest, GetAnnotatedVisits_VisitSource) {
  base::Time now = base::Time::Now();
  const auto kTransition = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_CHAIN_START |
      ui::PAGE_TRANSITION_CHAIN_END);

  auto [url_id1, browsed_visit_id] = backend_->AddPageVisit(
      GURL("https://browsed.example.com/"), now, /*referring_visit=*/0,
      /*external_referrer_url=*/GURL(), kTransition, /*hidden=*/false,
      SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
      /*should_increment_typed_count=*/true, /*opener_visit=*/0,
      /*consider_for_ntp_most_visited=*/true);
  auto [url_id2, synced_visit_id] = backend_->AddPageVisit(
      GURL("https://synced.example.com/"), now + base::Seconds(1),
      /*referring_visit=*/0, /*external_referrer_url=*/GURL(), kTransition,
      /*hidden=*/false, SOURCE_SYNCED, VisitResponseCodeCategory::kNot404,
      /*should_increment_typed_count=*/true, /*opener_visit=*/0,
      /*consider_for_ntp_most_visited=*/true);

  // `GetAnnotatedVisits()` populates `visit_row.source` directly from
  // `GetVisibleVisitsInRange()`.
  QueryOptions query_options;
  query_options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  std::vector<AnnotatedVisit> from_query = backend_->GetAnnotatedVisits(
      query_options, /*compute_redirect_chain_start_properties=*/false,
      /*get_unclustered_visits_only=*/false);
  ASSERT_EQ(from_query.size(), 2u);
  EXPECT_EQ(from_query[0].visit_row.visit_id, synced_visit_id);
  EXPECT_EQ(from_query[0].source, SOURCE_SYNCED);
  EXPECT_EQ(from_query[1].visit_row.visit_id, browsed_visit_id);
  EXPECT_EQ(from_query[1].source, SOURCE_BROWSED);

  // `ToAnnotatedVisitsFromIds()` fetches rows via `GetRowForVisit()` (where
  // `visit_row.source` is unset) and falls back to `GetVisitsSource()`.
  std::vector<AnnotatedVisit> from_ids = backend_->ToAnnotatedVisitsFromIds(
      {browsed_visit_id, synced_visit_id},
      /*compute_redirect_chain_start_properties=*/false);
  ASSERT_EQ(from_ids.size(), 2u);
  EXPECT_EQ(from_ids[0].visit_row.visit_id, browsed_visit_id);
  EXPECT_EQ(from_ids[0].source, SOURCE_BROWSED);
  EXPECT_EQ(from_ids[1].visit_row.visit_id, synced_visit_id);
  EXPECT_EQ(from_ids[1].source, SOURCE_SYNCED);
}

TEST_F(HistoryBackendTest, PreservesAllContextAnnotationsFields) {
  auto [url_id, visit_id] = backend_->AddPageVisit(
      GURL("https://url.com"), base::Time::Now(), /*referring_visit=*/0,
      /*external_referrer_url=*/GURL(),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_CHAIN_START |
                                ui::PAGE_TRANSITION_CHAIN_END),
      /*hidden=*/false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
      /*should_increment_typed_count=*/true,
      /*opener_visit=*/0, /*consider_for_ntp_most_visited=*/true);

  // Add context annotations with non-default values for all fields.
  VisitContextAnnotations annotations_in;
  annotations_in.on_visit.browser_type =
      VisitContextAnnotations::BrowserType::kTabbed;
  annotations_in.on_visit.window_id = SessionID::FromSerializedValue(2);
  annotations_in.on_visit.tab_id = SessionID::FromSerializedValue(3);
  annotations_in.on_visit.task_id = 4;
  annotations_in.on_visit.root_task_id = 5;
  annotations_in.on_visit.parent_task_id = 6;
  annotations_in.on_visit.response_code = 200;
  annotations_in.omnibox_url_copied = true;
  annotations_in.is_existing_part_of_tab_group = true;
  annotations_in.is_placed_in_tab_group = true;
  annotations_in.is_existing_bookmark = true;
  annotations_in.is_new_bookmark = true;
  annotations_in.is_ntp_custom_link = true;
  annotations_in.duration_since_last_visit = base::Seconds(7);
  annotations_in.page_end_reason = 8;
  annotations_in.duration_since_last_visit = base::Seconds(9);

  backend_->AddContextAnnotationsForVisit(visit_id, annotations_in);

  // Verify that we can read all the fields back from the DB.
  history::QueryOptions query_options;
  query_options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  std::vector<AnnotatedVisit> annotated_visits = backend_->GetAnnotatedVisits(
      query_options, /*compute_redirect_chain_start_properties=*/false,
      /*get_unclustered_visits_only=*/false);
  ASSERT_EQ(annotated_visits.size(), 1u);

  VisitContextAnnotations annotations_out =
      annotated_visits[0].context_annotations;
  EXPECT_EQ(annotations_in, annotations_out);

  // Now update the on-close fields.
  VisitContextAnnotations annotations_update;
  annotations_update.omnibox_url_copied = false;
  annotations_update.is_existing_part_of_tab_group = false;
  annotations_update.is_placed_in_tab_group = false;
  annotations_update.is_existing_bookmark = false;
  annotations_update.is_new_bookmark = false;
  annotations_update.is_ntp_custom_link = false;
  annotations_update.duration_since_last_visit = base::Seconds(11);
  annotations_update.page_end_reason = 12;
  annotations_update.duration_since_last_visit = base::Seconds(13);
  backend_->SetOnCloseContextAnnotationsForVisit(visit_id, annotations_update);

  // Make sure the update applied: All the on-close fields should've been
  // updated, but all the on-visit fields should have kept their values.
  VisitContextAnnotations annotations_expected = annotations_update;
  annotations_expected.on_visit = annotations_in.on_visit;

  annotated_visits = backend_->GetAnnotatedVisits(
      query_options, /*compute_redirect_chain_start_properties=*/false,
      /*get_unclustered_visits_only=*/false);
  ASSERT_EQ(annotated_visits.size(), 1u);

  annotations_out = annotated_visits[0].context_annotations;
  EXPECT_EQ(annotations_expected, annotations_out);
}

TEST_F(HistoryBackendTest, FindMostRecentClusteredTime) {
  // Should return `Min()` when there are no clusters
  EXPECT_EQ(backend_->FindMostRecentClusteredTime(), base::Time::Min());

  // Add 1 cluster with multiple visits.
  AddAnnotatedVisit(50);
  AddAnnotatedVisit(20);
  AddAnnotatedVisit(60);
  backend_->ReplaceClusters({}, CreateClusters({{1, 2, 3}}));

  // Should return the max time across all visits in the cluster.
  EXPECT_EQ(backend_->FindMostRecentClusteredTime(), GetRelativeTime(60));

  // Add another cluster.
  AddAnnotatedVisit(10);
  backend_->ReplaceClusters({}, CreateClusters({{4}}));

  // Should return the max time across all clusters.
  EXPECT_EQ(backend_->FindMostRecentClusteredTime(), GetRelativeTime(60));

  // Add another cluster.
  AddAnnotatedVisit(100);
  backend_->ReplaceClusters({}, CreateClusters({{5}}));

  // Should return the max time across all clusters.
  EXPECT_EQ(backend_->FindMostRecentClusteredTime(), GetRelativeTime(100));
}

TEST_F(HistoryBackendTest, ReplaceClusters) {
  {
    SCOPED_TRACE("Add clusters");
    AddAnnotatedVisit(0);
    AddAnnotatedVisit(1);

    backend_->ReplaceClusters({}, CreateClusters({{1, 2}, {1, 2}, {}, {1}}));
    VerifyClusters(backend_->GetMostRecentClusters(base::Time::Min(),
                                                   base::Time::Max(), 10, 1000),
                   {
                       {ClusterId(1), {2, 1}},
                       // Shouldn't check duplicates clusters.
                       {ClusterId(2), {2, 1}},
                       // Shouldn't return empty clusters.
                       // The empty cluster shouldn't increment `cluster_id`.
                       {ClusterId(3), {1}},
                   });
  }

  {
    SCOPED_TRACE("Replace clusters");
    AddAnnotatedVisit(2);
    AddAnnotatedVisit(3);

    backend_->ReplaceClusters({ClusterId(2), ClusterId(4)},
                              CreateClusters({{1, 3}, {4}}));
    VerifyClusters(backend_->GetMostRecentClusters(base::Time::Min(),
                                                   base::Time::Max(), 10, 1000),
                   {
                       {ClusterId(5), {4}},
                       {ClusterId(4), {3, 1}},
                       {ClusterId(1), {2, 1}},
                       {ClusterId(3), {1}},
                   });
  }
}

TEST_F(HistoryBackendTest, GetMostRecentClusters) {
  // Setup some visits and clusters.
  AddAnnotatedVisit(1);
  AddAnnotatedVisit(2);
  AddAnnotatedVisit(3);
  AddAnnotatedVisit(4);
  AddAnnotatedVisit(5);
  AddAnnotatedVisit(6);
  AddAnnotatedVisit(7);
  AddAnnotatedVisit(8);
  AddAnnotatedVisit(9);
  AddAnnotatedVisit(10);
  AddCluster({3, 4});
  AddCluster({5, 6, 9});
  AddCluster({10});

  {
    // Verify returns clusters with a visit >= min_time. Verify returns complete
    // clusters, including visits < min_time.
    SCOPED_TRACE("time: [9, 20), max_clusters: 10, max_visits: 100");
    VerifyClusters(backend_->GetMostRecentClusters(
                       GetRelativeTime(9), GetRelativeTime(20), 10, 100),
                   {{ClusterId(3), {10}}, {ClusterId(2), {9, 6, 5}}});
  }
  {
    // Verify doesn't return clusters with a visit > max_time.
    SCOPED_TRACE("time: [9, 20), max_clusters: 10, max_visits: 100");
    VerifyClusters(backend_->GetMostRecentClusters(GetRelativeTime(4),
                                                   GetRelativeTime(8), 10, 100),
                   {{ClusterId(1), {4, 3}}});
  }
  {
    // Verify `max_clusters`.
    SCOPED_TRACE("time: [0, 20), max_clusters: 1, max_visits: 100");
    VerifyClusters(backend_->GetMostRecentClusters(GetRelativeTime(0),
                                                   GetRelativeTime(20), 1, 100),
                   {{ClusterId(3), {10}}});
  }
  {
    // Verify `max_visits`.
    SCOPED_TRACE("time: [0, 20), max_clusters: 10, max_visits: 1");
    VerifyClusters(backend_->GetMostRecentClusters(GetRelativeTime(0),
                                                   GetRelativeTime(20), 10, 1),
                   {{ClusterId(3), {10}}});
  }
  {
    // Verify doesn't return clusters with invalid visits.
    SCOPED_TRACE(
        "time: [0, 20), max_clusters: 1, max_visits: 100, after url 10 "
        "deleted.");
    backend_->db()->DeleteURLRow(10);
    VerifyClusters(backend_->GetMostRecentClusters(GetRelativeTime(0),
                                                   GetRelativeTime(20), 1, 100),
                   {{ClusterId(2), {9, 6, 5}}});
  }
  {
    // Verify doesn't deleted visits don't interfere.
    SCOPED_TRACE(
        "time: [0, 20), max_clusters: 1, max_visits: 100, after visit 10 "
        "deleted.");
    backend_->db()->DeleteAnnotationsForVisit(10);
    VerifyClusters(backend_->GetMostRecentClusters(GetRelativeTime(0),
                                                   GetRelativeTime(20), 1, 100),
                   {{ClusterId(2), {9, 6, 5}}});
  }
}

TEST_F(HistoryBackendTest, GetMostRecentClustersSkipsInvalidBatches) {
  for (int i = 1; i <= 6; ++i) {
    AddAnnotatedVisit(i);
    AddCluster({i});
  }
  // The two newest batches contain candidates whose URL rows are missing.
  for (int i = 3; i <= 6; ++i) {
    backend_->db()->DeleteURLRow(i);
  }
  VerifyClusters(backend_->GetMostRecentClusters(GetRelativeTime(0),
                                                 GetRelativeTime(10), 2, 100),
                 {{ClusterId(2), {2}}, {ClusterId(1), {1}}});
  // The visit soft cap still applies after skipping invalid candidates.
  VerifyClusters(backend_->GetMostRecentClusters(GetRelativeTime(0),
                                                 GetRelativeTime(10), 2, 1),
                 {{ClusterId(2), {2}}});
  backend_->db()->DeleteURLRow(2);
  backend_->db()->DeleteURLRow(1);
  VerifyClusters(backend_->GetMostRecentClusters(GetRelativeTime(0),
                                                 GetRelativeTime(10), 2, 100),
                 {});
}

TEST_F(HistoryBackendTest, GetMostRecentClustersSkipsInvalidTimestampTies) {
  AddAnnotatedVisit(1);
  AddAnnotatedVisit(2);
  AddAnnotatedVisit(3);
  AddCluster({1});
  AddCluster({2});
  AddCluster({3});
  // Keep separate URL rows while making all candidate timestamps equal.
  for (VisitID id : {2, 3}) {
    VisitRow visit;
    ASSERT_TRUE(backend_->db()->GetRowForVisit(id, &visit));
    visit.visit_time = GetRelativeTime(1);
    ASSERT_TRUE(backend_->db()->UpdateVisitRow(visit));
  }
  backend_->db()->DeleteURLRow(1);
  backend_->db()->DeleteURLRow(2);
  VerifyClusters(backend_->GetMostRecentClusters(GetRelativeTime(0),
                                                 GetRelativeTime(10), 1, 100),
                 {{ClusterId(3), {3}}});
}

TEST_F(HistoryBackendTest, AddClusters_GetCluster) {
  AddAnnotatedVisit(0);  // Visit ID 1.
  AddAnnotatedVisit(1);  // Visit ID 2.

  ClusterVisit visit_1;
  visit_1.annotated_visit.visit_row.visit_id = 1;
  // URLs and times should be ignored, they'll be retrieved from the 'urls' and
  // 'visits' DBs respectively.
  visit_1.duplicate_visits.push_back(
      {2, GURL{"https://duplicate_visit.com"}, GetRelativeTime(5)});
  // A non-existent duplicate visit shouldn't be returned;
  visit_1.duplicate_visits.push_back(
      {20, GURL{"https://duplicate_visit.com"}, GetRelativeTime(5)});
  // Verify the cluster visits are being flushed out.
  visit_1.url_for_display = u"url_for_display";
  ClusterVisit visit_2;
  visit_2.annotated_visit.visit_row.visit_id = 2;
  // A cluster visit without a corresponding annotated visit shouldn't be
  // returned.
  ClusterVisit visit_3;
  visit_3.annotated_visit.visit_row.visit_id = 3;

  ClusterKeywordData keyword_data_1 = {
      ClusterKeywordData::ClusterKeywordType::kEntityAlias, .4};
  ClusterKeywordData keyword_data_2 = {
      ClusterKeywordData::ClusterKeywordType::kEntityCategory, .6};

  backend_->db_->AddClusters(
      {{ClusterId(0),
        {visit_1, visit_2, visit_3},
        {{u"keyword1", keyword_data_1}, {u"keyword2", keyword_data_2}},
        false,
        u"label"}});

  auto cluster = backend_->GetCluster(ClusterId(1),
                                      /*include_keywords_and_duplicates=*/true);
  VerifyCluster(cluster, {ClusterId(1), {1}});
  EXPECT_EQ(cluster.cluster_id, ClusterId(1));
  EXPECT_EQ(cluster.label, u"label");
  EXPECT_EQ(cluster.visits[0].url_for_display, u"url_for_display");
  // Verify keywords
  EXPECT_EQ(cluster.keyword_to_data_map.size(), 2u);
  EXPECT_EQ(cluster.keyword_to_data_map[u"keyword1"].type,
            ClusterKeywordData::ClusterKeywordType::kEntityAlias);
  EXPECT_EQ(cluster.keyword_to_data_map[u"keyword1"].score, .4f);
  // Only the 1st keyword entity should be preserved.
  EXPECT_EQ(cluster.keyword_to_data_map[u"keyword2"].type,
            ClusterKeywordData::ClusterKeywordType::kEntityCategory);
  EXPECT_EQ(cluster.keyword_to_data_map[u"keyword2"].score, .6f);
  // Verify duplicate visits.
  ASSERT_EQ(cluster.visits[0].duplicate_visits.size(), 1u);
  EXPECT_EQ(cluster.visits[0].duplicate_visits[0].visit_id, 2);
  EXPECT_EQ(
      cluster.visits[0].duplicate_visits[0].url.spec(),
      "https://google.com/1");  // The URL generated by `AddAnnotatedVisit()`.
  EXPECT_EQ(cluster.visits[0].duplicate_visits[0].visit_time,
            GetRelativeTime(1));

  // Verify keywords and duplicates are not returned, but other info is, when
  // the `include_keywords_and_duplicates` param is false.
  cluster = backend_->GetCluster(ClusterId(1), false);
  VerifyCluster(cluster, {ClusterId(1), {2, 1}});
  EXPECT_EQ(cluster.cluster_id, ClusterId(1));
  EXPECT_EQ(cluster.label, u"label");
  EXPECT_EQ(cluster.visits[1].url_for_display, u"url_for_display");
  EXPECT_TRUE(cluster.keyword_to_data_map.empty());
  EXPECT_TRUE(cluster.visits[0].duplicate_visits.empty());
  EXPECT_TRUE(cluster.visits[1].duplicate_visits.empty());

  // Verify non-existent clusters aren't returned.
  VerifyCluster(backend_->GetCluster(ClusterId(2), true), {ClusterId(0)});

  // Verify clusters without valid visits aren't returned. `visit_3` does not
  // exist.
  backend_->db_->AddClusters({{ClusterId(0), {visit_3}, {}, false, u"label"}});
  VerifyCluster(backend_->GetCluster(ClusterId(2), true), {ClusterId(0)});
}

TEST_F(HistoryBackendTest, ReserveNextClusterIdWithVisit_GetCluster) {
  AddAnnotatedVisit(1);
  ClusterVisit visit_1;
  visit_1.annotated_visit.visit_row.visit_id = 1;
  ClusterId cluster_id = backend_->ReserveNextClusterIdWithVisit(visit_1);

  // We call from the DB instead of from the backend since the DB does
  // additional checking around visit count.
  auto cluster = backend_->db_->GetCluster(cluster_id);
  EXPECT_EQ(cluster.cluster_id, cluster_id);
  EXPECT_FALSE(cluster.should_show_on_prominent_ui_surfaces);
  EXPECT_FALSE(cluster.triggerability_calculated);

  VerifyCluster(backend_->GetCluster(cluster_id, false), {cluster_id, {1}});

  ClusterId received_cluster_id = backend_->GetClusterIdContainingVisit(1);
  EXPECT_EQ(received_cluster_id, cluster_id);
}

TEST_F(
    HistoryBackendTest,
    ReserveNextClusterId_AddVisitsToCluster_GetCluster_GetClusterIdContainingVisit) {
  AddAnnotatedVisit(1);
  ClusterVisit visit_1;
  visit_1.annotated_visit.visit_row.visit_id = 1;
  visit_1.url_for_display = u"url_for_display";
  ClusterId cluster_id = backend_->ReserveNextClusterIdWithVisit(visit_1);
  AddAnnotatedVisit(2);
  ClusterVisit visit_2;
  visit_2.annotated_visit.visit_row.visit_id = 2;
  backend_->AddVisitsToCluster(cluster_id, {visit_2});

  VerifyCluster(backend_->GetCluster(cluster_id, false), {cluster_id, {2, 1}});

  ClusterId received_cluster_id = backend_->GetClusterIdContainingVisit(2);
  EXPECT_EQ(received_cluster_id, cluster_id);
}

TEST_F(
    HistoryBackendTest,
    ReserveNextClusterId_AddVisitsToCluster_UpdateClusterTriggerability_GetCluster) {
  AddAnnotatedVisit(1);
  ClusterVisit visit_1;
  visit_1.annotated_visit.visit_row.visit_id = 1;
  // Verify the cluster visits are being flushed out.
  visit_1.url_for_display = u"url_for_display";
  ClusterId cluster_id = backend_->ReserveNextClusterIdWithVisit(visit_1);
  AddAnnotatedVisit(2);
  ClusterVisit visit_2;
  visit_2.annotated_visit.visit_row.visit_id = 2;
  backend_->AddVisitsToCluster(cluster_id, {visit_2});
  Cluster cluster;
  cluster.cluster_id = cluster_id;
  cluster.should_show_on_prominent_ui_surfaces = true;
  cluster.triggerability_calculated = true;
  cluster.keyword_to_data_map[u"keyword1"];
  backend_->UpdateClusterTriggerability({cluster});

  Cluster out_cluster = backend_->GetCluster(cluster_id, true);
  VerifyCluster(out_cluster, {cluster_id, {2, 1}});
  EXPECT_TRUE(out_cluster.should_show_on_prominent_ui_surfaces);
  EXPECT_TRUE(out_cluster.triggerability_calculated);
  EXPECT_EQ(out_cluster.keyword_to_data_map.size(), 1u);
  EXPECT_TRUE(out_cluster.keyword_to_data_map.contains(u"keyword1"));
}

TEST_F(HistoryBackendTest,
       AddVisitToSyncedCluster_GetCluster_UpdateClusterVisit) {
  std::string originator_cache_guid = "originator";
  ClusterId originator_cluster_id = ClusterId(123);

  const ui::PageTransition kLink = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_CHAIN_START |
      ui::PAGE_TRANSITION_CHAIN_END);

  // Add 1 synced visit to cluster.
  VisitRow foreign_visit;
  foreign_visit.visit_time = base::Time::Now();
  foreign_visit.transition = kLink;
  foreign_visit.originator_cache_guid = "originator";
  foreign_visit.is_known_to_sync = true;
  VisitID added_id1 = backend_->AddSyncedVisit(
      GURL("https://some.url"), u"Title", /*hidden=*/false, foreign_visit,
      std::nullopt, std::nullopt);
  history::ClusterVisit cluster_visit;
  cluster_visit.annotated_visit.visit_row = foreign_visit;
  cluster_visit.annotated_visit.visit_row.visit_id = added_id1;
  backend_->AddVisitToSyncedCluster(cluster_visit, originator_cache_guid,
                                    originator_cluster_id);

  ClusterId local_cluster_id =
      backend_->db_->GetClusterIdContainingVisit(added_id1);
  EXPECT_GT(local_cluster_id.value(), 0);

  // Update the cluster visit.
  history::ClusterVisit updated_cluster_visit = cluster_visit;
  updated_cluster_visit.url_for_display = u"displayurl";
  updated_cluster_visit.engagement_score = 10;
  backend_->UpdateClusterVisit(updated_cluster_visit);

  Cluster updated_out_cluster = backend_->GetCluster(
      local_cluster_id, /*include_keywords_and_duplicates=*/false);
  VerifyCluster(updated_out_cluster, {local_cluster_id, {added_id1}});
  EXPECT_EQ(u"displayurl", updated_out_cluster.visits.front().url_for_display);
  EXPECT_EQ(10, updated_out_cluster.visits.front().engagement_score);

  // Add another synced visit to same cluster.
  task_environment_.FastForwardBy(base::Seconds(1));

  VisitRow foreign_visit2;
  foreign_visit2.visit_time = base::Time::Now();
  foreign_visit2.transition = kLink;
  foreign_visit2.originator_cache_guid = "originator";
  foreign_visit2.is_known_to_sync = true;
  VisitID added_id2 = backend_->AddSyncedVisit(
      GURL("https://some.url"), u"Title", /*hidden=*/false, foreign_visit2,
      std::nullopt, std::nullopt);
  history::ClusterVisit cluster_visit2;
  cluster_visit2.annotated_visit.visit_row = foreign_visit2;
  cluster_visit2.annotated_visit.visit_row.visit_id = added_id2;
  backend_->AddVisitToSyncedCluster(cluster_visit2, originator_cache_guid,
                                    originator_cluster_id);

  EXPECT_EQ(backend_->db_->GetClusterIdContainingVisit(added_id2),
            local_cluster_id);

  Cluster out_cluster = backend_->GetCluster(
      local_cluster_id, /*include_keywords_and_duplicates=*/false);
  VerifyCluster(out_cluster, {local_cluster_id, {added_id2, added_id1}});
}

TEST_F(HistoryBackendTest, UpdateClusterVisit_NoClusterAssigned) {
  const ui::PageTransition kLink = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_CHAIN_START |
      ui::PAGE_TRANSITION_CHAIN_END);

  VisitRow foreign_visit;
  foreign_visit.visit_time = base::Time::Now();
  foreign_visit.transition = kLink;
  foreign_visit.originator_cache_guid = "originator";
  foreign_visit.is_known_to_sync = true;
  VisitID added_id1 = backend_->AddSyncedVisit(
      GURL("https://some.url"), u"Title", /*hidden=*/false, foreign_visit,
      std::nullopt, std::nullopt);

  // Attempt to update cluster visit.
  history::ClusterVisit cluster_visit;
  cluster_visit.annotated_visit.visit_row = foreign_visit;
  cluster_visit.annotated_visit.visit_row.visit_id = added_id1;
  cluster_visit.url_for_display = u"displayurl";
  cluster_visit.engagement_score = 10;
  backend_->UpdateClusterVisit(cluster_visit);

  // Cluster visit should not belong to any cluster if no cluster contains the
  // visit to be updated.
  ClusterId local_cluster_id = backend_->db_->GetClusterIdContainingVisit(10);
  EXPECT_EQ(local_cluster_id, ClusterId(0));
}

TEST_F(HistoryBackendTest, GetRedirectChainStart) {
  auto last_visit_time = base::Time::Now();
  const auto add_visit = [&](std::string url_string, VisitID referring_visit,
                             VisitID opener_visit, bool is_redirect) {
    GURL url(url_string);
    EXPECT_TRUE(url.is_valid()) << url_string;
    // Each visit should have a unique `visit_time` to avoid deduping visits so
    // the same URL. The exact times don't matter, but we use increasing values
    // to make the test cases easy to reason about.
    last_visit_time += base::Milliseconds(1);
    // Use `ui::PAGE_TRANSITION_CHAIN_END` to make the visits user visible and
    // included in the `GetAnnotatedVisits()` response, even though they're not
    // actually representing chain end transitions.
    ui::PageTransition transition = ui::PageTransitionFromInt(
        ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_CHAIN_END |
        (is_redirect ? ui::PageTransition::PAGE_TRANSITION_IS_REDIRECT_MASK
                     : ui::PageTransition::PAGE_TRANSITION_CHAIN_START));
    auto ids = backend_->AddPageVisit(
        url, last_visit_time, referring_visit,
        /*external_referrer_url=*/GURL(), transition, false, SOURCE_BROWSED,
        VisitResponseCodeCategory::kNot404, false, opener_visit, true);
    backend_->AddContextAnnotationsForVisit(ids.second,
                                            VisitContextAnnotations());
  };

  // Navigate to 'http://google.com'.
  add_visit("http://google.com", 0, 0, false);
  // It redirects to 'https://www.google.com'.
  add_visit("https://www.google.com", 1, 0, true);
  // Perform a search.
  add_visit("https://www.google.com/query=wiki", 2, 0, false);
  // Navigate to 'https://www.google.com' in a new tab.
  add_visit("https://www.google.com", 0, 0, false);
  // Perform a search
  add_visit("https://www.google.com/query=wiki2", 4, 0, false);
  // Follow a search result link.
  add_visit("https://www.wiki2.org", 5, 0, false);
  // It redirects.
  add_visit("https://www.wiki2.org/home", 6, 0, true);
  // Follow a search result in the first tab.
  add_visit("https://www.wiki.org", 3, 0, false);
  // Open a search result link in a new tab.
  add_visit("https://www.wiki2.org", 0, 6, false);
  // It redirects.
  add_visit("https://www.wiki2.org/home", 9, 0, true);

  // The redirect/referral chain now look like this:
  // 1 ->> 2 -> 3 -> 8
  // 4 -> 5 -> 6 ->> 7
  // where '->' represents a referral, and '->>' represents a redirect.

  struct Expectation {
    VisitID referring_visit;
    VisitID opener_visit;
    VisitID first_redirect;
    VisitID referring_visit_of_redirect_chain_start;
    VisitID opener_visit_of_redirect_chain_start;
  };

  std::vector<Expectation> expectations = {
      {0, 0, 1, 0, 0}, {1, 0, 1, 0, 0}, {2, 0, 3, 2, 0}, {0, 0, 4, 0, 0},
      {4, 0, 5, 4, 0}, {5, 0, 6, 5, 0}, {6, 0, 6, 5, 0}, {3, 0, 8, 3, 0},
      {0, 6, 9, 0, 6}, {9, 0, 9, 0, 6},
  };

  QueryOptions queryOptions;
  queryOptions.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  queryOptions.visit_order = QueryOptions::OLDEST_FIRST;
  auto annotated_visits = backend_->GetAnnotatedVisits(
      queryOptions, /*compute_redirect_chain_start_properties=*/true,
      /*get_unclustered_visits_only=*/false);
  ASSERT_EQ(annotated_visits.size(), expectations.size());
  for (size_t i = 0; i < expectations.size(); ++i) {
    VisitID visit_id = i + 1;
    const auto& expectation = expectations[i];
    VisitRow visit;
    backend_->db_->GetRowForVisit(visit_id, &visit);
    EXPECT_EQ(visit.referring_visit, expectation.referring_visit)
        << "visit id: " << visit_id;
    EXPECT_EQ(visit.opener_visit, expectation.opener_visit)
        << "visit id: " << visit_id;

    // Verify `GetRedirectChainStart()`.
    auto first_redirect = backend_->GetRedirectChainStart(visit);
    EXPECT_EQ(first_redirect.visit_id, expectation.first_redirect)
        << "visit id: " << visit_id;

    // Verify `GetAnnotatedVisits()`.
    const auto& annotated_visit = annotated_visits[i];
    EXPECT_EQ(annotated_visit.visit_row.visit_id, visit_id)
        << "visit id: " << visit_id;
    EXPECT_EQ(annotated_visit.referring_visit_of_redirect_chain_start,
              expectation.referring_visit_of_redirect_chain_start)
        << "visit id: " << visit_id;
    EXPECT_EQ(annotated_visit.opener_visit_of_redirect_chain_start,
              expectation.opener_visit_of_redirect_chain_start)
        << "visit id: " << visit_id;
  }

  // Now, explicitly do not set the redirect chain start.
  auto annotated_visits_no_redirect = backend_->GetAnnotatedVisits(
      queryOptions, /*compute_redirect_chain_start_properties=*/false,
      /*get_unclustered_visits_only=*/false);
  ASSERT_EQ(annotated_visits_no_redirect.size(), expectations.size());
  for (size_t i = 0; i < expectations.size(); ++i) {
    VisitID visit_id = i + 1;
    const auto& expectation = expectations[i];
    VisitRow visit;
    backend_->db_->GetRowForVisit(visit_id, &visit);
    EXPECT_EQ(visit.referring_visit, expectation.referring_visit)
        << "visit id: " << visit_id;
    EXPECT_EQ(visit.opener_visit, expectation.opener_visit)
        << "visit id: " << visit_id;

    // Verify `GetRedirectChainStart()`.
    auto first_redirect = backend_->GetRedirectChainStart(visit);
    EXPECT_EQ(first_redirect.visit_id, expectation.first_redirect)
        << "visit id: " << visit_id;

    // Verify `GetAnnotatedVisits()`. Redirect chain start visits should not be
    // set.
    const auto& annotated_visit = annotated_visits_no_redirect[i];
    EXPECT_EQ(annotated_visit.visit_row.visit_id, visit_id)
        << "visit id: " << visit_id;
    EXPECT_EQ(annotated_visit.referring_visit_of_redirect_chain_start, 0)
        << "visit id: " << visit_id;
    EXPECT_EQ(annotated_visit.opener_visit_of_redirect_chain_start, 0)
        << "visit id: " << visit_id;
  }
}

TEST_F(HistoryBackendTest, GetRedirectChain) {
  const auto add_visit_chain = [&](std::vector<std::string> urls,
                                   base::Time visit_time,
                                   VisitID referring_visit) {
    std::vector<VisitID> ids;
    for (size_t i = 0; i < urls.size(); i++) {
      int transition = ui::PAGE_TRANSITION_TYPED;
      if (i == 0) {
        transition |= ui::PAGE_TRANSITION_CHAIN_START;
      }
      if (i == urls.size() - 1) {
        transition |= ui::PAGE_TRANSITION_CHAIN_END;
      } else {
        transition |= ui::PAGE_TRANSITION_SERVER_REDIRECT;
      }
      auto url_and_visit_id = backend_->AddPageVisit(
          GURL(urls[i]), visit_time, referring_visit,
          /*external_referrer_url=*/GURL(),
          ui::PageTransitionFromInt(transition), false, SOURCE_BROWSED,
          VisitResponseCodeCategory::kNot404, false, 0, true);
      ids.push_back(url_and_visit_id.second);

      referring_visit = url_and_visit_id.second;
    }

    return ids;
  };

  base::Time time1 = base::Time::Now();
  base::Time time2 = time1 + base::Minutes(1);
  base::Time time3 = time2 + base::Minutes(2);

  // Create visits: A single visit (no redirects), and a 2-entry redirect chain
  // which further refers to another 3-entry redirect chain.
  std::vector<VisitID> chain1_ids =
      add_visit_chain({"https://url.com"}, time1, 0);
  std::vector<VisitID> chain2_ids =
      add_visit_chain({"https://chain2a.com", "https://chain2b.com"}, time2, 0);
  std::vector<VisitID> chain3_ids = add_visit_chain(
      {"https://chain3a.com", "https://chain3b.com", "https://chain3c.com"},
      time3, chain2_ids.back());

  ASSERT_EQ(chain1_ids.size(), 1u);
  ASSERT_EQ(chain2_ids.size(), 2u);
  ASSERT_EQ(chain3_ids.size(), 3u);

  // Querying the redirect chain for the individual visit should just return
  // that one visit.
  VisitRow visit1;
  backend_->db_->GetRowForVisit(chain1_ids.back(), &visit1);
  VisitVector chain1 = backend_->GetRedirectChain(visit1);
  ASSERT_EQ(chain1.size(), 1u);
  EXPECT_EQ(chain1[0].visit_id, chain1_ids[0]);

  // Querying the chains should return the full chains, but only as linked by
  // redirects (not by referrals).
  VisitRow chain2end;
  backend_->db_->GetRowForVisit(chain2_ids.back(), &chain2end);
  VisitVector chain2 = backend_->GetRedirectChain(chain2end);
  ASSERT_EQ(chain2.size(), 2u);
  EXPECT_EQ(chain2[0].visit_id, chain2_ids[0]);
  EXPECT_EQ(chain2[1].visit_id, chain2_ids[1]);

  VisitRow chain3end;
  backend_->db_->GetRowForVisit(chain3_ids.back(), &chain3end);
  VisitVector chain3 = backend_->GetRedirectChain(chain3end);
  ASSERT_EQ(chain3.size(), 3u);
  EXPECT_EQ(chain3[0].visit_id, chain3_ids[0]);
  EXPECT_EQ(chain3[1].visit_id, chain3_ids[1]);
  EXPECT_EQ(chain3[2].visit_id, chain3_ids[2]);
}

TEST_F(HistoryBackendTest, AddSyncedVisitAddsOnlyValidURLs) {
  const ui::PageTransition kLink = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_CHAIN_START |
      ui::PAGE_TRANSITION_CHAIN_END);

  // Note: Per AddSyncedVisit() preconditions (DCHECKs), the passed visit MUST
  // have visit_time, originator_cache_guid, and is_known_to_sync, but MUST NOT
  // have visit_id or url_id.

  // First, try to add some visits with unwanted URLs. These should *not* get
  // added to the DB.
  // Note that in this test, all valid URLs except "chrome://" ones are
  // considered valid; see HistoryBackendTestDelegate::CanAddURL.
  VisitRow foreign_visit;
  foreign_visit.visit_time = base::Time::Now();
  foreign_visit.transition = kLink;
  foreign_visit.originator_cache_guid = "originator";
  foreign_visit.is_known_to_sync = true;
  EXPECT_EQ(kInvalidVisitID,
            backend_->AddSyncedVisit(GURL("chrome://settings"), u"Settings",
                                     /*hidden=*/false, foreign_visit,
                                     std::nullopt, std::nullopt));
  EXPECT_EQ(kInvalidVisitID,
            backend_->AddSyncedVisit(GURL("Not a URL at all"), u"Title",
                                     /*hidden=*/false, foreign_visit,
                                     std::nullopt, std::nullopt));

  // A regular old URL should get added successfully.
  VisitID added_id = backend_->AddSyncedVisit(
      GURL("https://some.url"), u"Title", /*hidden=*/false, foreign_visit,
      std::nullopt, std::nullopt);
  EXPECT_NE(added_id, kInvalidVisitID);
  VisitRow added_visit;
  EXPECT_TRUE(backend_->GetVisitByID(added_id, &added_visit));
  EXPECT_EQ(foreign_visit.visit_time, added_visit.visit_time);
  EXPECT_TRUE(ui::PageTransitionTypeIncludingQualifiersIs(
      foreign_visit.transition, added_visit.transition));
  EXPECT_EQ(foreign_visit.originator_cache_guid,
            added_visit.originator_cache_guid);
  EXPECT_TRUE(added_visit.is_known_to_sync);
}

TEST_F(HistoryBackendTest, AddSyncedVisitWritesIsKnownToSync) {
  VisitRow foreign_visit;
  foreign_visit.visit_time = base::Time::Now();
  foreign_visit.originator_cache_guid = "originator";
  foreign_visit.is_known_to_sync = true;

  VisitID added_id = backend_->AddSyncedVisit(
      GURL("https://some.url"), u"Title", /*hidden=*/false, foreign_visit,
      std::nullopt, std::nullopt);
  ASSERT_NE(added_id, kInvalidVisitID);
  VisitRow added_visit;
  ASSERT_TRUE(backend_->GetVisitByID(added_id, &added_visit));
  EXPECT_TRUE(added_visit.is_known_to_sync);
}

TEST_F(HistoryBackendTest, GetIsUrlKnownToSync) {
  // Visit a url multiple times for setup.
  GURL url("http://www.google.com");
  std::vector<VisitInfo> visits_info;
  visits_info.emplace_back(base::Time::Now() - base::Days(5),
                           ui::PAGE_TRANSITION_LINK);
  visits_info.emplace_back(base::Time::Now() - base::Days(1),
                           ui::PAGE_TRANSITION_LINK);
  visits_info.emplace_back(base::Time::Now(), ui::PAGE_TRANSITION_LINK);
  AddVisits(url, visits_info, SOURCE_BROWSED);

  // Get visit and row info from database.
  VisitVector visit_vector;
  URLRow row;
  URLID url_id = backend_->db()->GetRowForURL(url, &row);
  ASSERT_TRUE(backend_->db()->GetVisitsForURL(url_id, &visit_vector));

  // Verify that none of the visits are yet known to sync.
  bool is_url_known_to_sync;
  ASSERT_TRUE(backend_->GetIsUrlKnownToSync(url_id, &is_url_known_to_sync));
  EXPECT_FALSE(is_url_known_to_sync);

  // Mark the 2nd visit as known to sync and verify.
  backend_->MarkVisitAsKnownToSync(visit_vector[1].visit_id);
  ASSERT_TRUE(backend_->GetIsUrlKnownToSync(url_id, &is_url_known_to_sync));
  EXPECT_TRUE(is_url_known_to_sync);
}

#if BUILDFLAG(IS_IOS)
TEST_F(HistoryBackendTest,
       UpdateVisitReferrerOpenerIDs_DoesNotDoubleCountVisitInSegments) {
  backend_->SetCanAddForeignVisitsToSegments(true);

  SyncDeviceInfoMap sync_device_info =
      MakeSyncDeviceInfo({"foreign"}, {}, "local");

  backend_->SetSyncDeviceInfo(std::move(sync_device_info));
  backend_->SetLocalDeviceOriginatorCacheGuid("local");

  VisitRow foreign_visit_1;
  foreign_visit_1.visit_time = base::Time::Now();
  foreign_visit_1.transition = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_CHAIN_START |
      ui::PAGE_TRANSITION_CHAIN_END);
  foreign_visit_1.originator_cache_guid = "foreign";
  foreign_visit_1.is_known_to_sync = true;
  foreign_visit_1.consider_for_ntp_most_visited = true;

  VisitID foreign_visit_1_id = backend_->AddSyncedVisit(
      GURL("https://some.url"), u"Title", /*hidden=*/false, foreign_visit_1,
      std::nullopt, std::nullopt);

  const ui::PageTransition kLink = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_CHAIN_START |
      ui::PAGE_TRANSITION_CHAIN_END);

  VisitRow foreign_visit_2;
  foreign_visit_2.visit_time = base::Time::Now();
  foreign_visit_2.referring_visit = foreign_visit_1_id;
  foreign_visit_2.transition = kLink;
  foreign_visit_2.originator_cache_guid = "foreign";
  foreign_visit_2.is_known_to_sync = true;
  foreign_visit_2.consider_for_ntp_most_visited = true;

  backend_->AddSyncedVisit(GURL("https://foobar.url"), u"Foobar",
                           /*hidden=*/false, foreign_visit_2, std::nullopt,
                           std::nullopt);

  // Check that the visits were added.
  VisitVector all_visits;
  backend_->db_->GetAllVisitsInRange(base::Time(), base::Time(), kNoAppIdFilter,
                                     0, &all_visits);
  ASSERT_EQ(2U, all_visits.size());

  // Segments exist for both visits.
  EXPECT_TRUE(HasSegmentWithID(all_visits[0].segment_id));
  EXPECT_TRUE(HasSegmentWithID(all_visits[1].segment_id));

  // The visits belong to the same segment.
  EXPECT_EQ(all_visits[0].segment_id, all_visits[1].segment_id);
  EXPECT_EQ(TotalNumVisitsForSegment(all_visits[0].segment_id), 2);

  // Re-assign the second visit's referrer, which updates segments.
  backend_->UpdateVisitReferrerOpenerIDs(all_visits[1].visit_id, 0, 0);

  VisitVector updated_visits;
  backend_->db_->GetAllVisitsInRange(base::Time(), base::Time(), kNoAppIdFilter,
                                     0, &updated_visits);

  // The second visit no longer belongs to a segment, so the number of visits
  // is decremented.
  EXPECT_NE(updated_visits[0].segment_id, updated_visits[1].segment_id);
  EXPECT_EQ(updated_visits[1].segment_id, 0);
  EXPECT_EQ(TotalNumVisitsForSegment(updated_visits[0].segment_id), 1);
  EXPECT_EQ(TotalNumVisitsForSegment(updated_visits[1].segment_id), 0);
}

TEST_F(HistoryBackendTest,
       UpdateSyncedVisit_DoesNotDoubleCountVisitInSegments) {
  backend_->SetCanAddForeignVisitsToSegments(true);

  SyncDeviceInfoMap sync_device_info =
      MakeSyncDeviceInfo({"foreign"}, {}, "local");

  backend_->SetSyncDeviceInfo(std::move(sync_device_info));
  backend_->SetLocalDeviceOriginatorCacheGuid("local");

  VisitRow foreign_visit_1;
  foreign_visit_1.visit_time = base::Time::Now();
  foreign_visit_1.transition = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_CHAIN_START |
      ui::PAGE_TRANSITION_CHAIN_END);
  foreign_visit_1.originator_cache_guid = "foreign";
  foreign_visit_1.is_known_to_sync = true;
  foreign_visit_1.consider_for_ntp_most_visited = true;

  VisitID foreign_visit_1_id = backend_->AddSyncedVisit(
      GURL("https://some.url"), u"Title", /*hidden=*/false, foreign_visit_1,
      std::nullopt, std::nullopt);

  const ui::PageTransition kLink = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_CHAIN_START |
      ui::PAGE_TRANSITION_CHAIN_END);

  VisitRow foreign_visit_2;
  foreign_visit_2.visit_time = base::Time::Now();
  foreign_visit_2.referring_visit = foreign_visit_1_id;
  foreign_visit_2.transition = kLink;
  foreign_visit_2.originator_cache_guid = "foreign";
  foreign_visit_2.is_known_to_sync = true;
  foreign_visit_2.consider_for_ntp_most_visited = true;

  backend_->AddSyncedVisit(GURL("https://foobar.url"), u"Foobar",
                           /*hidden=*/false, foreign_visit_2, std::nullopt,
                           std::nullopt);

  // Check that the visits were added.
  VisitVector all_visits;
  backend_->db_->GetAllVisitsInRange(base::Time(), base::Time(), kNoAppIdFilter,
                                     0, &all_visits);
  ASSERT_EQ(2U, all_visits.size());

  // Segments exist for both visits.
  EXPECT_TRUE(HasSegmentWithID(all_visits[0].segment_id));
  EXPECT_TRUE(HasSegmentWithID(all_visits[1].segment_id));

  // The visits belong to the same segment.
  EXPECT_EQ(all_visits[0].segment_id, all_visits[1].segment_id);
  EXPECT_EQ(TotalNumVisitsForSegment(all_visits[0].segment_id), 2);

  foreign_visit_2.transition = ui::PAGE_TRANSITION_TYPED;
  backend_->UpdateSyncedVisit(GURL("https://foobar.url"), u"Foobar",
                              /*hidden=*/false, foreign_visit_2, std::nullopt,
                              std::nullopt);

  VisitVector updated_visits;
  backend_->db_->GetAllVisitsInRange(base::Time(), base::Time(), kNoAppIdFilter,
                                     0, &updated_visits);

  // The second visit no longer belongs to the segment, so the number of visits
  // is decremented.
  EXPECT_NE(updated_visits[0].segment_id, updated_visits[1].segment_id);
  EXPECT_EQ(TotalNumVisitsForSegment(updated_visits[0].segment_id), 1);
  EXPECT_EQ(TotalNumVisitsForSegment(updated_visits[1].segment_id), 1);
}

TEST_F(HistoryBackendTest,
       AddSyncedVisit_AddsVisitWithValidOriginatorCacheGuidToSegments) {
  backend_->SetCanAddForeignVisitsToSegments(true);

  SyncDeviceInfoMap sync_device_info =
      MakeSyncDeviceInfo({"foreign"}, {}, "local");

  backend_->SetSyncDeviceInfo(std::move(sync_device_info));
  backend_->SetLocalDeviceOriginatorCacheGuid("local");

  VisitRow foreign_visit;
  foreign_visit.visit_time = base::Time::Now();
  foreign_visit.transition = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_CHAIN_START |
      ui::PAGE_TRANSITION_CHAIN_END);
  foreign_visit.originator_cache_guid = "foreign";
  foreign_visit.is_known_to_sync = true;
  foreign_visit.consider_for_ntp_most_visited = true;

  VisitID added_id = backend_->AddSyncedVisit(
      GURL("https://some.url"), u"Title", /*hidden=*/false, foreign_visit,
      std::nullopt, std::nullopt);

  ASSERT_NE(added_id, kInvalidVisitID);

  VisitRow added_visit;

  ASSERT_TRUE(backend_->GetVisitByID(added_id, &added_visit));
  EXPECT_TRUE(added_visit.consider_for_ntp_most_visited);

  // The visit belongs to a segment.
  EXPECT_NE(added_visit.segment_id, 0);
}

TEST_F(
    HistoryBackendTest,
    AddSyncedVisit_DoesNotAddVisitToSegmentsWithMissingForeignDeviceInformation) {
  backend_->SetCanAddForeignVisitsToSegments(true);

  SyncDeviceInfoMap sync_device_info = MakeSyncDeviceInfo({}, {}, "local");
  sync_device_info["foreign-invalid"] =
      std::make_pair(syncer::DeviceInfo::OsType::kAndroid,
                     syncer::DeviceInfo::FormFactor::kTablet);

  backend_->SetSyncDeviceInfo(std::move(sync_device_info));
  backend_->SetLocalDeviceOriginatorCacheGuid("local");

  VisitRow foreign_visit;
  foreign_visit.visit_time = base::Time::Now();
  foreign_visit.transition = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_CHAIN_START |
      ui::PAGE_TRANSITION_CHAIN_END);
  foreign_visit.originator_cache_guid = "foreign-invalid";
  foreign_visit.is_known_to_sync = true;
  foreign_visit.consider_for_ntp_most_visited = true;

  VisitID added_id = backend_->AddSyncedVisit(
      GURL("https://some.url"), u"Title", /*hidden=*/false, foreign_visit,
      std::nullopt, std::nullopt);

  ASSERT_NE(added_id, kInvalidVisitID);

  VisitRow added_visit;

  ASSERT_TRUE(backend_->GetVisitByID(added_id, &added_visit));
  EXPECT_TRUE(added_visit.consider_for_ntp_most_visited);

  // The visit does not belong to a segment because its originator_cache_guid
  // isn't known.
  EXPECT_EQ(added_visit.segment_id, 0);
}

TEST_F(
    HistoryBackendTest,
    AddSyncedVisit_DoesNotAddVisitToSegmentsWithInvalidLocalDeviceInformation) {
  backend_->SetCanAddForeignVisitsToSegments(true);

  SyncDeviceInfoMap sync_device_info = MakeSyncDeviceInfo({"foreign"}, {});
  sync_device_info["local-invalid"] =
      std::make_pair(syncer::DeviceInfo::OsType::kIOS,
                     syncer::DeviceInfo::FormFactor::kTablet);

  backend_->SetSyncDeviceInfo(std::move(sync_device_info));
  backend_->SetLocalDeviceOriginatorCacheGuid("local-invalid");

  VisitRow foreign_visit;
  foreign_visit.visit_time = base::Time::Now();
  foreign_visit.transition = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_CHAIN_START |
      ui::PAGE_TRANSITION_CHAIN_END);
  foreign_visit.originator_cache_guid = "foreign";
  foreign_visit.is_known_to_sync = true;
  foreign_visit.consider_for_ntp_most_visited = true;

  VisitID added_id = backend_->AddSyncedVisit(
      GURL("https://some.url"), u"Title", /*hidden=*/false, foreign_visit,
      std::nullopt, std::nullopt);

  ASSERT_NE(added_id, kInvalidVisitID);

  VisitRow added_visit;

  ASSERT_TRUE(backend_->GetVisitByID(added_id, &added_visit));
  EXPECT_TRUE(added_visit.consider_for_ntp_most_visited);

  // The foreign visit does not belong to a segment because the local device
  // information is invalid.
  EXPECT_EQ(added_visit.segment_id, 0);
}

TEST_F(HistoryBackendTest,
       AddSyncedVisit_DoesNotAddVisitToSegmentsWithInvalidDeviceInformation) {
  backend_->SetCanAddForeignVisitsToSegments(true);

  SyncDeviceInfoMap sync_device_info = MakeSyncDeviceInfo({}, {});
  sync_device_info["foreign-invalid"] =
      std::make_pair(syncer::DeviceInfo::OsType::kAndroid,
                     syncer::DeviceInfo::FormFactor::kTablet);
  sync_device_info["local-invalid"] =
      std::make_pair(syncer::DeviceInfo::OsType::kIOS,
                     syncer::DeviceInfo::FormFactor::kTablet);

  backend_->SetSyncDeviceInfo(std::move(sync_device_info));
  backend_->SetLocalDeviceOriginatorCacheGuid("local-invalid");

  VisitRow foreign_visit;
  foreign_visit.visit_time = base::Time::Now();
  foreign_visit.transition = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_CHAIN_START |
      ui::PAGE_TRANSITION_CHAIN_END);
  foreign_visit.originator_cache_guid = "foreign-invalid";
  foreign_visit.is_known_to_sync = true;
  foreign_visit.consider_for_ntp_most_visited = true;

  VisitID added_id = backend_->AddSyncedVisit(
      GURL("https://some.url"), u"Title", /*hidden=*/false, foreign_visit,
      std::nullopt, std::nullopt);

  ASSERT_NE(added_id, kInvalidVisitID);

  VisitRow added_visit;

  ASSERT_TRUE(backend_->GetVisitByID(added_id, &added_visit));
  EXPECT_TRUE(added_visit.consider_for_ntp_most_visited);

  // The visit does not belong to a segment.
  EXPECT_EQ(added_visit.segment_id, 0);
}
#endif

TEST_F(HistoryBackendTest, DeleteAllForeignVisitsDoesNotDeleteLocalVisits) {
  const ui::PageTransition kLink = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_CHAIN_START |
      ui::PAGE_TRANSITION_CHAIN_END);

  const base::Time initial_time = base::Time::Now();

  // Setup: Add some visits, both local and foreign.

  VisitID local_visit_id1 =
      backend_
          ->AddPageVisit(GURL("https://local1.url"), base::Time::Now(),
                         /*referring_visit=*/kInvalidVisitID,
                         /*external_referrer_url=*/GURL(), kLink,
                         /*hidden=*/false, SOURCE_BROWSED,
                         VisitResponseCodeCategory::kNot404,
                         /*should_increment_typed_count=*/false,
                         /*opener_visit=*/kInvalidVisitID,
                         /*consider_for_ntp_most_visited=*/true)
          .second;

  task_environment_.FastForwardBy(base::Seconds(1));

  VisitRow foreign_visit1;
  foreign_visit1.visit_time = base::Time::Now();
  foreign_visit1.transition = kLink;
  foreign_visit1.originator_cache_guid = "originator";
  foreign_visit1.is_known_to_sync = true;
  VisitID foreign_visit_id1 = backend_->AddSyncedVisit(
      GURL("https://remote1.url"), u"Title 1", /*hidden=*/false, foreign_visit1,
      std::nullopt, std::nullopt);

  task_environment_.FastForwardBy(base::Seconds(1));

  VisitID local_visit_id2 =
      backend_
          ->AddPageVisit(GURL("https://local2.url"), base::Time::Now(),
                         /*referring_visit=*/kInvalidVisitID,
                         /*external_referrer_url=*/GURL(), kLink,
                         /*hidden=*/false, SOURCE_BROWSED,
                         VisitResponseCodeCategory::kNot404,
                         /*should_increment_typed_count=*/false,
                         /*opener_visit=*/kInvalidVisitID,
                         /*consider_for_ntp_most_visited=*/true)
          .second;

  task_environment_.FastForwardBy(base::Seconds(1));

  VisitRow foreign_visit2;
  foreign_visit2.visit_time = base::Time::Now();
  foreign_visit2.transition = kLink;
  foreign_visit2.originator_cache_guid = "originator";
  foreign_visit2.is_known_to_sync = true;
  VisitID foreign_visit_id2 = backend_->AddSyncedVisit(
      GURL("https://remote2.url"), u"Title 2", /*hidden=*/true, foreign_visit2,
      std::nullopt, std::nullopt);

  task_environment_.FastForwardBy(base::Seconds(1));

  // Setup finished - verify that the visits are there.
  {
    VisitVector visits;
    backend_->db()->GetAllVisitsInRange(initial_time, base::Time::Now(),
                                        kNoAppIdFilter, /*max_results=*/5,
                                        &visits);
    ASSERT_THAT(visits, UnorderedElementsAre(HasVisitID(local_visit_id1),
                                             HasVisitID(local_visit_id2),
                                             HasVisitID(foreign_visit_id1),
                                             HasVisitID(foreign_visit_id2)));
  }

  // Main test body: Instruct backend to delete foreign visits.
  backend_->DeleteAllForeignVisitsAndResetIsKnownToSync();
  // The deletions happens asynchronously, so wait for it to complete.
  task_environment_.RunUntilIdle();

  // Ensure delete notifications were propagated with the correct reason.
  ASSERT_EQ(1u, urls_deleted_notifications().size());
  EXPECT_EQ(DeletionInfo::Reason::kDeleteAllForeignVisits,
            urls_deleted_notifications()[0].deletion_reason());

  // Make sure the foreign visits (and only those) got deleted.
  {
    VisitVector visits;
    backend_->db()->GetAllVisitsInRange(initial_time, base::Time::Now(),
                                        kNoAppIdFilter, /*max_results=*/5,
                                        &visits);
    ASSERT_THAT(visits, UnorderedElementsAre(HasVisitID(local_visit_id1),
                                             HasVisitID(local_visit_id2)));
  }
}

TEST_F(HistoryBackendTest, DeleteAllForeignVisitsWorksInBatches) {
  const ui::PageTransition kLink = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_CHAIN_START |
      ui::PAGE_TRANSITION_CHAIN_END);

  const int visits_per_batch =
      HistoryBackend::GetForeignVisitsToDeletePerBatchForTest();
  const int total_visits = visits_per_batch + 5;

  const base::Time initial_time = base::Time::Now();

  // Setup: Add enough foreign visits that they'll need more than one batch to
  // delete.
  for (int i = 0; i < visits_per_batch + 5; ++i) {
    VisitRow foreign_visit;
    foreign_visit.visit_time = base::Time::Now();
    foreign_visit.transition = kLink;
    foreign_visit.originator_cache_guid = "originator";
    foreign_visit.is_known_to_sync = true;
    backend_->AddSyncedVisit(GURL("https://remote.url"), /*title=*/u"",
                             /*hidden=*/false, foreign_visit, std::nullopt,
                             std::nullopt);

    task_environment_.FastForwardBy(base::Seconds(1));
  }

  // Setup finished - verify that the visits are there.
  {
    VisitVector visits;
    backend_->db()->GetAllVisitsInRange(
        initial_time, base::Time::Now(), kNoAppIdFilter,
        /*max_results=*/total_visits + 1, &visits);
    ASSERT_EQ(static_cast<int>(visits.size()), total_visits);
  }

  // Instruct the backend to delete foreign visits.
  backend_->DeleteAllForeignVisitsAndResetIsKnownToSync();

  // Wait for the deletions to happen.
  task_environment_.RunUntilIdle();

  // Ensure delete notifications were propagated with the correct reason.
  ASSERT_EQ(2u, urls_deleted_notifications().size());
  EXPECT_EQ(DeletionInfo::Reason::kDeleteAllForeignVisits,
            urls_deleted_notifications()[0].deletion_reason());

  // Make sure that all the foreign visits got deleted.
  {
    VisitVector visits;
    backend_->db()->GetAllVisitsInRange(
        initial_time, base::Time::Now(), kNoAppIdFilter,
        /*max_results=*/total_visits + 1, &visits);
    EXPECT_TRUE(visits.empty());
  }
}

// Regression test for crbug.com/354474887.
TEST_F(HistoryBackendTest, DeleteAllForeignVisitsPendingAtShutdown) {
  const ui::PageTransition kLink = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_CHAIN_START |
      ui::PAGE_TRANSITION_CHAIN_END);

  const int visits_per_batch =
      HistoryBackend::GetForeignVisitsToDeletePerBatchForTest();
  const int total_visits = visits_per_batch + 5;

  const base::Time initial_time = base::Time::Now();

  // Setup: Add enough foreign visits that they'll need more than one batch to
  // delete.
  for (int i = 0; i < visits_per_batch + 5; ++i) {
    VisitRow foreign_visit;
    foreign_visit.visit_time = base::Time::Now();
    foreign_visit.transition = kLink;
    foreign_visit.originator_cache_guid = "originator";
    foreign_visit.is_known_to_sync = true;
    backend_->AddSyncedVisit(GURL("https://remote.url"), /*title=*/u"",
                             /*hidden=*/false, foreign_visit, std::nullopt,
                             std::nullopt);

    task_environment_.FastForwardBy(base::Seconds(1));
  }

  // Setup finished - verify that the visits are there.
  {
    VisitVector visits;
    backend_->db()->GetAllVisitsInRange(
        initial_time, base::Time::Now(), kNoAppIdFilter,
        /*max_results=*/total_visits + 1, &visits);
    ASSERT_EQ(static_cast<int>(visits.size()), total_visits);
  }

  // Instruct the backend to delete foreign visits.
  backend_->DeleteAllForeignVisitsAndResetIsKnownToSync();

  // The first batch of visits got deleted immediately, and a task got posted
  // to delete the next batch. Ensure that some foreign visits are left.
  {
    VisitVector visits;
    backend_->db()->GetSomeForeignVisits(std::numeric_limits<VisitID>::max(), 1,
                                         &visits);
    ASSERT_FALSE(visits.empty());
  }
  // Before the next task can run (i.e. before the deletion is completed), shut
  // down the backend.
  backend_->Closing();
  backend_.reset();
  // Note that since the backend is refcounted, it might not actually be
  // destroyed yet.

  // Let any remaining tasks run.
  task_environment_.RunUntilIdle();
  // This should not cause any (D)CHECK failures.
}

TEST_F(HistoryBackendTest, DeleteAllForeignVisitsDoesNotDeleteFutureVisits) {
  const ui::PageTransition kLink = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_CHAIN_START |
      ui::PAGE_TRANSITION_CHAIN_END);

  const base::Time initial_time = base::Time::Now();

  // Setup: Add some foreign visits.
  for (int i = 0; i < 5; ++i) {
    VisitRow foreign_visit;
    foreign_visit.visit_time = base::Time::Now();
    foreign_visit.transition = kLink;
    foreign_visit.originator_cache_guid = "originator";
    foreign_visit.is_known_to_sync = true;
    backend_->AddSyncedVisit(GURL("https://remote.url"), /*title=*/u"",
                             /*hidden=*/false, foreign_visit, std::nullopt,
                             std::nullopt);

    task_environment_.FastForwardBy(base::Seconds(1));
  }

  // Setup finished - verify that the visits are there.
  {
    VisitVector visits;
    backend_->db()->GetAllVisitsInRange(initial_time, base::Time::Now(),
                                        kNoAppIdFilter, /*max_results=*/10,
                                        &visits);
    ASSERT_EQ(visits.size(), 5u);
  }

  // Instruct the backend to delete foreign visits.
  backend_->DeleteAllForeignVisitsAndResetIsKnownToSync();

  // Before the actual (async) deletion happens, add some more foreign visits.
  // These should *not* be affected by the previous DeleteAllForeignVisits()
  // call!
  std::vector<VisitID> new_foreign_visit_ids;
  for (int i = 0; i < 5; ++i) {
    VisitRow foreign_visit;
    foreign_visit.visit_time = base::Time::Now();
    foreign_visit.transition = kLink;
    foreign_visit.originator_cache_guid = "originator";
    foreign_visit.is_known_to_sync = true;
    new_foreign_visit_ids.push_back(backend_->AddSyncedVisit(
        GURL("https://remote.url"), /*title=*/u"",
        /*hidden=*/false, foreign_visit, std::nullopt, std::nullopt));

    task_environment_.FastForwardBy(base::Seconds(1));
  }

  // Wait for the scheduled deletions to happen.
  task_environment_.RunUntilIdle();

  // Make sure that (only) the visits added after the DeleteAllForeignVisits()
  // call remain.
  {
    VisitVector visits;
    backend_->db()->GetAllVisitsInRange(initial_time, base::Time::Now(),
                                        kNoAppIdFilter, /*max_results=*/10,
                                        &visits);
    std::vector<VisitID> remaining_visit_ids;
    for (const VisitRow& visit : visits) {
      remaining_visit_ids.push_back(visit.visit_id);
    }
    EXPECT_THAT(remaining_visit_ids,
                UnorderedElementsAreArray(new_foreign_visit_ids));
  }
}

TEST_F(HistoryBackendTest, DeleteAllForeignVisitsAlsoDeletesChains) {
  const ui::PageTransition kChainStart = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_CHAIN_START);
  const ui::PageTransition kChainMiddle = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_SERVER_REDIRECT);
  const ui::PageTransition kChainEnd = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_SERVER_REDIRECT |
      ui::PAGE_TRANSITION_CHAIN_END);

  const base::Time initial_time = base::Time::Now();

  VisitRow foreign_visit;
  foreign_visit.visit_time = base::Time::Now();
  foreign_visit.originator_cache_guid = "originator";
  foreign_visit.is_known_to_sync = true;

  foreign_visit.transition = kChainStart;
  VisitID id_start = backend_->AddSyncedVisit(
      GURL("https://remote1.url"), /*title=*/u"",
      /*hidden=*/false, foreign_visit, std::nullopt, std::nullopt);

  foreign_visit.transition = kChainMiddle;
  foreign_visit.referring_visit = id_start;
  VisitID id_mid = backend_->AddSyncedVisit(
      GURL("https://remote2.url"), /*title=*/u"",
      /*hidden=*/false, foreign_visit, std::nullopt, std::nullopt);

  foreign_visit.transition = kChainEnd;
  foreign_visit.referring_visit = id_mid;
  backend_->AddSyncedVisit(GURL("https://remote3.url"), /*title=*/u"",
                           /*hidden=*/false, foreign_visit, std::nullopt,
                           std::nullopt);

  task_environment_.FastForwardBy(base::Seconds(1));

  // Setup finished - verify that the visits are there.
  {
    VisitVector visits;
    backend_->db()->GetAllVisitsInRange(initial_time, base::Time::Now(),
                                        kNoAppIdFilter, /*max_results=*/10,
                                        &visits);
    ASSERT_EQ(visits.size(), 3u);
  }

  // Instruct the backend to delete foreign visits.
  backend_->DeleteAllForeignVisitsAndResetIsKnownToSync();

  // Wait for the scheduled deletions to happen.
  task_environment_.RunUntilIdle();

  // Make sure that all of the visits are gone.
  {
    VisitVector visits;
    backend_->db()->GetAllVisitsInRange(initial_time, base::Time::Now(),
                                        kNoAppIdFilter, /*max_results=*/10,
                                        &visits);
    EXPECT_TRUE(visits.empty());
  }
}

TEST_F(HistoryBackendTest, DeleteAllForeignVisitsResetsIsKnownToSyncFlag) {
  const ui::PageTransition kLink = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_CHAIN_START |
      ui::PAGE_TRANSITION_CHAIN_END);

  const base::Time initial_time = base::Time::Now();

  // Setup: Add two local visits.
  VisitID local_visit_id1 =
      backend_
          ->AddPageVisit(GURL("https://local1.url"), base::Time::Now(),
                         /*referring_visit=*/kInvalidVisitID,
                         /*external_referrer_url=*/GURL(), kLink,
                         /*hidden=*/false, SOURCE_BROWSED,
                         VisitResponseCodeCategory::kNot404,
                         /*should_increment_typed_count=*/false,
                         /*opener_visit=*/kInvalidVisitID,
                         /*consider_for_ntp_most_visited=*/true)
          .second;

  task_environment_.FastForwardBy(base::Seconds(1));

  // Modify local visit 2 to have `is_known_to_sync` as true.
  VisitID local_visit_id2 =
      backend_
          ->AddPageVisit(GURL("https://local2.url"), base::Time::Now(),
                         /*referring_visit=*/kInvalidVisitID,
                         /*external_referrer_url=*/GURL(), kLink,
                         /*hidden=*/false, SOURCE_BROWSED,
                         VisitResponseCodeCategory::kNot404,
                         /*should_increment_typed_count=*/false,
                         /*opener_visit=*/kInvalidVisitID,
                         /*consider_for_ntp_most_visited=*/true)
          .second;
  backend_->MarkVisitAsKnownToSync(local_visit_id2);

  task_environment_.FastForwardBy(base::Seconds(1));

  // Setup finished - verify that the visits exist, and one is known to sync.
  {
    VisitVector visits;
    backend_->db()->GetAllVisitsInRange(initial_time, base::Time::Now(),
                                        kNoAppIdFilter, /*max_results=*/5,
                                        &visits);
    ASSERT_THAT(visits, ElementsAre(HasVisitID(local_visit_id1),
                                    HasVisitID(local_visit_id2)));
    ASSERT_FALSE(visits[0].is_known_to_sync);
    ASSERT_TRUE(visits[1].is_known_to_sync);
  }

  // Main test body: Instruct backend to reset all `is_known_to_sync` flags.
  backend_->DeleteAllForeignVisitsAndResetIsKnownToSync();
  // The deletions happens asynchronously, so wait for it to complete.
  task_environment_.RunUntilIdle();

  // Make sure the local visits are now no longer known to sync.
  {
    VisitVector visits;
    backend_->db()->GetAllVisitsInRange(initial_time, base::Time::Now(),
                                        kNoAppIdFilter, /*max_results=*/5,
                                        &visits);
    ASSERT_THAT(visits, ElementsAre(HasVisitID(local_visit_id1),
                                    HasVisitID(local_visit_id2)));
    EXPECT_FALSE(visits[0].is_known_to_sync);
    EXPECT_FALSE(visits[1].is_known_to_sync);
  }
}

TEST_F(HistoryBackendTest, InternalAndExternalReferrer) {
  ASSERT_TRUE(backend_.get());

  GURL url_with_internal_referrer("https://page1.com");
  GURL url_with_external_referrer("https://page2.com");
  GURL internal_referrer("https://internal.referrer.com");
  GURL external_referrer("https://external.referrer.com");
  ContextID context_id = 1;
  int nav_entry_id = 1;

  // There's a regular visit to `internal_referrer`.
  backend_->AddPage(HistoryAddPageArgs(
      internal_referrer, base::Time::Now(), context_id, nav_entry_id,
      /*local_navigation_id=*/std::nullopt,
      /*referrer=*/GURL(), RedirectList(), ui::PAGE_TRANSITION_LINK, false,
      SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false, true));
  // There's another visit (in the same context) to `url_with_internal_referrer`
  // which has `internal_referrer` as its referrer URL.
  backend_->AddPage(HistoryAddPageArgs(
      url_with_internal_referrer, base::Time::Now(), context_id, nav_entry_id,
      /*local_navigation_id=*/std::nullopt,
      /*referrer=*/internal_referrer, RedirectList(), ui::PAGE_TRANSITION_LINK,
      false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false, true));

  // There's a visit to `url_with_external_referrer`, which has
  // `external_referrer` as its referrer URL. Note that `external_referrer` does
  // not correspond to any actual visit.
  backend_->AddPage(HistoryAddPageArgs(
      url_with_external_referrer, base::Time::Now(), context_id, nav_entry_id,
      /*local_navigation_id=*/std::nullopt,
      /*referrer=*/external_referrer, RedirectList(), ui::PAGE_TRANSITION_LINK,
      false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404, false, true));

  // Check the visit with *internal* referrer.
  {
    VisitVector visits;
    URLRow row;
    URLID id = backend_->db()->GetRowForURL(url_with_internal_referrer, &row);
    ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
    ASSERT_EQ(1U, visits.size());

    EXPECT_NE(visits[0].referring_visit, kInvalidVisitID);
    EXPECT_TRUE(visits[0].external_referrer_url.is_empty());
  }

  // Check the visit with *external* referrer.
  {
    VisitVector visits;
    URLRow row;
    URLID id = backend_->db()->GetRowForURL(url_with_external_referrer, &row);
    ASSERT_TRUE(backend_->db()->GetVisitsForURL(id, &visits));
    ASSERT_EQ(1U, visits.size());

    EXPECT_EQ(visits[0].referring_visit, kInvalidVisitID);
    EXPECT_EQ(visits[0].external_referrer_url, external_referrer);
  }
}

// We want to test with the VisitedLinkDatabase enabled and disabled.
enum TestMode {
  kPopulateVisitedLinkDatabaseDisabled,
  kPopulateVisitedLinkDatabaseEnabled
};

class HistoryBackendTestForVisitedLinks
    : public HistoryBackendTest,
      public ::testing::WithParamInterface<TestMode> {
 public:
  HistoryBackendTestForVisitedLinks() { SetUpTests(); }
  HistoryBackendTestForVisitedLinks(const HistoryBackendTestForVisitedLinks&) =
      delete;
  HistoryBackendTestForVisitedLinks& operator=(
      const HistoryBackendTestForVisitedLinks&) = delete;
  ~HistoryBackendTestForVisitedLinks() override = default;

 protected:
  void SetUpTests() {
    // Set-up the parameterized testing to depend on the flag value.
    is_database_enabled_ =
        (GetParam() == TestMode::kPopulateVisitedLinkDatabaseEnabled);
    scoped_feature_list_.InitWithFeatureState(kPopulateVisitedLinkDatabase,
                                              is_database_enabled_);
    // Init the transition types for AddPageVisit.
    link_transition_ = ui::PageTransitionFromInt(
        ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_CHAIN_START |
        ui::PAGE_TRANSITION_CHAIN_END);
    man_subframe_transition_ = ui::PageTransitionFromInt(
        ui::PAGE_TRANSITION_MANUAL_SUBFRAME | ui::PAGE_TRANSITION_CHAIN_START |
        ui::PAGE_TRANSITION_CHAIN_END);
    typed_transition_ = ui::PageTransitionFromInt(
        ui::PAGE_TRANSITION_TYPED | ui::PAGE_TRANSITION_CHAIN_START |
        ui::PAGE_TRANSITION_CHAIN_END);
  }

  VisitID AddPageVisit(const GURL& link_url,
                       std::optional<GURL> top_level_url,
                       std::optional<GURL> frame_url) {
    return backend_
        ->AddPageVisit(link_url, base::Time::Now(),
                       /*referring_visit=*/kInvalidVisitID,
                       /*external_referrer_url=*/GURL(), link_transition_,
                       /*hidden=*/false, SOURCE_BROWSED,
                       VisitResponseCodeCategory::kNot404,
                       /*should_increment_typed_count=*/false,
                       /*opener_visit=*/kInvalidVisitID,
                       /*consider_for_ntp_most_visited=*/true,
                       VisitContextEphemerality::kNotEphemeral,
                       /*local_navigation_id=*/std::nullopt,
                       /*title=*/std::nullopt, top_level_url, frame_url)
        .second;
  }

  VisitID AddPageVisit(const GURL& link_url,
                       std::optional<GURL> top_level_url,
                       std::optional<GURL> frame_url,
                       VisitContextEphemerality visit_context_ephemerality) {
    return backend_
        ->AddPageVisit(link_url, base::Time::Now(),
                       /*referring_visit=*/kInvalidVisitID,
                       /*external_referrer_url=*/GURL(), link_transition_,
                       /*hidden=*/false, SOURCE_BROWSED,
                       VisitResponseCodeCategory::kNot404,
                       /*should_increment_typed_count=*/false,
                       /*opener_visit=*/kInvalidVisitID,
                       /*consider_for_ntp_most_visited=*/true,
                       visit_context_ephemerality,
                       /*local_navigation_id=*/std::nullopt,
                       /*title=*/std::nullopt, top_level_url, frame_url,
                       /*app_id=*/std::nullopt,
                       /*visit_duration=*/std::nullopt,
                       /*originator_cache_guid=*/std::nullopt,
                       /*originator_visit_id=*/std::nullopt,
                       /*originator_referring_visit=*/std::nullopt,
                       /*originator_opener_visit=*/std::nullopt,
                       /*is_known_to_sync=*/false)
        .second;
  }

  ui::PageTransition link_transition_;
  ui::PageTransition man_subframe_transition_;
  ui::PageTransition typed_transition_;
  bool is_database_enabled_;
};

INSTANTIATE_TEST_SUITE_P(
    All,
    HistoryBackendTestForVisitedLinks,
    testing::Values(TestMode::kPopulateVisitedLinkDatabaseDisabled,
                    TestMode::kPopulateVisitedLinkDatabaseEnabled));

TEST_P(HistoryBackendTestForVisitedLinks, AddPageAndSyncedVisit) {
  // Setup: to be stored in the VisitedLinkDatabase, visits must contain a valid
  // top-level url and frame url, and come from a LINK or MANUAL_SUBFRAME
  // transition type.
  const GURL link_url("https://local1.url");
  const GURL top_level_url("https://local2.url");
  const GURL frame_url("https://local3.url");
  // Setup: Add to the HistoryDatabase via AddPageVisit().
  VisitID local_visit_id = AddPageVisit(link_url, top_level_url, frame_url);

  // Ensure the local visit is added to the VisitDatabase.
  EXPECT_NE(local_visit_id, kInvalidVisitID);
  VisitRow local_visit;
  EXPECT_TRUE(backend_->GetVisitByID(local_visit_id, &local_visit));

  // Ensure the local visited link is added to the VisitedLinkDatabase if the
  // flag is enabled, or not added when the flag is disabled.
  EXPECT_EQ(local_visit.visited_link_id != kInvalidVisitedLinkID,
            is_database_enabled_);
  VisitedLinkRow local_visited_link;
  EXPECT_EQ(backend_->db()->GetVisitedLinkRow(local_visit.visited_link_id,
                                              local_visited_link),
            is_database_enabled_);
  VisitedLinkID local_visited_link_id = backend_->db()->GetRowForVisitedLink(
      local_visit.url_id, top_level_url, frame_url, local_visited_link);
  EXPECT_EQ(local_visited_link_id, local_visit.visited_link_id);

  // Setup: add a synced visit via AddSyncVisit() that has the same VisitedLink
  // partition key as the local visit.
  VisitRow foreign_visit;
  foreign_visit.visit_time = base::Time::Now();
  foreign_visit.transition = man_subframe_transition_;
  foreign_visit.originator_cache_guid = "originator";
  foreign_visit.is_known_to_sync = true;
  foreign_visit.visited_link_id = local_visited_link_id;
  VisitID sync_visit_id =
      backend_->AddSyncedVisit(link_url, u"Title", /*hidden=*/false,
                               foreign_visit, std::nullopt, std::nullopt);

  // Ensure the sync visit is added to the VisitDatabase.
  EXPECT_NE(sync_visit_id, kInvalidVisitID);
  VisitRow sync_visit;
  EXPECT_TRUE(backend_->GetVisitByID(sync_visit_id, &sync_visit));

  // Currently, the sync visited link should not be found in the
  // VisitedLinkDatabase.
  // TODO(crbug.com/40280017): when sync is supported in the
  // VisitedLinkDatabase, we need to change the expectations below AND ensure
  // that local and sync visits which share the same partition key, share a
  // VisitedLinkRow and the `visit_count` is increased accordingly.
  EXPECT_TRUE(sync_visit.visited_link_id == kInvalidVisitedLinkID);
  EXPECT_EQ(local_visited_link_id != sync_visit.visited_link_id,
            is_database_enabled_);
}

TEST_P(HistoryBackendTestForVisitedLinks, IncreaseVisitCount) {
  // Setup: add two visits which are identical so that they will share one
  // VisitedLinkID.
  const GURL link_url("https://local1.url");
  const GURL top_level_url("https://local2.url");
  const GURL frame_url("https://local3.url");
  // Setup: Add to the HistoryDatabase via AddPageVisit().
  VisitID visit1_id = AddPageVisit(link_url, top_level_url, frame_url);
  VisitID visit2_id = AddPageVisit(link_url, top_level_url, frame_url);

  // Ensure the visits are added to the VisitDatabase.
  EXPECT_NE(visit1_id, kInvalidVisitID);
  EXPECT_NE(visit2_id, kInvalidVisitID);
  VisitRow visit1, visit2;
  EXPECT_TRUE(backend_->GetVisitByID(visit1_id, &visit1));
  EXPECT_TRUE(backend_->GetVisitByID(visit2_id, &visit2));
  // Ensure the local visited link is added to the VisitedLinkDatabase if the
  // flag is enabled, or not added when the flag is disabled.
  VisitedLinkID visited_link_id1 = visit1.visited_link_id;
  VisitedLinkID visited_link_id2 = visit2.visited_link_id;
  EXPECT_EQ(visited_link_id1 != kInvalidVisitedLinkID, is_database_enabled_);
  EXPECT_EQ(visited_link_id2 != kInvalidVisitedLinkID, is_database_enabled_);
  // Ensure that the visits have the same VisitedLinkRow.
  EXPECT_EQ(visited_link_id1, visited_link_id2);

  // Ensure that the visit count has increased to 2 if the flag is enabled.
  VisitedLinkRow visited_link1;
  EXPECT_EQ(backend_->db()->GetVisitedLinkRow(visited_link_id1, visited_link1),
            is_database_enabled_);
  EXPECT_EQ(visited_link1.visit_count == 2, is_database_enabled_);
}

TEST_P(HistoryBackendTestForVisitedLinks, OnlyAddValidVisitedLinks) {
  // In AddPageVisit(), visits are only added to the VisitedLinkDatabase
  // if they contain a valid top-level url and frame url.
  const GURL link_url("https://local1.url");
  const GURL top_level_url("https://local2.url");
  const GURL frame_url("https://local3.url");

  // Add a local visit without a top_level_url.
  VisitID no_top_level_id =
      AddPageVisit(link_url,
                   /*top_level_url=*/std::nullopt, frame_url);

  // Ensure the visit is added to the VisitDatabase but NOT to the
  // VisitedLinkDatabase.
  EXPECT_NE(no_top_level_id, kInvalidVisitID);
  VisitRow no_top_level_visit;
  EXPECT_TRUE(backend_->GetVisitByID(no_top_level_id, &no_top_level_visit));
  EXPECT_EQ(no_top_level_visit.visited_link_id, kInvalidVisitedLinkID);

  // Add a local visit without a frame_origin.
  VisitID no_frame_id = AddPageVisit(link_url, top_level_url,
                                     /*frame_url=*/std::nullopt);

  // Ensure the visit is added to the VisitDatabase but NOT to the
  // VisitedLinkDatabase.
  EXPECT_NE(no_frame_id, kInvalidVisitID);
  VisitRow no_frame_visit;
  EXPECT_TRUE(backend_->GetVisitByID(no_frame_id, &no_frame_visit));
  EXPECT_EQ(no_frame_visit.visited_link_id, kInvalidVisitedLinkID);

  // Add a local visit that is ephemeral.
  VisitID ephemeral_id = AddPageVisit(link_url, top_level_url, frame_url,
                                      VisitContextEphemerality::kEphemeral);

  // Ensure the visit is added to the VisitDatabase but NOT to the
  // VisitedLlinkDatabase.
  EXPECT_NE(ephemeral_id, kInvalidVisitID);
  VisitRow ephemeral_visit;
  EXPECT_TRUE(backend_->GetVisitByID(ephemeral_id, &ephemeral_visit));
  EXPECT_EQ(ephemeral_visit.visited_link_id, kInvalidVisitedLinkID);

  // Add a local visit that has all valid triple-key components.
  VisitID valid_id = AddPageVisit(link_url, top_level_url, frame_url,
                                  VisitContextEphemerality::kNotEphemeral);

  // Ensure the visit is added to the VisitedLinkDatabase.
  EXPECT_NE(valid_id, kInvalidVisitID);
  VisitRow valid_visit;
  EXPECT_TRUE(backend_->GetVisitByID(valid_id, &valid_visit));
  EXPECT_EQ(valid_visit.visited_link_id != kInvalidVisitedLinkID,
            is_database_enabled_);
}

TEST_P(HistoryBackendTestForVisitedLinks, AddWholeRedirectChain) {
  ASSERT_TRUE(backend_.get());

  base::Time visit_time = base::Time::Now() - base::Days(1);
  const GURL frame_url("https://local1.url");
  const GURL top_level_url("https://local2.url");
  const GURL server_redirect_url("http://ads.google.com");
  const GURL client_redirect_url("http://google.com");
  const ContextID context_id1 = 1;

  // Simulate a user clicking a link which redirects.
  HistoryAddPageArgs request(
      client_redirect_url, base::Time::Now() - base::Seconds(1), context_id1, 0,
      std::nullopt, frame_url,
      /*redirects=*/{server_redirect_url, client_redirect_url},
      ui::PAGE_TRANSITION_LINK, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true,
      VisitContextEphemerality::kNotEphemeral, std::nullopt, top_level_url);
  backend_->AddPage(request);

  VisitVector visits;
  backend_->db()->GetAllVisitsInRange(visit_time, base::Time::Now(),
                                      kNoAppIdFilter, 5, &visits);
  // There should be 2 visits and 2 visited links: server redirect and client
  // redirect.
  ASSERT_EQ(visits.size(), 2u);
  VisitedLinkRow server_visited_link;
  VisitedLinkID server_visited_link_id = backend_->db()->GetRowForVisitedLink(
      visits[0].url_id, top_level_url, frame_url, server_visited_link);
  ASSERT_EQ(server_visited_link_id, visits[0].visited_link_id);
  VisitedLinkRow client_visited_link;
  VisitedLinkID client_visited_link_id = backend_->db()->GetRowForVisitedLink(
      visits[1].url_id, top_level_url, frame_url, client_visited_link);
  ASSERT_EQ(client_visited_link_id, visits[1].visited_link_id);
}

TEST_P(HistoryBackendTestForVisitedLinks, DecreaseVisitCount) {
  // Setup: add three visits, the second and third of which are identical so
  // that they will share one VisitedLinkID.
  const GURL link_url1("https://local1.url");
  const GURL link_url2("https://local2.url");
  const GURL top_level_url("https://local2.url");
  const GURL frame_url("https://local3.url");
  // Setup: Add to the HistoryDatabase via AddPageVisit().
  VisitID visit1_id = AddPageVisit(link_url1, top_level_url, frame_url);
  VisitID visit2_id = AddPageVisit(link_url2, top_level_url, frame_url);
  // Visit #3 is identical to visit #2 - we want the VisitedLink visit_count to
  // be more than one.
  VisitID visit3_id = AddPageVisit(link_url2, top_level_url, frame_url);

  // Ensure the visits are added to the VisitDatabase.
  EXPECT_NE(visit1_id, kInvalidVisitID);
  EXPECT_NE(visit2_id, kInvalidVisitID);
  EXPECT_NE(visit3_id, kInvalidVisitID);
  VisitRow visit1, visit2, visit3;
  EXPECT_TRUE(backend_->GetVisitByID(visit1_id, &visit1));
  EXPECT_TRUE(backend_->GetVisitByID(visit2_id, &visit2));
  EXPECT_TRUE(backend_->GetVisitByID(visit3_id, &visit3));
  // Ensure the local visited link is added to the VisitedLinkDatabase if the
  // flag is enabled, or not added when the flag is disabled.
  VisitedLinkID visited_link_id1 = visit1.visited_link_id;
  VisitedLinkID visited_link_id2 = visit2.visited_link_id;
  VisitedLinkID visited_link_id3 = visit3.visited_link_id;
  EXPECT_EQ(visited_link_id1 != kInvalidVisitedLinkID, is_database_enabled_);
  EXPECT_EQ(visited_link_id2 != kInvalidVisitedLinkID, is_database_enabled_);
  EXPECT_EQ(visited_link_id3 != kInvalidVisitedLinkID, is_database_enabled_);
  // Ensure that visits 2 and 3 have the same VisitedLinkRow.
  EXPECT_EQ(visited_link_id2, visited_link_id3);

  // Save visited_link1 and visited_link2 for comparison.
  VisitedLinkRow visited_link1, visited_link2;
  EXPECT_EQ(backend_->db()->GetVisitedLinkRow(visited_link_id1, visited_link1),
            is_database_enabled_);
  EXPECT_EQ(backend_->db()->GetVisitedLinkRow(visited_link_id2, visited_link2),
            is_database_enabled_);
  int visit_count2 = is_database_enabled_ ? visited_link2.visit_count : 0;

  // Delete the URL from the HistoryDatabase to trigger NotifyVisitDeleted.
  backend_->expire_backend()->DeleteURL(link_url1, base::Time::Max());
  // Expire the visit from the VisitDatabase to trigger NotifyVisitDeleted.
  backend_->expire_backend()->ExpireVisits({visit2},
                                           DeletionInfo::Reason::kOther);
  EXPECT_FALSE(backend_->GetVisitByID(visit1_id, &visit1));
  EXPECT_FALSE(backend_->GetVisitByID(visit2_id, &visit2));
  EXPECT_TRUE(backend_->GetVisitByID(visit3_id, &visit3));

  // Check that the first VisitedLink is deleted from the database.
  EXPECT_FALSE(
      backend_->db()->GetVisitedLinkRow(visited_link_id1, visited_link1));
  // Check that the second VisitedLink has its visit_count updated.
  EXPECT_EQ(backend_->db()->GetVisitedLinkRow(visited_link_id2, visited_link2),
            is_database_enabled_);
  EXPECT_EQ(visited_link2.visit_count == (visit_count2 - 1),
            is_database_enabled_);

  // Check that we notify HistoryService that the first VisitedLink is deleted
  // from the database when the VisitedLinkDatabase is enabled.
  const int num_expected_notifications = is_database_enabled_ ? 1 : 0;
  ASSERT_EQ(num_links_deleted_notifications(), num_expected_notifications);

  // Ensure that when we send DeletedVisitedLinks to the HistoryService, they
  // contain the correct information.
  if (is_database_enabled_) {
    const std::vector<DeletedVisitedLink> deleted_links =
        links_deleted_notifications()[0];
    ASSERT_EQ(deleted_links.size(), 1u);
    EXPECT_EQ(deleted_links[0].link_url, link_url1);
    EXPECT_EQ(deleted_links[0].visited_link_row, visited_link1);
  }
}

TEST_P(HistoryBackendTestForVisitedLinks, DeleteAllVisitedLinksHistory) {
  // Setup: add three visits, the second and third of which are identical so
  // that they will share one VisitedLinkID.
  const GURL link_url1("https://local1.url");
  const GURL link_url2("https://local2.url");
  const GURL top_level_url("https://local2.url");
  const GURL frame_url("https://local3.url");
  // Setup: Add to the HistoryDatabase via AddPageVisit().
  VisitID visit1_id = AddPageVisit(link_url1, top_level_url, frame_url);
  VisitID visit2_id = AddPageVisit(link_url2, top_level_url, frame_url);
  // Visit #3 is identical to visit #2 - we want the VisitedLink visit_count to
  // be more than one.
  VisitID visit3_id = AddPageVisit(link_url2, top_level_url, frame_url);

  // Ensure the visits are added to the VisitDatabase.
  EXPECT_NE(visit1_id, kInvalidVisitID);
  EXPECT_NE(visit2_id, kInvalidVisitID);
  EXPECT_NE(visit3_id, kInvalidVisitID);
  VisitRow visit1, visit2, visit3;
  EXPECT_TRUE(backend_->GetVisitByID(visit1_id, &visit1));
  EXPECT_TRUE(backend_->GetVisitByID(visit2_id, &visit2));
  EXPECT_TRUE(backend_->GetVisitByID(visit3_id, &visit3));
  // Ensure the local visited link is added to the VisitedLinkDatabase if the
  // flag is enabled, or not added when the flag is disabled.
  VisitedLinkID visited_link_id1 = visit1.visited_link_id;
  VisitedLinkID visited_link_id2 = visit2.visited_link_id;
  VisitedLinkID visited_link_id3 = visit3.visited_link_id;
  EXPECT_EQ(visited_link_id1 != kInvalidVisitedLinkID, is_database_enabled_);
  EXPECT_EQ(visited_link_id2 != kInvalidVisitedLinkID, is_database_enabled_);
  EXPECT_EQ(visited_link_id3 != kInvalidVisitedLinkID, is_database_enabled_);
  // Ensure that visits 2 and 3 have the same VisitedLinkRow.
  EXPECT_EQ(visited_link_id2, visited_link_id3);
  // Save visited_link1 and visited_link2 for comparison.
  VisitedLinkRow visited_link1, visited_link2;
  EXPECT_EQ(backend_->db()->GetVisitedLinkRow(visited_link_id1, visited_link1),
            is_database_enabled_);
  EXPECT_EQ(backend_->db()->GetVisitedLinkRow(visited_link_id2, visited_link2),
            is_database_enabled_);

  // Delete all history.
  backend_->ExpireHistoryBetween(/*restrict_urls=*/std::set<GURL>(),
                                 /*restrict_app_id=*/kNoAppIdFilter,
                                 /*begin_time=*/base::Time(),
                                 /*end_time=*/base::Time::Max(),
                                 /*user_initiated*/ true);

  // Ensure that the VisitedLinkDatabase has been cleared.
  EXPECT_FALSE(backend_->GetVisitByID(visit1_id, &visit1));
  EXPECT_FALSE(backend_->GetVisitByID(visit2_id, &visit2));
  EXPECT_FALSE(backend_->GetVisitByID(visit3_id, &visit3));

  // Check that both VisitedLinkRows are deleted from the database.
  EXPECT_FALSE(
      backend_->db()->GetVisitedLinkRow(visited_link_id1, visited_link1));
  EXPECT_FALSE(
      backend_->db()->GetVisitedLinkRow(visited_link_id2, visited_link2));

  // Ensure that we broadcast that all history should be deleted.
  ASSERT_EQ(urls_deleted_notifications().size(), 1u);
  EXPECT_TRUE(urls_deleted_notifications()[0].IsAllHistory());
}

TEST_P(HistoryBackendTestForVisitedLinks, NotifyVisitedLinksAdded) {
  // Setup: to be stored in the VisitedLinkDatabase, visits must contain a valid
  // top-level url and frame url, and come from a LINK or MANUAL_SUBFRAME
  // transition type.
  const GURL link_url("https://local1.url");
  const GURL top_level_url("https://local2.url");
  const GURL frame_url("https://local3.url");
  const ContextID context_id1 = 1;
  HistoryAddPageArgs request(
      link_url, base::Time::Now() - base::Seconds(1), context_id1, 0,
      std::nullopt, frame_url,
      /*redirects=*/{}, link_transition_, false, SOURCE_BROWSED,
      VisitResponseCodeCategory::kNot404, false, true,
      VisitContextEphemerality::kNotEphemeral, std::nullopt, top_level_url);

  // Notify the HistoryBackend of our mock navigation.
  backend_->AddPage(request);

  // Check that we notify HistoryService of the added page.
  ASSERT_EQ(num_links_added_notifications(), 1);

  // Ensure that when we send HistoryAddPageArgs to the HistoryService, they
  // contain the correct information.
  const std::vector<HistoryAddPageArgs> added_links =
      links_added_notifications();
  EXPECT_EQ(added_links[0].url, link_url);
  ASSERT_TRUE(added_links[0].top_level_url.has_value());
  EXPECT_EQ(added_links[0].top_level_url.value(), top_level_url);
  EXPECT_EQ(added_links[0].referrer, frame_url);
}

// A HistoryDBTask that runs for a specified number of iterations (returning
// false from Run() until the target number of iterations has been reached).
class RepeatingDBTask : public HistoryDBTask {
 public:
  explicit RepeatingDBTask(int iterations, base::OnceClosure done_callback)
      : iterations_left_(iterations), done_callback_(std::move(done_callback)) {
    CHECK(iterations_left_ > 0) << "You're holding it wrong!";
  }
  ~RepeatingDBTask() override = default;

  bool RunOnDBThread(HistoryBackend* backend, HistoryDatabase* db) override {
    --iterations_left_;
    // This task is done if there are no iterations left.
    return iterations_left_ <= 0;
  }

  void DoneRunOnMainThread() override { std::move(done_callback_).Run(); }

 private:
  int iterations_left_ = 0;
  base::OnceClosure done_callback_;
};

// Regression test for crbug.com/352515665.
TEST_F(HistoryBackendTest, ProcessDBTaskWithMultipleIterations) {
  // Schedule a HistoryDBTask that will take some iterations to run.
  base::MockOnceClosure first_task_done;
  backend_->ProcessDBTask(
      std::make_unique<RepeatingDBTask>(5, first_task_done.Get()),
      base::SequencedTaskRunner::GetCurrentDefault(),
      /*is_canceled=*/base::BindRepeating([]() { return false; }));

  // Note: At this point, the first iteration of the above task has been run,
  // and a task has been posted to run the next one.

  // While the first HistoryDBTask is pending in HistoryBackend's queue, add
  // another one. It'll get added to the queue.
  base::MockOnceClosure second_task_done;
  backend_->ProcessDBTask(
      std::make_unique<RepeatingDBTask>(1, second_task_done.Get()),
      base::SequencedTaskRunner::GetCurrentDefault(),
      /*is_canceled=*/base::BindRepeating([]() { return false; }));

  // Ensure both HistoryDBTasks finish all their iterations.
  EXPECT_CALL(first_task_done, Run);
  EXPECT_CALL(second_task_done, Run);
  task_environment_.RunUntilIdle();
}

TEST_F(HistoryBackendTest, GetRedirectChain_CappedAtMaxLength) {
  const int kChainLength = 50;
  base::Time now = base::Time::Now();

  auto [url_id, prev_visit_id] = backend_->AddPageVisit(
      GURL("https://example.com/start"), now, /*referring_visit=*/0,
      /*external_referrer_url=*/GURL(),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_CHAIN_START |
                                ui::PAGE_TRANSITION_CHAIN_END),
      /*hidden=*/false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
      /*should_increment_typed_count=*/false, /*opener_visit=*/0,
      /*consider_for_ntp_most_visited=*/true);

  VisitRow last_visit;
  for (int i = 1; i < kChainLength; ++i) {
    auto [refresh_url_id, next_visit_id] = backend_->AddPageVisit(
        GURL("https://example.com/refresh"), now + base::Seconds(i),
        /*referring_visit=*/prev_visit_id,
        /*external_referrer_url=*/GURL(),
        ui::PageTransitionFromInt(ui::PAGE_TRANSITION_LINK |
                                  ui::PAGE_TRANSITION_CLIENT_REDIRECT |
                                  ui::PAGE_TRANSITION_CHAIN_END),
        /*hidden=*/false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
        /*should_increment_typed_count=*/false, /*opener_visit=*/0,
        /*consider_for_ntp_most_visited=*/true);
    prev_visit_id = next_visit_id;
    if (i == kChainLength - 1) {
      backend_->db()->GetRowForVisit(next_visit_id, &last_visit);
    }
  }

  VisitVector chain = backend_->GetRedirectChain(last_visit);
  EXPECT_EQ(chain.size(), HistoryBackend::kMaxRedirectChainLength);
  EXPECT_EQ(chain.back().visit_id, last_visit.visit_id);
}

TEST_F(HistoryBackendTest, GetAnnotatedVisits_LongRedirectChain) {
  const int kChainLength = 50;
  base::Time now = base::Time::Now();

  auto [url_id, prev_visit_id] = backend_->AddPageVisit(
      GURL("https://example.com/start"), now, /*referring_visit=*/0,
      /*external_referrer_url=*/GURL(),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_CHAIN_START |
                                ui::PAGE_TRANSITION_CHAIN_END),
      /*hidden=*/false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
      /*should_increment_typed_count=*/false, /*opener_visit=*/0,
      /*consider_for_ntp_most_visited=*/true);

  for (int i = 1; i < kChainLength; ++i) {
    auto [refresh_url_id, next_visit_id] = backend_->AddPageVisit(
        GURL("https://example.com/refresh"), now + base::Seconds(i),
        /*referring_visit=*/prev_visit_id,
        /*external_referrer_url=*/GURL(),
        ui::PageTransitionFromInt(ui::PAGE_TRANSITION_LINK |
                                  ui::PAGE_TRANSITION_CLIENT_REDIRECT |
                                  ui::PAGE_TRANSITION_CHAIN_END),
        /*hidden=*/false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
        /*should_increment_typed_count=*/false, /*opener_visit=*/0,
        /*consider_for_ntp_most_visited=*/true);
    prev_visit_id = next_visit_id;
  }

  QueryOptions options;
  options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  options.max_count = kChainLength;

  auto annotated_visits = backend_->GetAnnotatedVisits(
      options, /*compute_redirect_chain_start_properties=*/true,
      /*get_unclustered_visits_only=*/false);
  EXPECT_EQ(annotated_visits.size(), static_cast<size_t>(kChainLength));
}

TEST_F(HistoryBackendTest, GetAnnotatedVisits_RedirectChainStartCache) {
  constexpr int kChainLength = 5;
  base::Time now = base::Time::Now();

  auto [opener_url_id, opener_visit_id] = backend_->AddPageVisit(
      GURL("https://example.com/opener"), now - base::Seconds(2),
      /*referring_visit=*/0, /*external_referrer_url=*/GURL(),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_CHAIN_START |
                                ui::PAGE_TRANSITION_CHAIN_END),
      /*hidden=*/false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
      /*should_increment_typed_count=*/false, /*opener_visit=*/0,
      /*consider_for_ntp_most_visited=*/true);

  auto [referrer_url_id, referrer_visit_id] = backend_->AddPageVisit(
      GURL("https://example.com/referrer"), now - base::Seconds(1),
      /*referring_visit=*/0, /*external_referrer_url=*/GURL(),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_TYPED |
                                ui::PAGE_TRANSITION_CHAIN_START |
                                ui::PAGE_TRANSITION_CHAIN_END),
      /*hidden=*/false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
      /*should_increment_typed_count=*/false, /*opener_visit=*/0,
      /*consider_for_ntp_most_visited=*/true);

  auto [url_id, prev_visit_id] = backend_->AddPageVisit(
      GURL("https://example.com/start"), now,
      /*referring_visit=*/referrer_visit_id,
      /*external_referrer_url=*/GURL(),
      ui::PageTransitionFromInt(ui::PAGE_TRANSITION_LINK |
                                ui::PAGE_TRANSITION_CHAIN_START |
                                ui::PAGE_TRANSITION_CHAIN_END),
      /*hidden=*/false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
      /*should_increment_typed_count=*/false, /*opener_visit=*/opener_visit_id,
      /*consider_for_ntp_most_visited=*/true);

  for (int i = 1; i < kChainLength; ++i) {
    auto [refresh_url_id, next_visit_id] = backend_->AddPageVisit(
        GURL("https://example.com/refresh"), now + base::Seconds(i),
        /*referring_visit=*/prev_visit_id,
        /*external_referrer_url=*/GURL(),
        ui::PageTransitionFromInt(ui::PAGE_TRANSITION_LINK |
                                  ui::PAGE_TRANSITION_CLIENT_REDIRECT |
                                  ui::PAGE_TRANSITION_CHAIN_END),
        /*hidden=*/false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
        /*should_increment_typed_count=*/false, /*opener_visit=*/0,
        /*consider_for_ntp_most_visited=*/true);
    prev_visit_id = next_visit_id;
  }

  QueryOptions options;
  options.duplicate_policy = QueryOptions::KEEP_ALL_DUPLICATES;
  options.max_count = kChainLength;

  auto annotated_visits = backend_->GetAnnotatedVisits(
      options, /*compute_redirect_chain_start_properties=*/true,
      /*get_unclustered_visits_only=*/false);
  ASSERT_EQ(annotated_visits.size(), static_cast<size_t>(kChainLength));
  for (const AnnotatedVisit& visit : annotated_visits) {
    EXPECT_EQ(visit.referring_visit_of_redirect_chain_start, referrer_visit_id);
    EXPECT_EQ(visit.opener_visit_of_redirect_chain_start, opener_visit_id);
  }
}

TEST_F(HistoryBackendTest, JourneysSyncDisabledByDefault) {
  ASSERT_TRUE(backend_);
  EXPECT_EQ(backend_->GetJourneysSyncControllerDelegate(), nullptr);
}

class HistoryBackendJourneysSyncTest : public HistoryBackendTest {
 public:
  HistoryBackendJourneysSyncTest() {
    scoped_feature_list_.InitAndEnableFeature(syncer::kSyncJourney);
  }
};

TEST_F(HistoryBackendJourneysSyncTest, JourneysSyncBackendIntegration) {
  ASSERT_TRUE(backend_);
  EXPECT_NE(backend_->GetJourneysSyncControllerDelegate(), nullptr);

  journeys::JourneyRow journey1(
      "backend_journey_1", "Trip to Tokyo",
      /*creation_time=*/
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(1000)));
  journeys::JourneyRow journey2(
      "backend_journey_2", "Trip to Kyoto",
      /*creation_time=*/
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(2000)));

  EXPECT_TRUE(backend_->AddOrUpdateJourneyRows({journey1, journey2}));
  EXPECT_EQ(backend_->GetAllJourneyRows().size(), 2u);

  EXPECT_TRUE(backend_->DeleteJourneys({"backend_journey_1"}));
  std::vector<journeys::JourneyRow> remaining = backend_->GetAllJourneyRows();
  ASSERT_EQ(remaining.size(), 1u);
  EXPECT_EQ(remaining[0].journey_id, "backend_journey_2");

  EXPECT_TRUE(backend_->DeleteAllJourneys());
  EXPECT_TRUE(backend_->GetAllJourneyRows().empty());

  // DeleteAllHistory should also clear all journeys.
  EXPECT_TRUE(backend_->AddOrUpdateJourneyRows({journey1, journey2}));
  EXPECT_EQ(backend_->GetAllJourneyRows().size(), 2u);
  backend_->DeleteAllHistory();
  EXPECT_TRUE(backend_->GetAllJourneyRows().empty());
}

TEST_F(HistoryBackendJourneysSyncTest,
       GetAllJourneysWithVisits_ResolvesVisits) {
  ASSERT_TRUE(backend_);

  base::Time visit_time =
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(1000));
  GURL visited_url("https://www.example.com/page1");
  std::u16string page_title = u"Page 1";

  // Add a visit to history.
  backend_->AddPageVisit(
      visited_url, visit_time, /*referring_visit=*/0,
      /*external_referrer_url=*/GURL(), ui::PAGE_TRANSITION_TYPED,
      /*hidden=*/false, SOURCE_BROWSED, VisitResponseCodeCategory::kNot404,
      /*should_increment_typed_count=*/true, /*opener_visit=*/0,
      /*consider_for_ntp_most_visited=*/true,
      VisitContextEphemerality::kNotEphemeral,
      /*local_navigation_id=*/std::nullopt, page_title);

  // Create:
  // 1. One journey where all visits are in history.
  journeys::JourneyRow valid_journey(
      "test_journey_resolve", "Researching Chromium",
      /*creation_time=*/
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(5000)),
      /*emoji=*/std::nullopt, /*overview=*/std::nullopt,
      /*short_overview=*/std::nullopt,
      /*history_entries=*/{journeys::JourneyHistoryEntry(visit_time)});

  // 2. One journey where a visit timestamp is not present in history.
  base::Time unknown_time =
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(9999));
  journeys::JourneyRow incomplete_journey(
      "test_journey_incomplete", "Incomplete Journey",
      /*creation_time=*/
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(6000)),
      /*emoji=*/std::nullopt, /*overview=*/std::nullopt,
      /*short_overview=*/std::nullopt,
      /*history_entries=*/{journeys::JourneyHistoryEntry(unknown_time)});

  ASSERT_TRUE(
      backend_->AddOrUpdateJourneyRows({valid_journey, incomplete_journey}));

  // Verify GetAllJourneysWithVisits returns only journeys with all visits
  // resolved.
  journeys::Journey expected_journey(
      "test_journey_resolve", "Researching Chromium",
      /*creation_time=*/
      base::Time::FromDeltaSinceWindowsEpoch(base::Microseconds(5000)),
      /*emoji=*/std::nullopt, /*overview=*/std::nullopt,
      /*short_overview=*/std::nullopt,
      /*visits=*/
      {journeys::JourneyVisit(visited_url, page_title, visit_time,
                              /*is_foreign=*/false)});
  EXPECT_THAT(backend_->GetAllJourneysWithVisits(),
              testing::ElementsAre(expected_journey));
}

}  // namespace history
