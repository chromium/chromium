// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/intelligence/actor/model/tab_observation_controller.h"

#import <cstdint>
#import <map>
#import <memory>
#import <optional>
#import <string>
#import <string_view>
#import <utility>
#import <vector>

#import "base/base64.h"
#import "base/test/bind.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "base/types/expected.h"
#import "components/actor/core/aggregated_journal.h"
#import "components/actor/core/journal_details_builder.h"
#import "components/actor/public/mojom/actor_types.mojom.h"
#import "components/optimization_guide/proto/features/common_quality_data.pb.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/util/actor_test_utils.h"
#import "ios/chrome/browser/intelligence/features/features.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/fake_page_context_wrapper.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/fake_page_context_wrapper_factory.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_config.h"
#import "ios/chrome/browser/intelligence/proto_wrappers/page_context_wrapper_factory.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/fakes/fake_web_client.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/scoped_testing_web_client.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state_id.h"
#import "testing/gmock/include/gmock/gmock.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"
#import "url/gurl.h"

namespace actor {
namespace {

constexpr ActorTaskId kTaskId(1);
constexpr std::string_view kRequestTabObservationEvent =
    "RequestTabObservation";
constexpr std::string_view kTabObservationControllerEvent =
    "TabObservationController";

// Returns the number of still-open journal spans named `event_name`.
int CountOpenJournalSpans(const RecordingJournalObserver& observer,
                          std::string_view event_name) {
  int open_count = 0;
  for (const mojom::JournalEntry* entry : observer.EntriesNamed(event_name)) {
    switch (entry->type) {
      case mojom::JournalEntryType::kBegin:
        ++open_count;
        break;
      case mojom::JournalEntryType::kEnd:
        --open_count;
        break;
      case mojom::JournalEntryType::kInstant:
        break;
    }
  }
  return open_count;
}

// Returns the observation controller and per-tab journal events in log order.
std::vector<std::pair<mojom::JournalEntryType, std::string>>
CollectObservationJournalEvents(const RecordingJournalObserver& observer) {
  std::vector<std::pair<mojom::JournalEntryType, std::string>> events;
  for (const mojom::JournalEntryPtr& entry : observer.entries()) {
    if (entry->event == kTabObservationControllerEvent ||
        entry->event == kRequestTabObservationEvent) {
      events.emplace_back(entry->type, entry->event);
    }
  }
  return events;
}

// Builds a `PageContext` containing an `AnnotatedPageContent` with the given
// document `token` and extraction `mode`.
std::unique_ptr<optimization_guide::proto::PageContext> BuildPageContext(
    std::string_view token,
    optimization_guide::proto::AnnotatedPageContentMode mode) {
  auto page_context =
      std::make_unique<optimization_guide::proto::PageContext>();
  *page_context->mutable_annotated_page_content() =
      BuildAnnotatedPageContent(token, mode);
  return page_context;
}

// Factory recording each created `FakePageContextWrapper` by `WebStateID` so
// multi-tab `ObserveTabs()` tests can complete tabs independently.
class MultiTabFakePageContextWrapperFactory final
    : public PageContextWrapperFactory {
 public:
  FakePageContextWrapper* wrapper_for(web::WebState* web_state) {
    auto it = wrappers_.find(web_state->GetUniqueIdentifier());
    return it == wrappers_.end() ? nil : it->second;
  }

  // PageContextWrapperFactory:
  PageContextWrapper* Create(web::WebState* web_state,
                             PageContextWrapperConfig config,
                             CompletionCallback completion) final {
    FakePageContextWrapper* wrapper =
        [[FakePageContextWrapper alloc] initWithWebState:web_state
                                                  config:std::move(config)
                                      completionCallback:std::move(completion)];
    wrappers_[web_state->GetUniqueIdentifier()] = wrapper;
    return wrapper;
  }

 private:
  std::map<web::WebStateID, FakePageContextWrapper*> wrappers_;
};

class TabObservationControllerTest : public PlatformTest {
 public:
  explicit TabObservationControllerTest(
      base::test::TaskEnvironment::TimeSource time_source =
          base::test::TaskEnvironment::TimeSource::DEFAULT)
      : task_environment_(time_source),
        web_client_(std::make_unique<web::FakeWebClient>()) {}

  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
  }

 protected:
  // Starts a tab observation and returns the `include_same_site_only()` value
  // of the captured wrapper config, or `std::nullopt` if no wrapper is
  // captured.
  std::optional<bool> ObservedIncludeSameSiteOnly() {
    FakePageContextWrapperFactory fake_factory;
    web::FakeWebState web_state;
    web_state.SetCurrentURL(GURL("https://example.com/"));
    base::test::TestFuture<std::unique_ptr<TabObservationResponse>> future;
    std::unique_ptr<TabObservationController> controller =
        TabObservationController::ObserveTab(kTaskId, &journal_, &web_state,
                                             future.GetCallback(),
                                             &fake_factory);
    FakePageContextWrapper* wrapper = fake_factory.last_wrapper();
    if (!wrapper) {
      return std::nullopt;
    }
    return wrapper.config.include_same_site_only();
  }

