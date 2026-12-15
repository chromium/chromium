// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/context/glic_pin_candidate_provider_impl.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/fixed_flat_map.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/glic/host/context/glic_pin_candidate_search.h"
#include "chrome/browser/glic/host/context/glic_pinned_tab_manager_impl.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "components/tab_groups/tab_group_color.h"
#include "components/tab_groups/tab_group_id.h"
#include "components/tab_groups/tab_group_visual_data.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/test/browser_test.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using testing::_;
using testing::Contains;
using testing::ElementsAre;
using testing::Not;
using testing::Return;

namespace glic {

namespace {

MATCHER_P(HasTitle, title, "") {
  if (!arg->tab_data->title.has_value()) {
    *result_listener << "has no title";
    return false;
  }
  if (arg->tab_data->title.value() != title) {
    *result_listener << "has title "
                     << testing::PrintToString(arg->tab_data->title.value());
    return false;
  }
  return true;
}

template <typename Observer, typename Matcher>
void ExpectThatEventually(Observer& observer, const Matcher& matcher) {
  const base::TimeTicks start_time = base::TimeTicks::Now();
  const base::TimeDelta timeout = base::Seconds(5);

  while (base::TimeTicks::Now() - start_time < timeout) {
    auto value = observer.Take();
    if (testing::Matches(matcher)(value)) {
      SUCCEED();
      return;
    }
  }
  ADD_FAILURE() << "Timed out waiting for value to match.";
}

std::vector<std::string> GetTitles(
    const std::vector<raw_ptr<tabs::TabInterface>>& tabs) {
  std::vector<std::string> titles;
  for (tabs::TabInterface* tab : tabs) {
    titles.push_back(base::UTF16ToUTF8(tab->GetTitle()));
  }
  return titles;
}

constexpr auto kUrlToTitleMap =
    base::MakeFixedFlatMap<std::string_view, std::string_view>({
        {"/why-cats-are-liquid", "The Physics of Feline Fluid Dynamics"},
        {"/sentient-toaster-manual", "My Toaster Is Evil: A User's Guide"},
        {"/zombie-squirrels", "The Looming Threat of the Undead Rodent"},
        {"/how-to-train-your-goldfish", "Advanced Goldfish Obedience Training"},
        {"/the-art-of-the-nap", "Competitive Napping: A Professional's Guide"},
        {"/advanced-sock-puppetry", "Guide to Advanced Sock Puppetry"},
        {"/pigeon-espionage",
         "Pigeons Aren't Real: The Government Drone Conspiracy"},
    });

class FakePinCandidatesObserver : public mojom::PinCandidatesObserver {
 public:
  FakePinCandidatesObserver() = default;
  ~FakePinCandidatesObserver() override = default;

  mojo::PendingRemote<mojom::PinCandidatesObserver> Bind() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  std::vector<mojom::PinCandidatePtr> Take() { return future_.Take(); }

  // mojom::PinCandidatesObserver:
  void OnPinCandidatesChanged(
      std::vector<mojom::PinCandidatePtr> candidates) override {
    // Coalesce superseded snapshots if multiple throttled updates arrive while
    // a navigation helper (e.g. `CreateAndActivateTab()`) is still running.
    future_.Clear();
    future_.SetValue(std::move(candidates));
  }

