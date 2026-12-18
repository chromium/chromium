// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/history/ui_bundled/history_mediator.h"

#import <optional>
#import <string>
#import <vector>

#import "base/functional/callback.h"
#import "components/history/core/browser/browsing_history_service.h"
#import "components/history/core/browser/history_types.h"
#import "components/history/core/common/pref_names.h"
#import "components/prefs/pref_registry_simple.h"
#import "components/prefs/testing_pref_service.h"
#import "ios/chrome/browser/favicon/model/test_favicon_loader.h"
#import "ios/chrome/browser/history/ui_bundled/history_consumer.h"
#import "ios/chrome/browser/shared/model/pasteboard/fake_pasteboard.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

// Fake consumer recording history deletion policy state pushed by
// `HistoryMediator`.
@interface FakeHistoryConsumer : NSObject <HistoryConsumer>
@property(nonatomic, assign, getter=isHistoryDeletionAllowed)
    BOOL historyDeletionAllowed;
@property(nonatomic, assign) NSUInteger historyDeletionAllowedUpdateCount;
@end

@implementation FakeHistoryConsumer

- (void)
    historyQueryWasCompletedWithResults:
        (const std::vector<history::BrowsingHistoryService::HistoryEntry>&)
            results
                       queryResultsInfo:(const history::BrowsingHistoryService::
                                             QueryResultsInfo&)queryResultsInfo
                    continuationClosure:(base::OnceClosure)continuationClosure {
}

- (void)historyWasDeleted {
}

- (void)showNoticeAboutOtherFormsOfBrowsingHistory:(BOOL)shouldShowNotice {
}

- (void)setHistoryDeletionAllowed:(BOOL)historyDeletionAllowed {
  _historyDeletionAllowed = historyDeletionAllowed;
  _historyDeletionAllowedUpdateCount++;
}

@end

namespace {

// Fake `BrowsingHistoryService` recording the queries it receives.
class RecordingBrowsingHistoryService : public history::BrowsingHistoryService {
 public:
  RecordingBrowsingHistoryService() = default;
  ~RecordingBrowsingHistoryService() override = default;

  void QueryHistory(const std::u16string& search_text,
                    const history::QueryOptions& options) override {
    query_count_++;
    last_search_text_ = search_text;
    last_options_ = options;
  }

  int query_count() const { return query_count_; }
  const std::u16string& last_search_text() const { return last_search_text_; }
  const history::QueryOptions& last_options() const {
    return last_options_.value();
  }

 private:
  int query_count_ = 0;
  std::u16string last_search_text_;
  std::optional<history::QueryOptions> last_options_;
};

class HistoryMediatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    pref_service_.registry()->RegisterBooleanPref(
        prefs::kAllowDeletingBrowserHistory, true);
    consumer_ = [[FakeHistoryConsumer alloc] init];
  }

  void TearDown() override {
    [mediator_ disconnect];
    mediator_ = nil;
    PlatformTest::TearDown();
  }

  // Creates `mediator_` with the test dependencies.
  void CreateMediator() {
    mediator_ =
        [[HistoryMediator alloc] initWithFaviconLoader:&favicon_loader_
                                           prefService:&pref_service_
                                browsingHistoryService:&history_service_
                                     pasteboardService:&pasteboard_service_];
  }

  TestFaviconLoader favicon_loader_;
  TestingPrefServiceSimple pref_service_;
  RecordingBrowsingHistoryService history_service_;
  FakePasteboard fake_pasteboard_;
  PasteboardService pasteboard_service_ = fake_pasteboard_.CreateService();
  HistoryMediator* mediator_ = nil;
  FakeHistoryConsumer* consumer_ = nil;
};

// Tests that setting the consumer pushes the initial
// `kAllowDeletingBrowserHistory` preference state.
TEST_F(HistoryMediatorTest, InitialConsumerPushReflectsPrefState) {
  pref_service_.SetBoolean(prefs::kAllowDeletingBrowserHistory, false);

  CreateMediator();
  mediator_.consumer = consumer_;

  EXPECT_EQ(1U, consumer_.historyDeletionAllowedUpdateCount);
  EXPECT_FALSE(consumer_.historyDeletionAllowed);
}

// Tests that live updates to `kAllowDeletingBrowserHistory` push the updated
// state to the consumer.
TEST_F(HistoryMediatorTest, LivePrefUpdatesPushHistoryDeletionAllowedState) {
  CreateMediator();
  mediator_.consumer = consumer_;
  EXPECT_EQ(1U, consumer_.historyDeletionAllowedUpdateCount);
  EXPECT_TRUE(consumer_.historyDeletionAllowed);

  pref_service_.SetBoolean(prefs::kAllowDeletingBrowserHistory, false);
  EXPECT_EQ(2U, consumer_.historyDeletionAllowedUpdateCount);
  EXPECT_FALSE(consumer_.historyDeletionAllowed);

  pref_service_.SetBoolean(prefs::kAllowDeletingBrowserHistory, true);
  EXPECT_EQ(3U, consumer_.historyDeletionAllowedUpdateCount);
  EXPECT_TRUE(consumer_.historyDeletionAllowed);
}