  web::WebTaskEnvironment task_environment_;
  web::ScopedTestingWebClient web_client_;
  std::unique_ptr<TestProfileIOS> profile_;
  AggregatedJournal journal_;
};

class TabObservationControllerMockTimeTest
    : public TabObservationControllerTest {
 public:
  TabObservationControllerMockTimeTest()
      : TabObservationControllerTest(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

// Tests that `ObserveTabs` wraps each `RequestTabObservation` slice inside a
// `TabObservationController` journal slice and returns the observation.
TEST_F(TabObservationControllerTest, ObserveTabsLogsWrappedJournalSlices) {
  RecordingJournalObserver journal_observer(journal_);
  web::FakeWebState web_state;

  base::test::TestFuture<std::vector<std::unique_ptr<TabObservationResponse>>>
      future;
  std::unique_ptr<TabObservationController> controller =
      TabObservationController::ObserveTabs(kTaskId, &journal_, {&web_state},
                                            mojom::ActionResultCode::kOk,
                                            future.GetCallback());

  const std::vector<std::unique_ptr<TabObservationResponse>>& responses =
      future.Get();
  ASSERT_EQ(1u, responses.size());
  ASSERT_NE(nullptr, responses[0]);
  EXPECT_EQ(web_state.GetUniqueIdentifier(), responses[0]->tab_id);
  EXPECT_TRUE(responses[0]->web_state_exists);
  EXPECT_EQ(base::unexpected(PageContextWrapperError::kPageNotExtractableError),
            responses[0]->page_context_response);

  EXPECT_THAT(
      CollectObservationJournalEvents(journal_observer),
      testing::ElementsAre(testing::Pair(mojom::JournalEntryType::kBegin,
                                         kTabObservationControllerEvent),
                           testing::Pair(mojom::JournalEntryType::kBegin,
                                         kRequestTabObservationEvent),
                           testing::Pair(mojom::JournalEntryType::kEnd,
                                         kRequestTabObservationEvent),
                           testing::Pair(mojom::JournalEntryType::kEnd,
                                         kTabObservationControllerEvent)));
}

// Tests that destroying the controller drops an in-flight single-tab
// observation so its callback never runs even after the timeout elapses.
TEST_F(TabObservationControllerMockTimeTest,
       DestructionDropsInFlightSingleTabObservation) {
  RecordingJournalObserver journal_observer(journal_);
  std::unique_ptr<web::FakeWebState> web_state =
      CreateWebStateWithHangingExtraction(profile_.get());

  base::test::TestFuture<std::unique_ptr<TabObservationResponse>> future;
  std::unique_ptr<TabObservationController> controller =
      TabObservationController::ObserveTab(kTaskId, &journal_, web_state.get(),
                                           future.GetCallback());
  ASSERT_EQ(
      1, CountOpenJournalSpans(journal_observer, kRequestTabObservationEvent));
  ASSERT_FALSE(future.IsReady());

  controller.reset();
  EXPECT_EQ(
      0, CountOpenJournalSpans(journal_observer, kRequestTabObservationEvent));

  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  EXPECT_FALSE(future.IsReady());
}

// Tests that destroying the controller during an in-flight batch drops the
// callback and closes `RequestTabObservation` before the enclosing
// `TabObservationController` span so journal slices stay nested.
TEST_F(TabObservationControllerMockTimeTest,
       DestructionDropsInFlightBatchObservation) {
  RecordingJournalObserver journal_observer(journal_);
  std::unique_ptr<web::FakeWebState> web_state =
      CreateWebStateWithHangingExtraction(profile_.get());

  base::test::TestFuture<std::vector<std::unique_ptr<TabObservationResponse>>>
      future;
  std::unique_ptr<TabObservationController> controller =
      TabObservationController::ObserveTabs(
          kTaskId, &journal_, {web_state.get()}, mojom::ActionResultCode::kOk,
          future.GetCallback());
  ASSERT_EQ(
      1, CountOpenJournalSpans(journal_observer, kRequestTabObservationEvent));

  controller.reset();
  EXPECT_EQ(
      0, CountOpenJournalSpans(journal_observer, kRequestTabObservationEvent));
  EXPECT_THAT(
      CollectObservationJournalEvents(journal_observer),
      testing::ElementsAre(testing::Pair(mojom::JournalEntryType::kBegin,
                                         kTabObservationControllerEvent),
                           testing::Pair(mojom::JournalEntryType::kBegin,
                                         kRequestTabObservationEvent),
                           testing::Pair(mojom::JournalEntryType::kEnd,
                                         kRequestTabObservationEvent),
                           testing::Pair(mojom::JournalEntryType::kEnd,
                                         kTabObservationControllerEvent)));
  EXPECT_TRUE(IsStrictlyNestedPerTrack(journal_observer.entries()));
  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  EXPECT_FALSE(future.IsReady());
}

// Tests that an observation completing synchronously, as for pages that cannot
// be extracted, still runs the callback asynchronously.
TEST_F(TabObservationControllerTest, SynchronousCompletionRunsCallbackAsync) {
  web::FakeWebState web_state;

  base::test::TestFuture<std::unique_ptr<TabObservationResponse>> future;
  std::unique_ptr<TabObservationController> controller =
      TabObservationController::ObserveTab(kTaskId, &journal_, &web_state,
                                           future.GetCallback());
  EXPECT_FALSE(future.IsReady());

  const std::unique_ptr<TabObservationResponse>& response = future.Get();
  ASSERT_NE(nullptr, response);
  EXPECT_EQ(web_state.GetUniqueIdentifier(), response->tab_id);
  EXPECT_TRUE(response->web_state_exists);
  EXPECT_EQ(base::unexpected(PageContextWrapperError::kPageNotExtractableError),
            response->page_context_response);
}

// Tests that destroying the controller before a synchronously completed
// `ObserveTab()` or `ObserveTabs()` observation is delivered drops the callback
// and closes any open journal spans.
TEST_F(TabObservationControllerTest, DestructionDropsPostedCompletion) {
  RecordingJournalObserver journal_observer(journal_);
  web::FakeWebState web_state;

  {
    base::test::TestFuture<std::unique_ptr<TabObservationResponse>> future;
    std::unique_ptr<TabObservationController> controller =
        TabObservationController::ObserveTab(kTaskId, &journal_, &web_state,
                                             future.GetCallback());
    controller.reset();

    // Drain the sequence: a dropped callback has no observable effect to wait
    // on.
    FlushCurrentSequence();
    EXPECT_FALSE(future.IsReady());
  }

  {
    base::test::TestFuture<std::vector<std::unique_ptr<TabObservationResponse>>>
        future;
    std::unique_ptr<TabObservationController> controller =
        TabObservationController::ObserveTabs(kTaskId, &journal_, {&web_state},
                                              mojom::ActionResultCode::kOk,
                                              future.GetCallback());
    controller.reset();
    EXPECT_EQ(0, CountOpenJournalSpans(journal_observer,
                                       kTabObservationControllerEvent));

    // Drain the sequence: a dropped callback has no observable effect to wait
    // on.
    FlushCurrentSequence();
    EXPECT_FALSE(future.IsReady());
  }

  EXPECT_TRUE(IsStrictlyNestedPerTrack(journal_observer.entries()));
}

// Tests that `ObserveTabs()` waits for all tabs in a multi-tab batch, returns
// every tab's observation, logs `result_code`, and keeps journal spans nested.
TEST_F(TabObservationControllerMockTimeTest,
       ObserveTabsAggregatesMultipleTabsAndLogsResultCode) {
  RecordingJournalObserver journal_observer(journal_);
  web::FakeWebState sync_web_state;
  std::unique_ptr<web::FakeWebState> hanging_web_state =
      CreateWebStateWithHangingExtraction(profile_.get());

  base::test::TestFuture<std::vector<std::unique_ptr<TabObservationResponse>>>
      future;
  std::unique_ptr<TabObservationController> controller =
      TabObservationController::ObserveTabs(
          kTaskId, &journal_, {&sync_web_state, hanging_web_state.get()},
          mojom::ActionResultCode::kTaskPaused, future.GetCallback());
  // Drain the synchronous tab's posted delivery; batch must still wait for the
  // hanging tab.
  FlushCurrentSequence();
  ASSERT_FALSE(future.IsReady());

  task_environment_.FastForwardBy(GetActorTabObservationPageContextTimeout());
  const std::vector<std::unique_ptr<TabObservationResponse>>& responses =
      future.Get();
  ASSERT_EQ(2u, responses.size());
  ASSERT_NE(nullptr, responses[0]);
  ASSERT_NE(nullptr, responses[1]);
  auto expect_response = [&](const TabObservationResponse& response) {
    EXPECT_TRUE(response.web_state_exists);
    if (response.tab_id == sync_web_state.GetUniqueIdentifier()) {
      EXPECT_EQ(
          base::unexpected(PageContextWrapperError::kPageNotExtractableError),
          response.page_context_response);
    } else {
      EXPECT_EQ(hanging_web_state->GetUniqueIdentifier(), response.tab_id);
      EXPECT_EQ(base::unexpected(PageContextWrapperError::kTimeout),
                response.page_context_response);
    }
  };
  expect_response(*responses[0]);
  expect_response(*responses[1]);
  EXPECT_NE(responses[0]->tab_id, responses[1]->tab_id);

  std::vector<const mojom::JournalEntry*> controller_entries =
      journal_observer.EntriesNamed(kTabObservationControllerEvent);
  ASSERT_EQ(2u, controller_entries.size());
  EXPECT_EQ(kTaskId, controller_entries[0]->task_id);
  EXPECT_EQ(MakeBrowserTrackUUID(kTaskId), controller_entries[0]->track_uuid);
  EXPECT_EQ("kTaskPaused",
            FindJournalDetail(*controller_entries[0], "result_code"));
  EXPECT_EQ("false", FindJournalDetail(*controller_entries[0],
                                       "skip_async_observation_information"));

  std::vector<const mojom::JournalEntry*> request_entries =
      journal_observer.EntriesNamed(kRequestTabObservationEvent);
  ASSERT_EQ(4u, request_entries.size());
  for (const mojom::JournalEntry* entry : request_entries) {
    EXPECT_EQ(kTaskId, entry->task_id);
    EXPECT_EQ(MakeBrowserTrackUUID(kTaskId), entry->track_uuid);
    if (entry->type == mojom::JournalEntryType::kEnd) {
      EXPECT_EQ("Failed to extract page context",
                FindJournalDetail(*entry, "error"));
    }
  }
  EXPECT_TRUE(IsStrictlyNestedPerTrack(journal_observer.entries()));
}

// Tests that a successful observation logs serialized APC and decoded
// screenshot bytes to the journal and closes the `RequestTabObservation` span
// without error.
TEST_F(TabObservationControllerTest,
       SuccessfulObservationLogsPageContextAndScreenshot) {
  RecordingJournalObserver journal_observer(journal_);
  FakePageContextWrapperFactory fake_factory;

  web::FakeWebState web_state;
  const GURL page_url("https://example.com/");
  web_state.SetCurrentURL(page_url);

  base::test::TestFuture<std::unique_ptr<TabObservationResponse>> future;
  std::unique_ptr<TabObservationController> controller =
      TabObservationController::ObserveTab(kTaskId, &journal_, &web_state,
                                           future.GetCallback(), &fake_factory);

  FakePageContextWrapper* wrapper = fake_factory.last_wrapper();
  ASSERT_NE(nil, wrapper);
  EXPECT_TRUE(wrapper.populateCalled);
  EXPECT_TRUE(wrapper.shouldGetAnnotatedPageContent);
  EXPECT_TRUE(wrapper.shouldGetSnapshot);
  EXPECT_EQ(GetActorTabObservationPageContextTimeout(), wrapper.timeout);
  EXPECT_TRUE(wrapper.config.use_rich_extraction());
  EXPECT_TRUE(wrapper.config.graft_cross_origin_frame_content());
  EXPECT_TRUE(wrapper.config.extract_paid_content());
  EXPECT_TRUE(wrapper.config.use_rich_extraction_with_actionable());
  EXPECT_FALSE(wrapper.config.include_same_site_only());
  EXPECT_TRUE(wrapper.config.extract_autofill());
  EXPECT_EQ(PageContextWrapperConfig::SnapshotCachePolicy::kBypassCache,
            wrapper.config.snapshot_cache_policy());
  EXPECT_EQ(PageContextWrapperConfig::ScreenshotFormat::kJpeg,
            wrapper.config.screenshot_format());
  EXPECT_EQ(0.4f, wrapper.config.screenshot_quality());

  const std::vector<uint8_t> kScreenshotBytes = {0x89, 0x50, 0x4E, 0x47};
  auto page_context =
      std::make_unique<optimization_guide::proto::PageContext>();
  page_context->mutable_annotated_page_content()->set_tab_id(42);
  page_context->mutable_annotated_page_content()->set_version(
      optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0);
  page_context->set_tab_screenshot(base::Base64Encode(kScreenshotBytes));

  [wrapper completeWithPageContext:std::move(page_context)];
  EXPECT_FALSE(future.IsReady());

  const std::unique_ptr<TabObservationResponse>& response = future.Get();
  ASSERT_NE(nullptr, response);
  EXPECT_EQ(web_state.GetUniqueIdentifier(), response->tab_id);
  EXPECT_TRUE(response->web_state_exists);
  EXPECT_EQ("image/jpeg", response->screenshot_mime_type);
  ASSERT_TRUE(response->page_context_response.has_value());
  ASSERT_NE(nullptr, response->page_context_response.value());
  EXPECT_EQ(42, response->page_context_response.value()
                    ->annotated_page_content()
                    .tab_id());

  const AggregatedJournal::Entry* apc_entry = nullptr;
  const AggregatedJournal::Entry* screenshot_entry = nullptr;
  const AggregatedJournal::Entry* request_end_entry = nullptr;
  for (auto it = journal_.Items(); it; ++it) {
    const AggregatedJournal::Entry* entry = it->get();
    ASSERT_NE(nullptr, entry);
    ASSERT_NE(nullptr, entry->data.get());
    if (entry->data->event == "PageContext") {
      apc_entry = entry;
    } else if (entry->data->event == "Screenshot") {
      screenshot_entry = entry;
    } else if (entry->data->event == kRequestTabObservationEvent &&
               entry->data->type == mojom::JournalEntryType::kEnd) {
      request_end_entry = entry;
    }
  }

  ASSERT_NE(nullptr, apc_entry);
  EXPECT_EQ(page_url.spec(), apc_entry->url);
  EXPECT_EQ(kTaskId, apc_entry->data->task_id);
  EXPECT_EQ(MakeBrowserTrackUUID(kTaskId), apc_entry->data->track_uuid);
  ASSERT_TRUE(apc_entry->annotated_page_content.has_value());
  optimization_guide::proto::AnnotatedPageContent logged_apc;
  ASSERT_TRUE(
      logged_apc.ParseFromArray(apc_entry->annotated_page_content->data(),
                                apc_entry->annotated_page_content->size()));
  EXPECT_EQ(42, logged_apc.tab_id());
  EXPECT_EQ(optimization_guide::proto::ANNOTATED_PAGE_CONTENT_VERSION_1_0,
            logged_apc.version());

  ASSERT_NE(nullptr, screenshot_entry);
  EXPECT_EQ(page_url.spec(), screenshot_entry->url);
  EXPECT_EQ(kTaskId, screenshot_entry->data->task_id);
  EXPECT_EQ(MakeBrowserTrackUUID(kTaskId), screenshot_entry->data->track_uuid);
  ASSERT_TRUE(screenshot_entry->screenshot.has_value());
  EXPECT_EQ(kScreenshotBytes, *screenshot_entry->screenshot);

  ASSERT_NE(nullptr, request_end_entry);
  EXPECT_TRUE(request_end_entry->data->details.empty());
  EXPECT_TRUE(IsStrictlyNestedPerTrack(journal_observer.entries()));
}

// Tests that the observation requests a PNG screenshot and reports its MIME
// type when `kActorTabObservationScreenshotJpeg` is disabled.
TEST_F(TabObservationControllerTest, JpegScreenshotDisabledRequestsPng) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(kActorTabObservationScreenshotJpeg);
  FakePageContextWrapperFactory fake_factory;
  web::FakeWebState web_state;
  web_state.SetCurrentURL(GURL("https://example.com/"));

  base::test::TestFuture<std::unique_ptr<TabObservationResponse>> future;
  std::unique_ptr<TabObservationController> controller =
      TabObservationController::ObserveTab(kTaskId, &journal_, &web_state,
                                           future.GetCallback(), &fake_factory);

  FakePageContextWrapper* wrapper = fake_factory.last_wrapper();
  ASSERT_NE(nil, wrapper);
  EXPECT_EQ(PageContextWrapperConfig::ScreenshotFormat::kPng,
            wrapper.config.screenshot_format());

  auto page_context =
      std::make_unique<optimization_guide::proto::PageContext>();
  page_context->set_tab_screenshot(
      base::Base64Encode(std::vector<uint8_t>{0x89, 0x50, 0x4E, 0x47}));
  [wrapper completeWithPageContext:std::move(page_context)];

  const std::unique_ptr<TabObservationResponse>& response = future.Get();
  ASSERT_NE(nullptr, response);
  EXPECT_EQ("image/png", response->screenshot_mime_type);
}

// Tests that tab observations enable `allow_pdf_apc` on the
// `PageContextWrapperConfig`.
TEST_F(TabObservationControllerTest, EnablesAllowPdfApc) {
  FakePageContextWrapperFactory fake_factory;
  web::FakeWebState web_state;
  web_state.SetCurrentURL(GURL("https://example.com/report.pdf"));

  base::test::TestFuture<std::unique_ptr<TabObservationResponse>> future;
  std::unique_ptr<TabObservationController> controller =
      TabObservationController::ObserveTab(kTaskId, &journal_, &web_state,
                                           future.GetCallback(), &fake_factory);

  FakePageContextWrapper* wrapper = fake_factory.last_wrapper();
  ASSERT_NE(nil, wrapper);
  EXPECT_TRUE(wrapper.config.allow_pdf_apc());
  EXPECT_FALSE(wrapper.shouldGetFullPagePDF);

  auto page_context =
      std::make_unique<optimization_guide::proto::PageContext>();
  [wrapper completeWithPageContext:std::move(page_context)];
  ASSERT_NE(nullptr, future.Get());
}

// Tests that tab observations include cross-site frames when both
// `kActorTabObservationIncludeCrossSiteFrames` and
// `kPageContextScreenshotIframeInfoForAllFrames` are enabled.
TEST_F(TabObservationControllerTest,
       IncludeSameSiteOnlyFalseWhenBothSwitchesEnabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kActorTabObservationIncludeCrossSiteFrames,
                            kPageContextScreenshotIframeInfoForAllFrames},
      /*disabled_features=*/{});