 private:
  base::test::TestFuture<std::vector<mojom::PinCandidatePtr>> future_;
  mojo::Receiver<mojom::PinCandidatesObserver> receiver_{this};
};

class GlicPinCandidateProviderWithOverrides
    : public GlicPinCandidateProviderImpl {
 public:
  using GlicPinCandidateProviderImpl::GlicPinCandidateProviderImpl;
  MOCK_METHOD(bool, IsValidForSharing, (tabs::TabInterface*), (override));
};

}  // namespace

// Parameterized on whether `kGlicPinCandidateRankedSearch` is enabled.
class GlicPinCandidateProviderImplBrowserTest
    : public GlicBrowserTest,
      public testing::WithParamInterface<bool> {
 public:
  GlicPinCandidateProviderImplBrowserTest() {
    feature_list_.InitWithFeatureState(kGlicPinCandidateRankedSearch,
                                       GetParam());
    embedded_https_test_server().RegisterRequestHandler(base::BindRepeating(
        &GlicPinCandidateProviderImplBrowserTest::HandleRequest,
        base::Unretained(this)));
  }

  void SetUpOnMainThread() override {
    GlicBrowserTest::SetUpOnMainThread();

    pinned_tab_manager_ = std::make_unique<GlicPinnedTabManagerImpl>(
        GetProfile(), /*glic_instance=*/nullptr,
        /*web_tab_delegate=*/nullptr);
    provider_ = std::make_unique<GlicPinCandidateProviderWithOverrides>(
        GetProfile(), pinned_tab_manager_.get(),
        /*web_tab_delegate=*/nullptr);
    // TODO(mcrouse): Add tests for invalid candidates once testing harness for
    // sharing manager is enabled.
    ON_CALL(*provider_, IsValidForSharing(_)).WillByDefault(Return(true));
  }

  void TearDownOnMainThread() override {
    provider_.reset();
    pinned_tab_manager_.reset();
    GlicBrowserTest::TearDownOnMainThread();
  }

 protected:
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    auto it = kUrlToTitleMap.find(request.relative_url);
    if (it == kUrlToTitleMap.end()) {
      return nullptr;
    }
    auto title = it->second;

    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/html");
    response->set_content("<html><head><title>" + std::string(title) +
                          "</title></head><body></body></html>");
    return response;
  }

  // Opens the tabs used by the query-ranking tests, in this activation order.
  void OpenQueryRankingTabs() {
    CreateAndActivateTab(
        embedded_https_test_server().GetURL("/how-to-train-your-goldfish"));
    CreateAndActivateTab(
        embedded_https_test_server().GetURL("/the-art-of-the-nap"));
    CreateAndActivateTab(
        embedded_https_test_server().GetURL("/advanced-sock-puppetry"));
    CreateAndActivateTab(
        embedded_https_test_server().GetURL("/pigeon-espionage"));
  }

  base::test::ScopedFeatureList feature_list_;
  std::unique_ptr<GlicPinnedTabManagerImpl> pinned_tab_manager_;
  std::unique_ptr<GlicPinCandidateProviderWithOverrides> provider_;
};

INSTANTIATE_TEST_SUITE_P(All,
                         GlicPinCandidateProviderImplBrowserTest,
                         testing::Bool(),
                         [](const testing::TestParamInfo<bool>& info) {
                           return info.param ? "RankedSearch" : "LegacySearch";
                         });

// TODO(b/534710453): Re-enable this test on Android. Currently flaky.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_ReturnsMultipleCandidatesSortedByActivation \
  DISABLED_ReturnsMultipleCandidatesSortedByActivation
#else
#define MAYBE_ReturnsMultipleCandidatesSortedByActivation \
  ReturnsMultipleCandidatesSortedByActivation
#endif
IN_PROC_BROWSER_TEST_P(GlicPinCandidateProviderImplBrowserTest,
                       MAYBE_ReturnsMultipleCandidatesSortedByActivation) {
  // By default, the browser starts with a single tab open to "about:blank".
  tabs::TabInterface* tab_1 = CreateAndActivateTab(
      embedded_https_test_server().GetURL("/why-cats-are-liquid"));
  CreateAndActivateTab(
      embedded_https_test_server().GetURL("/sentient-toaster-manual"));
  tabs::TabInterface* tab_3 = CreateAndActivateTab(
      embedded_https_test_server().GetURL("/zombie-squirrels"));

  FakePinCandidatesObserver observer;
  auto options = mojom::GetPinCandidatesOptions::New();
  options->max_candidates = 3;
  provider_->SubscribeToPinCandidates(std::move(options), observer.Bind());

  // Set up the ordering so toggling between them is predictable.
  GetTabListInterface()->ActivateTab(tab_3->GetHandle());
  GetTabListInterface()->ActivateTab(tab_1->GetHandle());

  // Toggle between the tabs a few times to make sure that it gets updated
  // for every activation event.
  for (size_t i = 0; i < 3; ++i) {
    GetTabListInterface()->ActivateTab(tab_3->GetHandle());

    // The activated tab should now be at the front of the list.
    ExpectThatEventually(
        observer,
        ElementsAre(HasTitle("The Looming Threat of the Undead Rodent"),
                    HasTitle("The Physics of Feline Fluid Dynamics"),
                    HasTitle("My Toaster Is Evil: A User's Guide")));

    GetTabListInterface()->ActivateTab(tab_1->GetHandle());

    // The activated tab should now be at the front of the list.
    ExpectThatEventually(
        observer,
        ElementsAre(HasTitle("The Physics of Feline Fluid Dynamics"),
                    HasTitle("The Looming Threat of the Undead Rodent"),
                    HasTitle("My Toaster Is Evil: A User's Guide")));
  }
}

