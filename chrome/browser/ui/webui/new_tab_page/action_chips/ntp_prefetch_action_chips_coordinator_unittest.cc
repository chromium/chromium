// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/new_tab_page/action_chips/ntp_prefetch_action_chips_coordinator.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/test/base/testing_profile.h"
#include "components/omnibox/browser/autocomplete_match_type.h"
#include "components/omnibox/browser/search_suggestion_parser.h"
#include "components/omnibox/common/omnibox_features.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/omnibox_proto/navigational_intent.pb.h"
#include "third_party/omnibox_proto/types.pb.h"
#include "url/gurl.h"

namespace action_chips {
namespace {

using State = NtpPrefetchActionChipsCoordinator::State;
using OptionalSuggestResults =
    std::optional<SearchSuggestionParser::SuggestResults>;

SearchSuggestionParser::SuggestResults MakeChipsResults(
    std::u16string_view suggestion) {
  SearchSuggestionParser::SuggestResults results;
  results.emplace_back(
      std::u16string(suggestion),
      omnibox::AutocompleteMatchType::kSearchSuggest, omnibox::TYPE_QUERY,
      /*subtypes=*/std::vector<int>{},
      /*from_keyword=*/false, omnibox::NAV_INTENT_NONE, /*relevance=*/100,
      /*relevance_from_server=*/true, /*input_text=*/u"");
  return results;
}

class TestNtpPrefetchActionChipsCoordinator
    : public NtpPrefetchActionChipsCoordinator {
 public:
  explicit TestNtpPrefetchActionChipsCoordinator(
      content::WebContents* web_contents)
      : NtpPrefetchActionChipsCoordinator(web_contents) {}

  void set_can_use_combined_prefetch(bool value) {
    can_use_combined_prefetch_ = value;
  }
  void set_current_recent_tab_url(GURL url) {
    current_recent_tab_url_ = std::move(url);
  }
  const GURL& current_recent_tab_url() const { return current_recent_tab_url_; }
  void set_use_real_start_prefetch(bool value) {
    use_real_start_prefetch_ = value;
  }
  void set_synchronously_skip_on_start(bool value) {
    synchronously_skip_on_start_ = value;
  }
  void set_synchronously_complete_on_start(bool value) {
    synchronously_complete_on_start_ = value;
  }
  int prefetch_start_count() const { return prefetch_start_count_; }

 protected:
  // NtpPrefetchActionChipsCoordinator:
  bool CanUseCombinedPrefetch() const override {
    return can_use_combined_prefetch_;
  }

  GURL GetCurrentRecentTabUrl() const override {
    return current_recent_tab_url_;
  }

  bool StartPrefetch() override {
    if (use_real_start_prefetch_) {
      return NtpPrefetchActionChipsCoordinator::StartPrefetch();
    }
    ++prefetch_start_count_;
    if (synchronously_skip_on_start_) {
      OnPrefetchSkippedOrFailed();
    } else if (synchronously_complete_on_start_) {
      OnChipsResultsReceived(MakeChipsResults(u"sync_chip"));
    }
    return true;
  }

 private:
  bool can_use_combined_prefetch_ = true;
  GURL current_recent_tab_url_{"https://example.com/recent"};
  bool use_real_start_prefetch_ = false;
  bool synchronously_skip_on_start_ = false;
  bool synchronously_complete_on_start_ = false;
  int prefetch_start_count_ = 0;
};

class NtpPrefetchActionChipsCoordinatorTest : public testing::Test {
 public:
  // testing::Test:
  void SetUp() override {
    profile_ = std::make_unique<TestingProfile>();
    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    auto coordinator = std::make_unique<TestNtpPrefetchActionChipsCoordinator>(
        web_contents_.get());
    coordinator_ = coordinator.get();
    web_contents_->SetUserData(NtpPrefetchActionChipsCoordinator::UserDataKey(),
                               std::move(coordinator));
  }