  std::optional<bool> include_same_site_only = ObservedIncludeSameSiteOnly();
  ASSERT_TRUE(include_same_site_only.has_value());
  EXPECT_FALSE(*include_same_site_only);
}

// Tests that tab observations use the same-site-only config when
// `kActorTabObservationIncludeCrossSiteFrames` is disabled.
TEST_F(TabObservationControllerTest,
       IncludeSameSiteOnlyTrueWhenIncludeCrossSiteFramesDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kPageContextScreenshotIframeInfoForAllFrames},
      /*disabled_features=*/{kActorTabObservationIncludeCrossSiteFrames});

  std::optional<bool> include_same_site_only = ObservedIncludeSameSiteOnly();
  ASSERT_TRUE(include_same_site_only.has_value());
  EXPECT_TRUE(*include_same_site_only);
}

// Tests that tab observations use the same-site-only config when
// `kPageContextScreenshotIframeInfoForAllFrames` is disabled.
TEST_F(TabObservationControllerTest,
       IncludeSameSiteOnlyTrueWhenIframeInfoForAllFramesDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      /*enabled_features=*/{kActorTabObservationIncludeCrossSiteFrames},
      /*disabled_features=*/{kPageContextScreenshotIframeInfoForAllFrames});

  std::optional<bool> include_same_site_only = ObservedIncludeSameSiteOnly();
  ASSERT_TRUE(include_same_site_only.has_value());
  EXPECT_TRUE(*include_same_site_only);
}