// TODO(b/534710453): Re-enable this test on Android. Currently flaky.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_SortsCandidatesByQuery DISABLED_SortsCandidatesByQuery
#else
#define MAYBE_SortsCandidatesByQuery SortsCandidatesByQuery
#endif
IN_PROC_BROWSER_TEST_P(GlicPinCandidateProviderImplBrowserTest,
                       MAYBE_SortsCandidatesByQuery) {
  // By default, the browser starts with a single tab open to "about:blank".
  OpenQueryRankingTabs();

  FakePinCandidatesObserver observer;
  auto options = mojom::GetPinCandidatesOptions::New();
  options->max_candidates = 4;
  options->query = "Guide";
  provider_->SubscribeToPinCandidates(std::move(options), observer.Bind());

  // The list should be sorted by match type. Because the max number of
  // candidates is 4, the initial "about:blank" tab is not included.
  ExpectThatEventually(
      observer,
      ElementsAre(
          HasTitle("Guide to Advanced Sock Puppetry"),
          HasTitle("Competitive Napping: A Professional's Guide"),
          HasTitle("Pigeons Aren't Real: The Government Drone Conspiracy"),
          HasTitle("Advanced Goldfish Obedience Training")));
}

// TODO(b/534710453): Re-enable this test on Android. Currently flaky.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_GetPinCandidatesSortsByQueryAndTruncates \
  DISABLED_GetPinCandidatesSortsByQueryAndTruncates
#else
#define MAYBE_GetPinCandidatesSortsByQueryAndTruncates \
  GetPinCandidatesSortsByQueryAndTruncates
#endif
IN_PROC_BROWSER_TEST_P(GlicPinCandidateProviderImplBrowserTest,
                       MAYBE_GetPinCandidatesSortsByQueryAndTruncates) {
  OpenQueryRankingTabs();

  // The synchronous API uses the same ranking as `SubscribeToPinCandidates()`.
  mojom::GetPinCandidatesOptions options;
  options.max_candidates = 4;
  options.query = "Guide";
  EXPECT_THAT(
      GetTitles(provider_->GetPinCandidates(options)),
      ElementsAre("Guide to Advanced Sock Puppetry",
                  "Competitive Napping: A Professional's Guide",
                  "Pigeons Aren't Real: The Government Drone Conspiracy",
                  "Advanced Goldfish Obedience Training"));

  // Results are truncated to `max_candidates`.
  options.max_candidates = 2;
  EXPECT_THAT(GetTitles(provider_->GetPinCandidates(options)),
              ElementsAre("Guide to Advanced Sock Puppetry",
                          "Competitive Napping: A Professional's Guide"));

  options.max_candidates = 0;
  EXPECT_THAT(provider_->GetPinCandidates(options), testing::IsEmpty());
}

// TODO(b/534710453): Re-enable this test on Android. Currently flaky.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_GetPinCandidatesMatchesAllQueryTokens \
  DISABLED_GetPinCandidatesMatchesAllQueryTokens
#else
#define MAYBE_GetPinCandidatesMatchesAllQueryTokens \
  GetPinCandidatesMatchesAllQueryTokens