// Tests that `-disconnect` stops pushing preference updates to the consumer.
TEST_F(HistoryMediatorTest, DisconnectStopsPushingPrefUpdates) {
  CreateMediator();
  mediator_.consumer = consumer_;
  EXPECT_EQ(1U, consumer_.historyDeletionAllowedUpdateCount);
  EXPECT_TRUE(consumer_.historyDeletionAllowed);

  [mediator_ disconnect];

  pref_service_.SetBoolean(prefs::kAllowDeletingBrowserHistory, false);
  EXPECT_EQ(1U, consumer_.historyDeletionAllowedUpdateCount);
  EXPECT_TRUE(consumer_.historyDeletionAllowed);
}

// Tests the query options used when there is no search text.
TEST_F(HistoryMediatorTest, QueryWithoutSearchTextUsesFullHistoryOptions) {
  CreateMediator();

  [mediator_ queryHistoryWithSearchText:nil];

  ASSERT_EQ(1, history_service_.query_count());
  EXPECT_EQ(u"", history_service_.last_search_text());
  const history::QueryOptions& options = history_service_.last_options();
  EXPECT_EQ(history::VisitQuery404sPolicy::kExclude404s,
            options.policy_for_404_visits);
  EXPECT_EQ(history::QueryOptions::REMOVE_DUPLICATES_PER_DAY,
            options.duplicate_policy);
  EXPECT_EQ(100, options.max_count);
  EXPECT_EQ(query_parser::MatchingAlgorithm::ALWAYS_PREFIX_SEARCH,
            options.matching_algorithm);
  EXPECT_TRUE(options.begin_time.is_null());
  EXPECT_TRUE(options.end_time.is_null());
  EXPECT_TRUE(options.client_ids.empty());
  EXPECT_TRUE(options.include_user_visits);
  EXPECT_FALSE(options.include_actor_visits);

  [mediator_ queryHistoryWithSearchText:@""];
  ASSERT_EQ(2, history_service_.query_count());
  EXPECT_EQ(u"", history_service_.last_search_text());
  EXPECT_EQ(history::QueryOptions::REMOVE_DUPLICATES_PER_DAY,
            history_service_.last_options().duplicate_policy);
}

// Tests the query options used with search text, and that the text is passed to
// `BrowsingHistoryService`.
TEST_F(HistoryMediatorTest, QueryWithSearchTextUsesSearchOptions) {
  CreateMediator();

  [mediator_ queryHistoryWithSearchText:@"search_text"];

  ASSERT_EQ(1, history_service_.query_count());
  EXPECT_EQ(u"search_text", history_service_.last_search_text());
  const history::QueryOptions& options = history_service_.last_options();
  EXPECT_EQ(history::VisitQuery404sPolicy::kExclude404s,
            options.policy_for_404_visits);
  EXPECT_EQ(history::QueryOptions::REMOVE_ALL_DUPLICATES,
            options.duplicate_policy);
  EXPECT_EQ(100, options.max_count);
  EXPECT_EQ(query_parser::MatchingAlgorithm::ALWAYS_PREFIX_SEARCH,
            options.matching_algorithm);
  EXPECT_TRUE(options.include_user_visits);
  EXPECT_FALSE(options.include_actor_visits);
}

// Tests that queries no longer reach `BrowsingHistoryService` after
// `-disconnect`.
TEST_F(HistoryMediatorTest, DisconnectStopsQueries) {
  CreateMediator();

  [mediator_ disconnect];
  [mediator_ queryHistoryWithSearchText:nil];

  EXPECT_EQ(0, history_service_.query_count());
}

// Tests that `copyURL:` writes the URL to the pasteboard service.
TEST_F(HistoryMediatorTest, CopyURLWritesToPasteboard) {
  CreateMediator();
  const GURL expected_url("https://example.com/");

  [mediator_ copyURL:expected_url];

  EXPECT_EQ(expected_url, fake_pasteboard_.StoredURL());
}

// Tests that `copyURL:` is ignored after `-disconnect`.
TEST_F(HistoryMediatorTest, CopyURLIgnoredAfterDisconnect) {
  HistoryMediator* mediator = nil;
  {
    PasteboardService local_pasteboard_service =
        fake_pasteboard_.CreateService();
    mediator = [[HistoryMediator alloc]
         initWithFaviconLoader:&favicon_loader_
                   prefService:&pref_service_
        browsingHistoryService:&history_service_
             pasteboardService:&local_pasteboard_service];
    [mediator disconnect];
  }

  [mediator copyURL:GURL("https://example.com/")];

  EXPECT_EQ(0u, fake_pasteboard_.write_count());
}

}  // namespace