  void TearDown() override {
    coordinator_ = nullptr;
    web_contents_.reset();
    profile_.reset();
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<content::WebContents> web_contents_;
  raw_ptr<TestNtpPrefetchActionChipsCoordinator> coordinator_ = nullptr;
};

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       LoadEndFirstThenResultsArriveBeforeChipsRequest) {
  coordinator_->OnDidFinishLoad();
  EXPECT_EQ(coordinator_->prefetch_start_count(), 1);
  EXPECT_EQ(coordinator_->state(), State::kInFlight);

  coordinator_->OnChipsResultsReceived(MakeChipsResults(u"chip"));
  EXPECT_EQ(coordinator_->state(), State::kReady);

  base::test::TestFuture<OptionalSuggestResults> future;
  EXPECT_TRUE(coordinator_->RequestActionChips(future.GetCallback()));
  ASSERT_TRUE(future.IsReady());
  OptionalSuggestResults results = future.Take();
  ASSERT_TRUE(results.has_value());
  ASSERT_EQ(results->size(), 1u);
  EXPECT_EQ((*results)[0].suggestion(), u"chip");
  EXPECT_EQ(coordinator_->prefetch_start_count(), 1);

  // Stays kReady for the current NTP cycle so a repeat request on the same NTP
  // reuses the cached results without triggering another network request.
  EXPECT_EQ(coordinator_->state(), State::kReady);
  base::test::TestFuture<OptionalSuggestResults> repeat_future;
  EXPECT_TRUE(coordinator_->RequestActionChips(repeat_future.GetCallback()));
  ASSERT_TRUE(repeat_future.IsReady());
  OptionalSuggestResults repeat_results = repeat_future.Take();
  ASSERT_TRUE(repeat_results.has_value());
  EXPECT_EQ((*repeat_results)[0].suggestion(), u"chip");
  EXPECT_EQ(coordinator_->prefetch_start_count(), 1);
}

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       LoadEndFirstThenChipsJoinsInFlight) {
  coordinator_->OnDidFinishLoad();
  EXPECT_EQ(coordinator_->prefetch_start_count(), 1);
  EXPECT_EQ(coordinator_->state(), State::kInFlight);

  base::test::TestFuture<OptionalSuggestResults> future;
  EXPECT_TRUE(coordinator_->RequestActionChips(future.GetCallback()));
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(coordinator_->prefetch_start_count(), 1);

  coordinator_->OnChipsResultsReceived(MakeChipsResults(u"chip"));
  ASSERT_TRUE(future.IsReady());
  OptionalSuggestResults results = future.Take();
  ASSERT_TRUE(results.has_value());
  ASSERT_EQ(results->size(), 1u);
  EXPECT_EQ((*results)[0].suggestion(), u"chip");
  EXPECT_EQ(coordinator_->state(), State::kReady);
}

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       NewRequestWhileInFlightReplacesPreviousWaiter) {
  coordinator_->OnDidFinishLoad();

  base::test::TestFuture<OptionalSuggestResults> old_future;
  base::test::TestFuture<OptionalSuggestResults> new_future;
  EXPECT_TRUE(coordinator_->RequestActionChips(old_future.GetCallback()));
  EXPECT_TRUE(coordinator_->RequestActionChips(new_future.GetCallback()));

  coordinator_->OnChipsResultsReceived(MakeChipsResults(u"chip"));
  EXPECT_FALSE(old_future.IsReady());
  ASSERT_TRUE(new_future.IsReady());
  OptionalSuggestResults results = new_future.Take();
  ASSERT_TRUE(results.has_value());
  EXPECT_EQ((*results)[0].suggestion(), u"chip");
}

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       ChipsFirstStartsEarlyPrefetchAndSkipsLoadEnd) {
  base::test::TestFuture<OptionalSuggestResults> future;
  EXPECT_TRUE(coordinator_->RequestActionChips(future.GetCallback()));
  EXPECT_EQ(coordinator_->prefetch_start_count(), 1);
  EXPECT_EQ(coordinator_->state(), State::kInFlight);
  EXPECT_EQ(coordinator_->recent_tab_url(),
            coordinator_->current_recent_tab_url());

  // Subsequent load-end on the same NTP load should be deduplicated.
  coordinator_->OnDidFinishLoad();
  EXPECT_EQ(coordinator_->prefetch_start_count(), 1);

  coordinator_->OnChipsResultsReceived(MakeChipsResults(u"early_chip"));
  ASSERT_TRUE(future.IsReady());
  OptionalSuggestResults results = future.Take();
  ASSERT_TRUE(results.has_value());
  ASSERT_EQ(results->size(), 1u);
  EXPECT_EQ((*results)[0].suggestion(), u"early_chip");
}

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       ChipsFirstSynchronousCompleteDeliversImmediately) {
  coordinator_->set_synchronously_complete_on_start(true);

  base::test::TestFuture<OptionalSuggestResults> future;
  EXPECT_TRUE(coordinator_->RequestActionChips(future.GetCallback()));
  ASSERT_TRUE(future.IsReady());
  OptionalSuggestResults results = future.Take();
  ASSERT_TRUE(results.has_value());
  ASSERT_EQ(results->size(), 1u);
  EXPECT_EQ((*results)[0].suggestion(), u"sync_chip");
  EXPECT_EQ(coordinator_->prefetch_start_count(), 1);
  EXPECT_EQ(coordinator_->state(), State::kReady);
}

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       ChipsFirstSynchronousSkipReturnsFalseWithoutInvokingCallback) {
  coordinator_->set_synchronously_skip_on_start(true);

  base::test::TestFuture<OptionalSuggestResults> future;
  EXPECT_FALSE(coordinator_->RequestActionChips(future.GetCallback()));
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(coordinator_->prefetch_start_count(), 1);
  EXPECT_EQ(coordinator_->state(), State::kNoChips);

  // Late load-end in kNoChips must not start a duplicate prefetch.
  coordinator_->OnDidFinishLoad();
  EXPECT_EQ(coordinator_->prefetch_start_count(), 1);
}

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       ChipsFirstNullOmniboxControllerReturnsFalseAndAllowsLaterLoadEnd) {
  coordinator_->set_use_real_start_prefetch(true);

  base::test::TestFuture<OptionalSuggestResults> future;
  EXPECT_FALSE(coordinator_->RequestActionChips(future.GetCallback()));
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(coordinator_->state(), State::kIdle);
  EXPECT_TRUE(coordinator_->recent_tab_url().is_empty());

  // Because nothing was dispatched, a subsequent DidFinishLoad() still runs.
  coordinator_->set_use_real_start_prefetch(false);
  coordinator_->OnDidFinishLoad();
  EXPECT_EQ(coordinator_->prefetch_start_count(), 1);
  EXPECT_EQ(coordinator_->state(), State::kInFlight);
}

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       ChipsFirstWithEarlyPrefetchDisabledReturnsFalse) {
  base::test::ScopedFeatureList features;
  features.InitAndEnableFeatureWithParameters(
      omnibox::kZeroSuggestPrefetchActionChips,
      {{omnibox::kZeroSuggestPrefetchActionChipsEarlyPrefetch.name, "false"}});

  base::test::TestFuture<OptionalSuggestResults> future;
  EXPECT_FALSE(coordinator_->RequestActionChips(future.GetCallback()));
  EXPECT_EQ(coordinator_->prefetch_start_count(), 0);
  EXPECT_EQ(coordinator_->state(), State::kIdle);

  // Load-end still runs normally since no early prefetch was started.
  coordinator_->OnDidFinishLoad();
  EXPECT_EQ(coordinator_->prefetch_start_count(), 1);
  EXPECT_EQ(coordinator_->state(), State::kInFlight);
}

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       PrefetchSkippedOrFailedNotifiesWaiterAndMarksNoChips) {
  coordinator_->OnDidFinishLoad();

  base::test::TestFuture<OptionalSuggestResults> future;
  EXPECT_TRUE(coordinator_->RequestActionChips(future.GetCallback()));

  coordinator_->OnPrefetchSkippedOrFailed();
  EXPECT_EQ(coordinator_->state(), State::kNoChips);
  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Take().has_value());

  // Subsequent requests return false immediately without waiting.
  EXPECT_FALSE(coordinator_->RequestActionChips(base::DoNothing()));
}

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       DeliverySignalsAreNoOpsWhenNotInFlight) {
  // kIdle:
  EXPECT_EQ(coordinator_->state(), State::kIdle);
  coordinator_->OnChipsResultsReceived(MakeChipsResults(u"ignored"));
  EXPECT_EQ(coordinator_->state(), State::kIdle);
  coordinator_->OnPrefetchSkippedOrFailed();
  EXPECT_EQ(coordinator_->state(), State::kIdle);

  // kReady:
  coordinator_->OnDidFinishLoad();
  coordinator_->OnChipsResultsReceived(MakeChipsResults(u"original"));
  ASSERT_EQ(coordinator_->state(), State::kReady);
  coordinator_->OnPrefetchSkippedOrFailed();
  EXPECT_EQ(coordinator_->state(), State::kReady);
  coordinator_->OnChipsResultsReceived(MakeChipsResults(u"overwritten"));
  EXPECT_EQ(coordinator_->state(), State::kReady);
  base::test::TestFuture<OptionalSuggestResults> future;
  EXPECT_TRUE(coordinator_->RequestActionChips(future.GetCallback()));
  ASSERT_TRUE(future.IsReady());
  EXPECT_EQ((*future.Take())[0].suggestion(), u"original");

  // kNoChips:
  coordinator_->OnTabActivated();
  coordinator_->OnPrefetchSkippedOrFailed();
  ASSERT_EQ(coordinator_->state(), State::kNoChips);
  coordinator_->OnChipsResultsReceived(MakeChipsResults(u"ignored"));
  EXPECT_EQ(coordinator_->state(), State::kNoChips);
}

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       CannotUseCombinedPrefetchReturnsFalseAndStillStartsPlainPrefetch) {
  coordinator_->set_can_use_combined_prefetch(false);

  EXPECT_FALSE(coordinator_->RequestActionChips(base::DoNothing()));
  EXPECT_EQ(coordinator_->prefetch_start_count(), 0);

  // Plain ZPS prefetch still runs on load-end.
  coordinator_->OnDidFinishLoad();
  EXPECT_EQ(coordinator_->prefetch_start_count(), 1);
  EXPECT_EQ(coordinator_->state(), State::kNoChips);
}

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       RecentTabUrlMismatchWhileReadyReturnsFalse) {
  coordinator_->OnDidFinishLoad();
  coordinator_->OnChipsResultsReceived(MakeChipsResults(u"chip"));
  EXPECT_EQ(coordinator_->state(), State::kReady);

  coordinator_->set_current_recent_tab_url(
      GURL("https://example.com/different"));
  base::test::TestFuture<OptionalSuggestResults> future;
  EXPECT_FALSE(coordinator_->RequestActionChips(future.GetCallback()));
  EXPECT_FALSE(future.IsReady());
}

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       RecentTabUrlMismatchWhileInFlightReturnsFalse) {
  coordinator_->OnDidFinishLoad();
  EXPECT_EQ(coordinator_->state(), State::kInFlight);

  base::test::TestFuture<OptionalSuggestResults> prior_waiter;
  EXPECT_TRUE(coordinator_->RequestActionChips(prior_waiter.GetCallback()));

  coordinator_->set_current_recent_tab_url(
      GURL("https://example.com/different"));
  base::test::TestFuture<OptionalSuggestResults> future;
  EXPECT_FALSE(coordinator_->RequestActionChips(future.GetCallback()));
  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(prior_waiter.IsReady());

  // Completing the stale prefetch notifies neither the mismatched caller nor
  // the superseded prior waiter.
  coordinator_->OnChipsResultsReceived(MakeChipsResults(u"chip"));
  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(prior_waiter.IsReady());
}

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       RecentTabUrlChangeBeforeDeliveryNotifiesWaiterWithNullopt) {
  coordinator_->OnDidFinishLoad();
  EXPECT_EQ(coordinator_->state(), State::kInFlight);

  base::test::TestFuture<OptionalSuggestResults> future;
  EXPECT_TRUE(coordinator_->RequestActionChips(future.GetCallback()));

  // Recent tab navigates or consent is revoked while the prefetch is in flight.
  coordinator_->set_current_recent_tab_url(
      GURL("https://example.com/navigated"));
  coordinator_->OnChipsResultsReceived(MakeChipsResults(u"chip"));
  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Take().has_value());
}

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       TabActivationWhileInFlightWakesOldWaiterWithNullopt) {
  coordinator_->OnDidFinishLoad();

  base::test::TestFuture<OptionalSuggestResults> old_waiter;
  EXPECT_TRUE(coordinator_->RequestActionChips(old_waiter.GetCallback()));

  const GURL new_recent_tab("https://example.com/new-recent");
  coordinator_->set_current_recent_tab_url(new_recent_tab);
  coordinator_->OnTabActivated();
  ASSERT_TRUE(old_waiter.IsReady());
  EXPECT_FALSE(old_waiter.Take().has_value());
  EXPECT_EQ(coordinator_->prefetch_start_count(), 2);
  EXPECT_EQ(coordinator_->state(), State::kInFlight);
  EXPECT_EQ(coordinator_->recent_tab_url(), new_recent_tab);
}

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       TabActivationStartsFreshCycleAfterEarlyPrefetch) {
  EXPECT_TRUE(coordinator_->RequestActionChips(base::DoNothing()));
  EXPECT_EQ(coordinator_->prefetch_start_count(), 1);
  coordinator_->OnChipsResultsReceived(MakeChipsResults(u"old_chip"));

  const GURL new_recent_tab("https://example.com/new-recent");
  coordinator_->set_current_recent_tab_url(new_recent_tab);
  coordinator_->OnTabActivated();
  EXPECT_EQ(coordinator_->prefetch_start_count(), 2);
  EXPECT_EQ(coordinator_->state(), State::kInFlight);
  EXPECT_EQ(coordinator_->recent_tab_url(), new_recent_tab);
}

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       PrimaryPageChangedResetsStateAndWakesWaiters) {
  base::test::TestFuture<OptionalSuggestResults> future;
  EXPECT_TRUE(coordinator_->RequestActionChips(future.GetCallback()));
  EXPECT_EQ(coordinator_->prefetch_start_count(), 1);

  content::WebContentsTester::For(web_contents_.get())
      ->NavigateAndCommit(GURL("https://example.com/navigated"));
  EXPECT_EQ(coordinator_->state(), State::kIdle);
  EXPECT_TRUE(coordinator_->recent_tab_url().is_empty());
  ASSERT_TRUE(future.IsReady());
  EXPECT_FALSE(future.Take().has_value());

  coordinator_->OnDidFinishLoad();
  EXPECT_EQ(coordinator_->prefetch_start_count(), 2);
}

TEST_F(NtpPrefetchActionChipsCoordinatorTest,
       WebContentsDestroyedDropsPendingCallbackWithoutInvoking) {
  base::test::TestFuture<OptionalSuggestResults> future;
  EXPECT_TRUE(coordinator_->RequestActionChips(future.GetCallback()));
  EXPECT_EQ(coordinator_->state(), State::kInFlight);

  coordinator_ = nullptr;
  web_contents_.reset();
  EXPECT_FALSE(future.IsReady());
}

}  // namespace
}  // namespace action_chips