#endif
IN_PROC_BROWSER_TEST_P(GlicPinCandidateProviderImplBrowserTest,
                       MAYBE_GetPinCandidatesMatchesAllQueryTokens) {
  OpenQueryRankingTabs();

  // No title contains "training goldfish", but one title contains both tokens.
  mojom::GetPinCandidatesOptions options;
  options.max_candidates = 2;
  options.query = "training goldfish";
  if (GetParam()) {
    // Ranked search puts the multi-token match first, followed by the most
    // recent non-matching tab.
    EXPECT_THAT(GetTitles(provider_->GetPinCandidates(options)),
                ElementsAre("Advanced Goldfish Obedience Training",
                            "Pigeons Aren't Real: The Government Drone "
                            "Conspiracy"));
  } else {
    // Legacy search only matches the whole query, so it falls back to recency.
    EXPECT_THAT(GetTitles(provider_->GetPinCandidates(options)),
                ElementsAre("Pigeons Aren't Real: The Government Drone "
                            "Conspiracy",
                            "Guide to Advanced Sock Puppetry"));
  }
}

IN_PROC_BROWSER_TEST_P(GlicPinCandidateProviderImplBrowserTest,
                       GetPinCandidatesMatchesTabGroupTitle) {
  CreateAndActivateTab(
      embedded_https_test_server().GetURL("/how-to-train-your-goldfish"));
  tabs::TabInterface* nap_tab = CreateAndActivateTab(
      embedded_https_test_server().GetURL("/the-art-of-the-nap"));
  CreateAndActivateTab(
      embedded_https_test_server().GetURL("/advanced-sock-puppetry"));
  CreateAndActivateTab(
      embedded_https_test_server().GetURL("/pigeon-espionage"));

  std::optional<tab_groups::TabGroupId> group =
      GetTabListInterface()->CreateTabGroup({nap_tab->GetHandle()});
  ASSERT_TRUE(group);
  GetTabListInterface()->SetTabGroupVisualData(
      *group, tab_groups::TabGroupVisualData(
                  u"Sleep research", tab_groups::TabGroupColorId::kBlue));

  // No title contains "sleep", but the napping tab's group title does. The
  // expectations below don't depend on tab recency.
  mojom::GetPinCandidatesOptions options;
  options.max_candidates = 10;
  options.query = "sleep";
  const std::vector<std::string> sleep_titles =
      GetTitles(provider_->GetPinCandidates(options));
  if (GetParam()) {
    // The napping tab is the only match, so it ranks first.
    ASSERT_FALSE(sleep_titles.empty());
    EXPECT_EQ(sleep_titles.front(),
              "Competitive Napping: A Professional's Guide");
  } else {
    // Legacy search ignores group titles, so "sleep" orders tabs exactly like
    // a query that matches nothing.
    options.query = "zzzzzz";
    EXPECT_EQ(sleep_titles, GetTitles(provider_->GetPinCandidates(options)));
  }
}

IN_PROC_BROWSER_TEST_P(GlicPinCandidateProviderImplBrowserTest,
                       GetPinCandidatesExcludesPinnedTabs) {
  tabs::TabInterface* pinned_tab = CreateAndActivateTab(
      embedded_https_test_server().GetURL("/why-cats-are-liquid"));
  tabs::TabInterface* unpinned_tab = CreateAndActivateTab(
      embedded_https_test_server().GetURL("/sentient-toaster-manual"));
  ASSERT_TRUE(pinned_tab_manager_->PinTabs({pinned_tab->GetHandle()},
                                           GlicPinTrigger::kUnknown));

  mojom::GetPinCandidatesOptions options;
  options.max_candidates = 10;
  std::vector<raw_ptr<tabs::TabInterface>> candidates =
      provider_->GetPinCandidates(options);
  EXPECT_THAT(candidates, Contains(unpinned_tab));
  EXPECT_THAT(candidates, Not(Contains(pinned_tab)));

  // Unpinning makes the tab a candidate again.
  ASSERT_TRUE(pinned_tab_manager_->UnpinTabs({pinned_tab->GetHandle()},
                                             GlicUnpinTrigger::kUnknown));
  EXPECT_THAT(provider_->GetPinCandidates(options), Contains(pinned_tab));
}

// TODO(b/534710453): Re-enable this test on Android. Currently flaky.
#if BUILDFLAG(IS_ANDROID)
#define MAYBE_GetPinCandidatesExcludeNonMatches \
  DISABLED_GetPinCandidatesExcludeNonMatches