// Tests that destroying the controller from inside an `ObserveTab()` or
// `ObserveTabs()` completion callback succeeds and closes journal spans.
TEST_F(TabObservationControllerTest, CallbackMayDestroyController) {
  RecordingJournalObserver journal_observer(journal_);
  web::FakeWebState web_state;

  {
    std::unique_ptr<TabObservationController> controller;
    base::test::TestFuture<void> done;
    controller = TabObservationController::ObserveTab(
        kTaskId, &journal_, &web_state,
        base::BindLambdaForTesting(
            [&](std::unique_ptr<TabObservationResponse> response) {
              controller.reset();
              done.SetValue();
              ASSERT_NE(nullptr, response);
              EXPECT_EQ(web_state.GetUniqueIdentifier(), response->tab_id);
              EXPECT_TRUE(response->web_state_exists);
            }));
    ASSERT_TRUE(done.Wait());
  }

  {
    std::unique_ptr<TabObservationController> controller;
    base::test::TestFuture<void> done;
    controller = TabObservationController::ObserveTabs(
        kTaskId, &journal_, {&web_state}, mojom::ActionResultCode::kOk,
        base::BindLambdaForTesting(
            [&](std::vector<std::unique_ptr<TabObservationResponse>>
                    responses) {
              controller.reset();
              done.SetValue();
              ASSERT_EQ(1u, responses.size());
              ASSERT_NE(nullptr, responses[0]);
              EXPECT_EQ(web_state.GetUniqueIdentifier(), responses[0]->tab_id);
            }));
    ASSERT_TRUE(done.Wait());
  }

  EXPECT_TRUE(IsStrictlyNestedPerTrack(journal_observer.entries()));
}