#else
#define MAYBE_GetPinCandidatesExcludeNonMatches \
  GetPinCandidatesExcludeNonMatches
#endif
IN_PROC_BROWSER_TEST_P(GlicPinCandidateProviderImplBrowserTest,
                       MAYBE_GetPinCandidatesExcludeNonMatches) {
  OpenQueryRankingTabs();

  // Synchronous GetPinCandidates with matching query.
  mojom::GetPinCandidatesOptions options;
  options.max_candidates = 10;
  options.query = "Guide";
  options.exclude_non_matches = true;
  if (GetParam()) {
    EXPECT_THAT(GetTitles(provider_->GetPinCandidates(options)),
                ElementsAre("Guide to Advanced Sock Puppetry",
                            "Competitive Napping: A Professional's Guide"));
  } else {
    // Legacy search does not support filtering and keeps all candidates.
    EXPECT_GE(provider_->GetPinCandidates(options).size(), 4u);
  }

  // Zero-match query returns empty when ranked search is enabled.
  options.query = "zzzzzz";
  if (GetParam()) {
    EXPECT_THAT(provider_->GetPinCandidates(options), testing::IsEmpty());
  } else {
    EXPECT_GE(provider_->GetPinCandidates(options).size(), 4u);
  }

  // Empty, whitespace-only, and unset queries still return all candidates
  // ordered by recency even with `exclude_non_matches = true`.
  for (const std::optional<std::string>& query :
       {std::optional<std::string>(), std::optional<std::string>(""),
        std::optional<std::string>("   ")}) {
    SCOPED_TRACE(query.value_or("<none>"));
    mojom::GetPinCandidatesOptions empty_options;
    empty_options.max_candidates = 4;
    empty_options.query = query;
    empty_options.exclude_non_matches = true;
    EXPECT_THAT(
        GetTitles(provider_->GetPinCandidates(empty_options)),
        ElementsAre("Pigeons Aren't Real: The Government Drone Conspiracy",
                    "Guide to Advanced Sock Puppetry",
                    "Competitive Napping: A Professional's Guide",
                    "Advanced Goldfish Obedience Training"));
  }

  // Subscription path forwards `exclude_non_matches` too.
  {
    FakePinCandidatesObserver observer;
    auto sub_options = mojom::GetPinCandidatesOptions::New();
    sub_options->max_candidates = 10;
    sub_options->query = "Guide";
    sub_options->exclude_non_matches = true;
    provider_->SubscribeToPinCandidates(std::move(sub_options),
                                        observer.Bind());
    if (GetParam()) {
      ExpectThatEventually(
          observer,
          ElementsAre(HasTitle("Guide to Advanced Sock Puppetry"),
                      HasTitle("Competitive Napping: A Professional's Guide")));
    } else {
      ExpectThatEventually(observer, testing::SizeIs(testing::Ge(4u)));
    }
  }
  {
    FakePinCandidatesObserver observer;
    auto sub_options = mojom::GetPinCandidatesOptions::New();
    sub_options->max_candidates = 10;
    sub_options->query = "zzzzzz";
    sub_options->exclude_non_matches = true;
    provider_->SubscribeToPinCandidates(std::move(sub_options),
                                        observer.Bind());
    if (GetParam()) {
      ExpectThatEventually(observer, testing::IsEmpty());
    } else {
      ExpectThatEventually(observer, testing::SizeIs(testing::Ge(4u)));
    }
  }
}