// Tests that `ObserveTab()` caches actionable `AnnotatedPageContent` on
// `ActorTabHelper` and replaces it with newer actionable observations.
TEST_F(TabObservationControllerTest,
       ObserveTabCachesAndReplacesActionableContent) {
  FakePageContextWrapperFactory fake_factory;
  web::FakeWebState web_state;
  ActorTabHelper::CreateForWebState(&web_state);
  ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(&web_state);
  ASSERT_NE(nullptr, tab_helper);
  ASSERT_EQ(nullptr, tab_helper->GetLastObservedPageContent());

  base::test::TestFuture<std::unique_ptr<TabObservationResponse>> first_future;
  std::unique_ptr<TabObservationController> first_controller =
      TabObservationController::ObserveTab(kTaskId, &journal_, &web_state,
                                           first_future.GetCallback(),
                                           &fake_factory);
  ASSERT_NE(nil, fake_factory.last_wrapper());
  [fake_factory.last_wrapper()
      completeWithPageContext:
          BuildPageContext(
              "doc-1", optimization_guide::proto::
                           ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS)];
  ASSERT_NE(nullptr, first_future.Get());
  ASSERT_NE(nullptr, tab_helper->GetLastObservedPageContent());
  EXPECT_EQ("doc-1", tab_helper->GetLastObservedPageContent()
                         ->main_frame_data()
                         .document_identifier()
                         .serialized_token());

  base::test::TestFuture<std::unique_ptr<TabObservationResponse>> second_future;
  std::unique_ptr<TabObservationController> second_controller =
      TabObservationController::ObserveTab(kTaskId, &journal_, &web_state,
                                           second_future.GetCallback(),
                                           &fake_factory);
  ASSERT_NE(nil, fake_factory.last_wrapper());
  [fake_factory.last_wrapper()
      completeWithPageContext:
          BuildPageContext(
              "doc-2", optimization_guide::proto::
                           ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS)];
  ASSERT_NE(nullptr, second_future.Get());
  ASSERT_NE(nullptr, tab_helper->GetLastObservedPageContent());
  EXPECT_EQ("doc-2", tab_helper->GetLastObservedPageContent()
                         ->main_frame_data()
                         .document_identifier()
                         .serialized_token());
}

// Tests that `ObserveTab()` preserves the cached actionable
// `AnnotatedPageContent` when extraction fails, omits page content, or returns
// a non-actionable snapshot.
TEST_F(TabObservationControllerTest,
       ObserveTabPreservesCachedContentOnNonActionableOrFailure) {
  FakePageContextWrapperFactory fake_factory;
  web::FakeWebState web_state;
  ActorTabHelper::CreateForWebState(&web_state);
  ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(&web_state);
  ASSERT_NE(nullptr, tab_helper);

  {
    base::test::TestFuture<std::unique_ptr<TabObservationResponse>> future;
    std::unique_ptr<TabObservationController> controller =
        TabObservationController::ObserveTab(kTaskId, &journal_, &web_state,
                                             future.GetCallback(),
                                             &fake_factory);
    [fake_factory.last_wrapper()
        completeWithPageContext:
            BuildPageContext(
                "doc-1", optimization_guide::proto::
                             ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS)];
    ASSERT_NE(nullptr, future.Get());
  }
  ASSERT_NE(nullptr, tab_helper->GetLastObservedPageContent());

  {
    base::test::TestFuture<std::unique_ptr<TabObservationResponse>> future;
    std::unique_ptr<TabObservationController> controller =
        TabObservationController::ObserveTab(kTaskId, &journal_, &web_state,
                                             future.GetCallback(),
                                             &fake_factory);
    [fake_factory.last_wrapper()
        completeWithError:PageContextWrapperError::kGenericError];
    ASSERT_NE(nullptr, future.Get());
  }

  {
    base::test::TestFuture<std::unique_ptr<TabObservationResponse>> future;
    std::unique_ptr<TabObservationController> controller =
        TabObservationController::ObserveTab(kTaskId, &journal_, &web_state,
                                             future.GetCallback(),
                                             &fake_factory);
    [fake_factory.last_wrapper() completeWithEmptyPageContext];
    ASSERT_NE(nullptr, future.Get());
  }

  {
    base::test::TestFuture<std::unique_ptr<TabObservationResponse>> future;
    std::unique_ptr<TabObservationController> controller =
        TabObservationController::ObserveTab(kTaskId, &journal_, &web_state,
                                             future.GetCallback(),
                                             &fake_factory);
    [fake_factory.last_wrapper()
        completeWithPageContext:BuildPageContext(
                                    "doc-default",
                                    optimization_guide::proto::
                                        ANNOTATED_PAGE_CONTENT_MODE_DEFAULT)];
    ASSERT_NE(nullptr, future.Get());
  }

  ASSERT_NE(nullptr, tab_helper->GetLastObservedPageContent());
  EXPECT_EQ("doc-1", tab_helper->GetLastObservedPageContent()
                         ->main_frame_data()
                         .document_identifier()
                         .serialized_token());
}