IN_PROC_BROWSER_TEST_P(
    GlicPinCandidateProviderImplBrowserTest,
    AddPinCandidatesChangedCallbackNotifiesAndTearsDownObserver) {
  EXPECT_FALSE(provider_->has_tab_observer_for_testing());

  // Callback-only subscriptions avoid building `mojom::PinCandidatePtr`
  // snapshots (no `IsValidForSharing()` work).
  EXPECT_CALL(*provider_, IsValidForSharing(_)).Times(0);

  int callback_count = 0;
  base::CallbackListSubscription sub =
      provider_->AddPinCandidatesChangedCallback(
          base::BindLambdaForTesting([&]() { ++callback_count; }));
  EXPECT_TRUE(provider_->has_tab_observer_for_testing());

  CreateAndActivateTab(
      embedded_https_test_server().GetURL("/why-cats-are-liquid"));
  ASSERT_TRUE(base::test::RunUntil([&]() { return callback_count >= 1; }));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !provider_->IsUpdateTimerRunningForTesting(); }));
  testing::Mock::VerifyAndClearExpectations(provider_.get());
  ON_CALL(*provider_, IsValidForSharing(_)).WillByDefault(Return(true));

  // Coexistence: `SubscribeToPinCandidates()` does not mark a pending tab
  // event for callbacks, and a subsequent real tab event notifies both the
  // Mojo observer and the callback.
  auto options = mojom::GetPinCandidatesOptions::New();
  options->max_candidates = 10;
  std::optional<FakePinCandidatesObserver> mojo_observer;
  mojo_observer.emplace();
  provider_->SubscribeToPinCandidates(std::move(options),
                                      mojo_observer->Bind());
  EXPECT_FALSE(provider_->has_pending_tab_event_for_testing());
  ExpectThatEventually(
      *mojo_observer,
      Contains(HasTitle("The Physics of Feline Fluid Dynamics")));

  const int count_before_coexist_tab = callback_count;
  CreateAndActivateTab(
      embedded_https_test_server().GetURL("/zombie-squirrels"));
  ExpectThatEventually(
      *mojo_observer,
      Contains(HasTitle("The Looming Threat of the Undead Rodent")));

  // Disconnecting the Mojo observer keeps `tab_observer_` alive while the
  // callback subscription remains, and resumes skipping snapshot work.
  mojo_observer.reset();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !provider_->has_pin_candidates_observer_for_testing(); }));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return callback_count > count_before_coexist_tab; }));
  EXPECT_TRUE(provider_->has_tab_observer_for_testing());

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !provider_->IsUpdateTimerRunningForTesting(); }));
  EXPECT_CALL(*provider_, IsValidForSharing(_)).Times(0);
  const int count_before_tab = callback_count;
  CreateAndActivateTab(
      embedded_https_test_server().GetURL("/sentient-toaster-manual"));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return callback_count > count_before_tab; }));
  testing::Mock::VerifyAndClearExpectations(provider_.get());
  ON_CALL(*provider_, IsValidForSharing(_)).WillByDefault(Return(true));

  // Reverse teardown order: dropping the callback while a Mojo observer is
  // bound clears any pending callback tab event, keeps `tab_observer_` alive,
  // does not mark new pending callback tab events while no callbacks remain,
  // and continues delivering Mojo updates until the Mojo observer disconnects.
  auto options2 = mojom::GetPinCandidatesOptions::New();
  options2->max_candidates = 10;
  mojo_observer.emplace();
  provider_->SubscribeToPinCandidates(std::move(options2),
                                      mojo_observer->Bind());
  ExpectThatEventually(
      *mojo_observer, Contains(HasTitle("My Toaster Is Evil: A User's Guide")));

  tabs::TabInterface* first_tab = GetTabListInterface()->GetTab(0);
  ASSERT_TRUE(first_tab);
  GetTabListInterface()->ActivateTab(first_tab->GetHandle());
  EXPECT_TRUE(provider_->has_pending_tab_event_for_testing());
  sub = {};
  EXPECT_FALSE(provider_->has_pending_tab_event_for_testing());
  EXPECT_TRUE(provider_->has_tab_observer_for_testing());
  // A tab event arriving while only the Mojo observer is bound must not set
  // `has_pending_tab_event_` for future callback subscribers.
  tabs::TabInterface* second_tab = GetTabListInterface()->GetTab(1);
  ASSERT_TRUE(second_tab);
  GetTabListInterface()->ActivateTab(second_tab->GetHandle());
  EXPECT_FALSE(provider_->has_pending_tab_event_for_testing());

  CreateAndActivateTab(
      embedded_https_test_server().GetURL("/the-art-of-the-nap"));
  ExpectThatEventually(
      *mojo_observer,
      Contains(HasTitle("Competitive Napping: A Professional's Guide")));

  mojo_observer.reset();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !provider_->has_pin_candidates_observer_for_testing(); }));
  EXPECT_FALSE(provider_->has_tab_observer_for_testing());
}