// Tests that `ObserveTab()` safely handles a `WebState` destroyed during
// extraction and a `WebState` without an `ActorTabHelper`.
TEST_F(TabObservationControllerTest,
       ObserveTabHandlesDestroyedOrHelperlessWebState) {
  FakePageContextWrapperFactory fake_factory;

  {
    std::optional<web::FakeWebState> destroyed_web_state(std::in_place);
    ActorTabHelper::CreateForWebState(&*destroyed_web_state);
    base::test::TestFuture<std::unique_ptr<TabObservationResponse>> future;
    std::unique_ptr<TabObservationController> controller =
        TabObservationController::ObserveTab(
            kTaskId, &journal_, &*destroyed_web_state, future.GetCallback(),
            &fake_factory);
    FakePageContextWrapper* wrapper = fake_factory.last_wrapper();
    ASSERT_NE(nil, wrapper);
    destroyed_web_state.reset();
    [wrapper
        completeWithPageContext:
            BuildPageContext(
                "doc-3", optimization_guide::proto::
                             ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS)];
    const std::unique_ptr<TabObservationResponse>& response = future.Get();
    ASSERT_NE(nullptr, response);
    EXPECT_TRUE(response->page_context_response.has_value());
  }

  {
    web::FakeWebState web_state_without_helper;
    base::test::TestFuture<std::unique_ptr<TabObservationResponse>> future;
    std::unique_ptr<TabObservationController> controller =
        TabObservationController::ObserveTab(
            kTaskId, &journal_, &web_state_without_helper, future.GetCallback(),
            &fake_factory);
    ASSERT_NE(nil, fake_factory.last_wrapper());
    [fake_factory.last_wrapper()
        completeWithPageContext:
            BuildPageContext(
                "doc-4", optimization_guide::proto::
                             ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS)];
    const std::unique_ptr<TabObservationResponse>& response = future.Get();
    ASSERT_NE(nullptr, response);
    EXPECT_TRUE(response->page_context_response.has_value());
  }
}