IN_PROC_BROWSER_TEST_P(
    GlicPinCandidateProviderImplBrowserTest,
    AddPinCandidatesChangedCallbackMultipleReentrantAndTimerCancel) {
  EXPECT_FALSE(provider_->has_tab_observer_for_testing());

  // Multiple subscriptions + re-entrant self-removal during notification.
  int sub1_count = 0;
  int sub2_count = 0;
  base::CallbackListSubscription sub1;
  base::CallbackListSubscription sub2;
  sub1 = provider_->AddPinCandidatesChangedCallback(
      base::BindLambdaForTesting([&]() {
        ++sub1_count;
        sub1 = {};
      }));
  sub2 = provider_->AddPinCandidatesChangedCallback(
      base::BindLambdaForTesting([&]() { ++sub2_count; }));
  EXPECT_TRUE(provider_->has_tab_observer_for_testing());

  CreateAndActivateTab(
      embedded_https_test_server().GetURL("/why-cats-are-liquid"));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return sub1_count == 1 && sub2_count >= 1; }));
  // `sub1` removed itself, but `sub2` keeps `tab_observer_` alive.
  EXPECT_TRUE(provider_->has_tab_observer_for_testing());

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !provider_->IsUpdateTimerRunningForTesting(); }));
  const int sub2_before = sub2_count;
  CreateAndActivateTab(
      embedded_https_test_server().GetURL("/sentient-toaster-manual"));
  ASSERT_TRUE(base::test::RunUntil([&]() { return sub2_count > sub2_before; }));
  EXPECT_EQ(sub1_count, 1);

  // Re-entrant self-removal of the final callback tears down `tab_observer_`.
  sub2 = {};
  EXPECT_FALSE(provider_->has_tab_observer_for_testing());

  bool self_removed_ran = false;
  base::CallbackListSubscription self_removing_sub;
  self_removing_sub = provider_->AddPinCandidatesChangedCallback(
      base::BindLambdaForTesting([&]() {
        self_removed_ran = true;
        self_removing_sub = {};
      }));
  CreateAndActivateTab(
      embedded_https_test_server().GetURL("/zombie-squirrels"));
  ASSERT_TRUE(base::test::RunUntil([&]() { return self_removed_ran; }));
  EXPECT_FALSE(provider_->has_tab_observer_for_testing());
  EXPECT_FALSE(provider_->IsUpdateTimerRunningForTesting());

  // Dropping the final subscription while a throttled update is pending
  // cancels the timer cleanly, and a subsequent subscription still works.
  // Trigger a synchronous tab activation so the 50ms throttle timer cannot
  // fire during a nested navigation RunLoop before `cancel_sub` is reset.
  int after_resub_count = 0;
  base::CallbackListSubscription cancel_sub =
      provider_->AddPinCandidatesChangedCallback(
          base::BindLambdaForTesting([&]() { ++after_resub_count; }));
  tabs::TabInterface* first_tab = GetTabListInterface()->GetTab(0);
  ASSERT_TRUE(first_tab);
  GetTabListInterface()->ActivateTab(first_tab->GetHandle());
  EXPECT_TRUE(provider_->IsUpdateTimerRunningForTesting());
  cancel_sub = {};
  EXPECT_FALSE(provider_->has_tab_observer_for_testing());
  EXPECT_FALSE(provider_->IsUpdateTimerRunningForTesting());
  EXPECT_EQ(after_resub_count, 0);

  base::CallbackListSubscription resub =
      provider_->AddPinCandidatesChangedCallback(
          base::BindLambdaForTesting([&]() { ++after_resub_count; }));
  EXPECT_TRUE(provider_->has_tab_observer_for_testing());
  CreateAndActivateTab(
      embedded_https_test_server().GetURL("/why-cats-are-liquid"));
  ASSERT_TRUE(base::test::RunUntil([&]() { return after_resub_count >= 1; }));
  resub = {};
  EXPECT_FALSE(provider_->has_tab_observer_for_testing());
}

}  // namespace glic