// Tests that `ObserveTabs()` caches actionable `AnnotatedPageContent` on every
// observed tab only when the full batch is delivered.
TEST_F(TabObservationControllerTest,
       ObserveTabsCachesActionableContentForAllTabsOnDelivery) {
  MultiTabFakePageContextWrapperFactory fake_factory;
  web::FakeWebState first_web_state;
  web::FakeWebState second_web_state;
  ActorTabHelper::CreateForWebState(&first_web_state);
  ActorTabHelper::CreateForWebState(&second_web_state);
  ActorTabHelper* first_helper = ActorTabHelper::FromWebState(&first_web_state);
  ActorTabHelper* second_helper =
      ActorTabHelper::FromWebState(&second_web_state);
  ASSERT_NE(nullptr, first_helper);
  ASSERT_NE(nullptr, second_helper);

  base::test::TestFuture<std::vector<std::unique_ptr<TabObservationResponse>>>
      future;
  std::unique_ptr<TabObservationController> controller =
      TabObservationController::ObserveTabs(
          kTaskId, &journal_, {&first_web_state, &second_web_state},
          mojom::ActionResultCode::kOk, future.GetCallback(), &fake_factory);

  FakePageContextWrapper* first_wrapper =
      fake_factory.wrapper_for(&first_web_state);
  FakePageContextWrapper* second_wrapper =
      fake_factory.wrapper_for(&second_web_state);
  ASSERT_NE(nil, first_wrapper);
  ASSERT_NE(nil, second_wrapper);

  // Completing only the first tab must not populate its cache while the batch
  // is still waiting on the second tab.
  [first_wrapper
      completeWithPageContext:
          BuildPageContext(
              "doc-1", optimization_guide::proto::
                           ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS)];
  FlushCurrentSequence();
  ASSERT_FALSE(future.IsReady());
  EXPECT_EQ(nullptr, first_helper->GetLastObservedPageContent());
  EXPECT_EQ(nullptr, second_helper->GetLastObservedPageContent());

  [second_wrapper
      completeWithPageContext:
          BuildPageContext(
              "doc-2", optimization_guide::proto::
                           ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS)];
  ASSERT_EQ(2u, future.Get().size());
  ASSERT_NE(nullptr, first_helper->GetLastObservedPageContent());
  EXPECT_EQ("doc-1", first_helper->GetLastObservedPageContent()
                         ->main_frame_data()
                         .document_identifier()
                         .serialized_token());
  ASSERT_NE(nullptr, second_helper->GetLastObservedPageContent());
  EXPECT_EQ("doc-2", second_helper->GetLastObservedPageContent()
                         ->main_frame_data()
                         .document_identifier()
                         .serialized_token());
}

// Tests that destroying the controller before an `ObserveTab()` or
// `ObserveTabs()` observation is delivered does not write to `ActorTabHelper`.
TEST_F(TabObservationControllerTest,
       DestructionBeforeDeliveryDoesNotCacheObservedContent) {
  {
    FakePageContextWrapperFactory fake_factory;
    web::FakeWebState web_state;
    ActorTabHelper::CreateForWebState(&web_state);
    ActorTabHelper* tab_helper = ActorTabHelper::FromWebState(&web_state);
    ASSERT_NE(nullptr, tab_helper);

    base::test::TestFuture<std::unique_ptr<TabObservationResponse>> future;
    std::unique_ptr<TabObservationController> controller =
        TabObservationController::ObserveTab(kTaskId, &journal_, &web_state,
                                             future.GetCallback(),
                                             &fake_factory);
    ASSERT_NE(nil, fake_factory.last_wrapper());
    [fake_factory.last_wrapper()
        completeWithPageContext:
            BuildPageContext(
                "doc-dropped-single",
                optimization_guide::proto::
                    ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS)];
    // Destroy before the posted delivery task runs.
    controller.reset();
    FlushCurrentSequence();

    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(nullptr, tab_helper->GetLastObservedPageContent());
  }

  {
    MultiTabFakePageContextWrapperFactory fake_factory;
    web::FakeWebState first_web_state;
    web::FakeWebState second_web_state;
    ActorTabHelper::CreateForWebState(&first_web_state);
    ActorTabHelper::CreateForWebState(&second_web_state);
    ActorTabHelper* first_helper =
        ActorTabHelper::FromWebState(&first_web_state);
    ActorTabHelper* second_helper =
        ActorTabHelper::FromWebState(&second_web_state);
    ASSERT_NE(nullptr, first_helper);
    ASSERT_NE(nullptr, second_helper);

    base::test::TestFuture<std::vector<std::unique_ptr<TabObservationResponse>>>
        future;
    std::unique_ptr<TabObservationController> controller =
        TabObservationController::ObserveTabs(
            kTaskId, &journal_, {&first_web_state, &second_web_state},
            mojom::ActionResultCode::kOk, future.GetCallback(), &fake_factory);
    FakePageContextWrapper* first_wrapper =
        fake_factory.wrapper_for(&first_web_state);
    ASSERT_NE(nil, first_wrapper);

    [first_wrapper
        completeWithPageContext:
            BuildPageContext(
                "doc-dropped-batch",
                optimization_guide::proto::
                    ANNOTATED_PAGE_CONTENT_MODE_ACTIONABLE_ELEMENTS)];
    FlushCurrentSequence();
    // Destroy mid-batch while the second tab is still pending.
    controller.reset();
    FlushCurrentSequence();

    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(nullptr, first_helper->GetLastObservedPageContent());
    EXPECT_EQ(nullptr, second_helper->GetLastObservedPageContent());
  }
}

}  // namespace
}  // namespace actor
