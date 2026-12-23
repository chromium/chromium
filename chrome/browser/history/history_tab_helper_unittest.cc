// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/history/history_tab_helper.h"

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_task_options.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/renderer_host/chrome_navigation_ui_data.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/history/core/browser/history_constants.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/history_types.h"
#include "components/history/core/browser/url_row.h"
#include "components/sessions/core/serialized_navigation_entry.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/tabs/public/tab_interface.h"
#include "components/translate/core/browser/translate_driver.h"
#include "components/translate/core/common/language_detection_details.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/prerender_test_util.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/net_errors.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"

#if BUILDFLAG(IS_ANDROID)
#include "chrome/browser/feed/feed_service_factory.h"
#include "components/feed/core/v2/public/feed_service.h"  // nogncheck crbug.com/40147906
#include "components/feed/core/v2/public/test/stub_feed_api.h"  // nogncheck crbug.com/40147906
#endif  // BUILDFLAG(IS_ANDROID)

using testing::NiceMock;

namespace {

#if BUILDFLAG(IS_ANDROID)
class TestFeedApi : public feed::StubFeedApi {
 public:
  MOCK_METHOD1(WasUrlRecentlyNavigatedFromFeed, bool(const GURL&));
};
#endif  // BUILDFLAG(IS_ANDROID)

class MockObserver {
 public:
  MOCK_METHOD(void,
              OnUpdatedHistoryForNavigation,
              (int64_t, bool, base::Time, const GURL&));
};

}  // namespace

class HistoryTabHelperTest : public ChromeRenderViewHostTestHarness {
 protected:
  HistoryTabHelperTest() = default;

  HistoryTabHelperTest(const HistoryTabHelperTest&) = delete;
  HistoryTabHelperTest& operator=(const HistoryTabHelperTest&) = delete;

  // ChromeRenderViewHostTestHarness:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
#if BUILDFLAG(IS_ANDROID)
    feed::FeedServiceFactory::GetInstance()->SetTestingFactory(
        profile(),
        base::BindLambdaForTesting([&](content::BrowserContext* context) {
          std::unique_ptr<KeyedService> result =
              feed::FeedService::CreateForTesting(&test_feed_api_);
          return result;
        }));
#endif  // BUILDFLAG(IS_ANDROID)
    history_service_ = HistoryServiceFactory::GetForProfile(
        profile(), ServiceAccessType::IMPLICIT_ACCESS);
    ASSERT_TRUE(history_service_);
    history_service_->AddPage(
        page_url_, base::Time::Now(), /*context_id=*/0,
        /*nav_entry_id=*/0,
        /*referrer=*/GURL(), history::RedirectList(), ui::PAGE_TRANSITION_TYPED,
        history::SOURCE_BROWSED, history::VisitResponseCodeCategory::kNot404,
        /*did_replace_entry=*/false);
    HistoryTabHelper::CreateForWebContents(web_contents());
    HistoryTabHelper::FromWebContents(web_contents())
        ->SetForceEligibleTabForTesting(true);
  }

  void TearDown() override {
    // Drop unowned reference before destroying object that owns it.
    history_service_ = nullptr;
    ChromeRenderViewHostTestHarness::TearDown();
  }

  TestingProfile::TestingFactories GetTestingFactories() const override {
    return {TestingProfile::TestingFactory{
        HistoryServiceFactory::GetInstance(),
        HistoryServiceFactory::GetDefaultFactory()}};
  }

  HistoryTabHelper* history_tab_helper() {
    return HistoryTabHelper::FromWebContents(web_contents());
  }

  content::WebContentsTester* web_contents_tester() {
    return content::WebContentsTester::For(web_contents());
  }

  std::string QueryPageTitleFromHistory(const GURL& url) {
    std::string title;
    base::RunLoop loop;
    history_service_->QueryURL(
        url, base::BindLambdaForTesting([&](history::QueryURLResult result) {
          EXPECT_TRUE(result.success);
          title = base::UTF16ToUTF8(result.row.title());
          loop.Quit();
        }),
        &tracker_);
    loop.Run();
    return title;
  }

  bool HasURLInHistory(const GURL& url) {
    bool found = false;
    base::RunLoop loop;
    history_service_->QueryURL(
        url, base::BindLambdaForTesting([&](history::QueryURLResult result) {
          found = result.success;
          loop.Quit();
        }),
        &tracker_);
    loop.Run();
    return found;
  }

  base::TimeDelta QueryLastVisitDurationFromHistory(const GURL& url) {
    base::TimeDelta visit_duration;
    base::RunLoop loop;
    history_service_->QueryURLAndVisits(
        url, history::VisitQuery404sPolicy::kInclude404s,
        base::BindLambdaForTesting(
            [&](history::QueryURLAndVisitsResult result) {
              EXPECT_TRUE(result.success);
              if (!result.visits.empty()) {
                visit_duration = result.visits.back().visit_duration;
              }
              loop.Quit();
            }),
        &tracker_);
    loop.Run();
    return visit_duration;
  }

  std::optional<history::VisitContentAnnotations>
  QueryLastVisitContentAnnotations(const GURL& url) {
    std::optional<history::VisitContentAnnotations> content_annotations;
    base::RunLoop loop;
    history_service_->GetAnnotatedVisits(
        history::QueryOptions(),
        /*compute_redirect_chain_start_properties=*/false,
        /*get_unclustered_visits_only=*/false,
        base::BindLambdaForTesting(
            [&](std::vector<history::AnnotatedVisit> visits) {
              for (const history::AnnotatedVisit& visit : visits) {
                if (visit.url_row.url() == url) {
                  content_annotations = visit.content_annotations;
                  break;
                }
              }
              loop.Quit();
            }),
        &tracker_);
    loop.Run();
    return content_annotations;
  }

  void UseFakeActorService() {
    actor::ActorKeyedServiceFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<actor::ActorKeyedServiceFake>(
              Profile::FromBrowserContext(context));
        }));
  }

  // Starts a task that skips history recording and acts on `mock_tab`.
  actor::TaskId StartSkipHistoryTask(tabs::MockTabInterface& mock_tab) {
    ON_CALL(mock_tab, GetProfile).WillByDefault(testing::Return(profile()));
    tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                         &mock_tab);
    auto* actor_service = static_cast<actor::ActorKeyedServiceFake*>(
        actor::ActorKeyedService::Get(profile()));
    actor_service->GetSurfaceRegistry().OnTabCreated(mock_tab);
    actor::ActorTaskOptions options;
    options.skip_history_recording = true;
    actor::TaskId task_id = actor_service->CreateTaskForTesting(
        actor::TestTaskSourceInfo(), std::move(options));
    actor_service->GetTask(task_id)->AddActorSurface(
        actor::ActorSurfaceHandle::From(mock_tab.GetHandle()),
        /*stop_task_on_detach=*/true, base::DoNothing());
    return task_id;
  }

  void StopTask(actor::TaskId task_id) {
    static_cast<actor::ActorKeyedServiceFake*>(
        actor::ActorKeyedService::Get(profile()))
        ->StopTaskForTesting(task_id,
                             actor::ActorTask::StoppedReason::kTaskComplete);
  }

  history::MostVisitedURLList QueryMostVisitedURLs() {
    history::MostVisitedURLList result;
    base::RunLoop loop;
    history_service_->QueryMostVisitedURLs(
        /*result_count=*/10,
        base::BindLambdaForTesting([&](history::MostVisitedURLList v) {
          result = v;
          loop.Quit();
        }),
        &tracker_);
    loop.Run();
    return result;
  }

  std::set<GURL> GetMostVisitedURLSet() {
    std::set<GURL> result;
    for (const history::MostVisitedURL& mv_url : QueryMostVisitedURLs()) {
      result.insert(mv_url.url);
    }
    return result;
  }

  const GURL page_url_ = GURL("http://foo.com");

 protected:
  base::CancelableTaskTracker tracker_;
  raw_ptr<history::HistoryService> history_service_;
#if BUILDFLAG(IS_ANDROID)
  TestFeedApi test_feed_api_;
#endif  // BUILDFLAG(IS_ANDROID)
};

TEST_F(HistoryTabHelperTest, ShouldConsiderForNtpMostVisited) {
  NiceMock<content::MockNavigationHandle> navigation_handle(web_contents());
  const GURL some_url = GURL("https://someurl.com");
  navigation_handle.set_redirect_chain({some_url});

  // Simulate a user navigating to a forbidden resource.
  std::string raw_response_headers = "HTTP/1.1 403 Forbidden\r\n\r\n";
  scoped_refptr<net::HttpResponseHeaders> response_headers =
      net::HttpResponseHeaders::TryToCreate(raw_response_headers);
  navigation_handle.set_response_headers(response_headers);

  // Create HistoryAddPageArgs for the 403 navigation.
  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(some_url, base::Time(), 1,
                                                     &navigation_handle);

  // We should never be filtering out 403 navigations when determining NTP most
  // visited. This is because all error navigations other than 404 are eligible.
  EXPECT_EQ(args.consider_for_ntp_most_visited, true);

  // Simulate a user navigating to a resource that is not found.
  raw_response_headers = "HTTP/1.1 404 Not Found\r\n\r\n";
  response_headers =
      net::HttpResponseHeaders::TryToCreate(raw_response_headers);
  navigation_handle.set_response_headers(response_headers);

  // Create HistoryAddPageArgs for the 404 navigation.
  args = history_tab_helper()->CreateHistoryAddPageArgs(
      GURL("https://someurl.com"), base::Time(), 1, &navigation_handle);

  // 404 error navigations are recorded in history, so we should filter them out
  // when determining NTP most visited.
  EXPECT_FALSE(args.consider_for_ntp_most_visited);
}

TEST_F(HistoryTabHelperTest, NoOnUpdatedHistoryForNavigationOn404) {
  testing::NiceMock<MockObserver> mock_observer;
  base::CallbackListSubscription subscription =
      history_tab_helper()->RegisterOnUpdatedHistoryForNavigationCallback(
          base::BindRepeating(&MockObserver::OnUpdatedHistoryForNavigation,
                              base::Unretained(&mock_observer)));

  // Navigate to a URL that returns a 404 with a body.
  auto navigation_simulator =
      content::NavigationSimulator::CreateBrowserInitiated(
          GURL("http://someurl.com/custom404"), web_contents());
  navigation_simulator->Start();
  std::string raw_response_headers = "HTTP/1.1 404 Not Found\r\n\r\n";
  scoped_refptr<net::HttpResponseHeaders> response_headers =
      net::HttpResponseHeaders::TryToCreate(raw_response_headers);
  navigation_simulator->SetResponseHeaders(response_headers);
  std::string response_body = "Not found, sorry";
  mojo::ScopedDataPipeProducerHandle producer_handle;
  mojo::ScopedDataPipeConsumerHandle consumer_handle;
  ASSERT_EQ(MOJO_RESULT_OK,
            mojo::CreateDataPipe(response_body.size(), producer_handle,
                                 consumer_handle));
  navigation_simulator->SetResponseBody(std::move(consumer_handle));
  size_t actually_written_bytes = 0;
  ASSERT_EQ(MOJO_RESULT_OK,
            producer_handle->WriteData(base::as_byte_span(response_body),
                                       MOJO_WRITE_DATA_FLAG_NONE,
                                       actually_written_bytes));
  EXPECT_EQ(actually_written_bytes, response_body.size());

  // When calling HistoryTabHelper::DidFinishNavigation for a 404 navigation,
  // we should explicitly skip notifying observers for 404s, as 404 navigations
  // aren't relevant for them.
  EXPECT_CALL(mock_observer,
              OnUpdatedHistoryForNavigation(testing::_, testing::_, testing::_,
                                            testing::_))
      .Times(0);
  navigation_simulator->Commit();
}

TEST_F(HistoryTabHelperTest, ShouldUpdateTitleInHistory) {
  web_contents_tester()->NavigateAndCommit(page_url_);

  content::NavigationEntry* entry =
      web_contents()->GetController().GetLastCommittedEntry();
  ASSERT_NE(nullptr, entry);

  web_contents()->UpdateTitleForEntry(entry, u"title1");
  EXPECT_EQ("title1", QueryPageTitleFromHistory(page_url_));
}

TEST_F(HistoryTabHelperTest, ShouldLimitTitleUpdatesPerPage) {
  web_contents_tester()->NavigateAndCommit(page_url_);

  content::NavigationEntry* entry =
      web_contents()->GetController().GetLastCommittedEntry();
  ASSERT_NE(nullptr, entry);

  // The first 10 title updates are accepted and update history, as per
  // history::kMaxTitleChanges.
  for (int i = 1; i <= history::kMaxTitleChanges; ++i) {
    const std::string title = base::StringPrintf("title%d", i);
    web_contents()->UpdateTitleForEntry(entry, base::UTF8ToUTF16(title));
  }

  ASSERT_EQ("title10", QueryPageTitleFromHistory(page_url_));

  // Further updates should be ignored.
  web_contents()->UpdateTitleForEntry(entry, u"title11");
  EXPECT_EQ("title10", QueryPageTitleFromHistory(page_url_));
}

TEST_F(HistoryTabHelperTest, ShouldUpdateVisitDurationInHistory) {
  const GURL url1("https://url1.com");
  const GURL url2("https://url2.com");

  web_contents_tester()->NavigateAndCommit(url1);
  // The duration shouldn't be set yet, since the visit is still open.
  EXPECT_TRUE(QueryLastVisitDurationFromHistory(url1).is_zero());

  // Once the user navigates on, the duration of the first visit should be
  // populated.
  web_contents_tester()->NavigateAndCommit(url2);
  EXPECT_FALSE(QueryLastVisitDurationFromHistory(url1).is_zero());
  EXPECT_TRUE(QueryLastVisitDurationFromHistory(url2).is_zero());

  // Closing the tab should finish the second visit and populate its duration.
  DeleteContents();
  EXPECT_FALSE(QueryLastVisitDurationFromHistory(url2).is_zero());
}

TEST_F(HistoryTabHelperTest, CreateAddPageArgsReferringURLMainFrameNoReferrer) {
  NiceMock<content::MockNavigationHandle> navigation_handle(web_contents());
  navigation_handle.set_redirect_chain({GURL("https://someurl.com")});
  navigation_handle.set_previous_primary_main_frame_url(
      GURL("http://previousurl.com"));
  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(
          GURL("http://someurl.com"), base::Time(), 1, &navigation_handle);

  EXPECT_TRUE(args.referrer.is_empty());
}

TEST_F(HistoryTabHelperTest, CreateAddPageArgsHistoryTitleAfterPageReload) {
  NiceMock<content::MockNavigationHandle> navigation_handle(web_contents());
  navigation_handle.set_redirect_chain({GURL("https://someurl.com")});
  navigation_handle.set_previous_primary_main_frame_url(
      GURL("http://previousurl.com"));
  navigation_handle.set_reload_type(content::ReloadType::NORMAL);
  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(
          GURL("http://someurl.com"), base::Time(), 1, &navigation_handle);

  EXPECT_EQ(args.title, web_contents()->GetTitle());
}

TEST_F(HistoryTabHelperTest,
       CreateAddPageArgsHistoryTitleAfterPageReloadBypassingCache) {
  NiceMock<content::MockNavigationHandle> navigation_handle(web_contents());
  navigation_handle.set_redirect_chain({GURL("https://someurl.com")});
  navigation_handle.set_previous_primary_main_frame_url(
      GURL("http://previousurl.com"));
  navigation_handle.set_reload_type(content::ReloadType::BYPASSING_CACHE);
  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(
          GURL("http://someurl.com"), base::Time(), 1, &navigation_handle);

  EXPECT_EQ(args.title, web_contents()->GetTitle());
}

TEST_F(HistoryTabHelperTest,
       CreateAddPageArgsReferringURLMainFrameSameOriginReferrer) {
  NiceMock<content::MockNavigationHandle> navigation_handle(web_contents());
  navigation_handle.set_redirect_chain({GURL("https://someurl.com")});
  navigation_handle.set_previous_primary_main_frame_url(
      GURL("http://previousurl.com/abc"));
  auto referrer = blink::mojom::Referrer::New();
  referrer->url = navigation_handle.GetPreviousPrimaryMainFrameURL()
                      .DeprecatedGetOriginAsURL();
  referrer->policy = network::mojom::ReferrerPolicy::kDefault;
  navigation_handle.SetReferrer(std::move(referrer));
  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(
          GURL("http://someurl.com"), base::Time(), 1, &navigation_handle);

  EXPECT_EQ(args.referrer, GURL("http://previousurl.com/abc"));
}

TEST_F(HistoryTabHelperTest,
       CreateAddPageArgsReferringURLMainFrameSameOriginReferrerDifferentPath) {
  NiceMock<content::MockNavigationHandle> navigation_handle(web_contents());
  navigation_handle.set_redirect_chain({GURL("https://someurl.com")});
  navigation_handle.set_previous_primary_main_frame_url(
      GURL("http://previousurl.com/def"));
  auto referrer = blink::mojom::Referrer::New();
  referrer->url = GURL("http://previousurl.com/abc");
  referrer->policy = network::mojom::ReferrerPolicy::kDefault;
  navigation_handle.SetReferrer(std::move(referrer));
  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(
          GURL("http://someurl.com"), base::Time(), 1, &navigation_handle);

  EXPECT_EQ(args.referrer, GURL("http://previousurl.com/abc"));
}

TEST_F(HistoryTabHelperTest,
       CreateAddPageArgsReferringURLMainFrameCrossOriginReferrer) {
  NiceMock<content::MockNavigationHandle> navigation_handle(web_contents());
  auto referrer = blink::mojom::Referrer::New();
  referrer->url = GURL("http://crossorigin.com");
  referrer->policy = network::mojom::ReferrerPolicy::kDefault;
  navigation_handle.SetReferrer(std::move(referrer));
  navigation_handle.set_redirect_chain({GURL("https://someurl.com")});
  navigation_handle.set_previous_primary_main_frame_url(
      GURL("http://previousurl.com"));
  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(
          GURL("http://someurl.com"), base::Time(), 1, &navigation_handle);

  EXPECT_EQ(args.referrer, GURL("http://crossorigin.com"));
}

TEST_F(HistoryTabHelperTest, CreateAddPageArgsReferringURLNotMainFrame) {
  content::RenderFrameHostTester* main_rfh_tester =
      content::RenderFrameHostTester::For(main_rfh());
  main_rfh_tester->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* subframe = main_rfh_tester->AppendChild("subframe");
  NiceMock<content::MockNavigationHandle> navigation_handle(
      GURL("http://someurl.com"), subframe);
  navigation_handle.set_redirect_chain({GURL("https://someurl.com")});
  navigation_handle.set_previous_primary_main_frame_url(
      GURL("http://previousurl.com"));
  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(
          GURL("http://someurl.com"), base::Time(), 1, &navigation_handle);

  // Should default to referrer if not in main frame and the referrer should not
  // be sent to the arbitrary previous URL that is set.
  EXPECT_NE(args.referrer, GURL("http://previousurl.com"));
}

TEST_F(HistoryTabHelperTest, CreateAddPageArgsFrameUrlWithValidInitiator) {
  // Create our initiator RenderFrameHost.
  content::RenderFrameHostTester* main_rfh_tester =
      content::RenderFrameHostTester::For(main_rfh());
  main_rfh_tester->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* subframe = main_rfh_tester->AppendChild("subframe");
  const GURL initiator_url = GURL("http://previousurl.com");

  // Prepare a mock navigation from that initiator frame.
  const GURL test_url = GURL("http://testurl.com");
  NiceMock<content::MockNavigationHandle> navigation_handle(test_url, subframe);
  navigation_handle.set_initiator_origin(url::Origin::Create(initiator_url));
  // Simulate a navigation that is marked no-referrer (the value of which we
  // should ignore in favor of initiator origin).
  auto referrer = blink::mojom::Referrer::New();
  referrer->url = GURL();
  referrer->policy = network::mojom::ReferrerPolicy::kNever;
  navigation_handle.SetReferrer(std::move(referrer));
  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(test_url, base::Time(), 1,
                                                     &navigation_handle);

  // `frame_url` should default to the last committed URL of the initiator
  // RenderFrameHost.
  ASSERT_TRUE(args.frame_url.has_value());
  EXPECT_EQ(args.frame_url.value(), initiator_url);
}

TEST_F(HistoryTabHelperTest, CreateAddPageArgsFrameUrlWithInvalidInitiator) {
  // Create our initiator RenderFrameHost but do not set the initiator origin.
  // This simulates an invalid or missing initiator frame.
  content::RenderFrameHostTester* main_rfh_tester =
      content::RenderFrameHostTester::For(main_rfh());
  main_rfh_tester->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* subframe = main_rfh_tester->AppendChild("subframe");

  // Prepare a mock navigation from that initiator frame.
  const GURL test_url = GURL("http://testurl.com");
  NiceMock<content::MockNavigationHandle> navigation_handle(test_url, subframe);
  // Set a valid referrer with a default referrer policy.
  auto referrer = blink::mojom::Referrer::New();
  referrer->url = test_url;
  referrer->policy = network::mojom::ReferrerPolicy::kDefault;
  navigation_handle.SetReferrer(std::move(referrer));
  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(test_url, base::Time(), 1,
                                                     &navigation_handle);

  // `frame_url` should fall back on referrer when we have an invalid initiator
  // origin.
  ASSERT_TRUE(args.frame_url.has_value());
  EXPECT_EQ(args.frame_url.value(), test_url);
}

TEST_F(HistoryTabHelperTest, CreateAddPageArgsHasOpenerWebContentsFirstPage) {
  std::unique_ptr<content::WebContents> opener_web_contents =
      CreateTestWebContents();
  content::WebContentsTester* opener_web_contents_tester =
      content::WebContentsTester::For(opener_web_contents.get());
  opener_web_contents_tester->NavigateAndCommit(
      GURL("https://opensnewtab.com/"));
  HistoryTabHelper::CreateForWebContents(opener_web_contents.get());
  HistoryTabHelper::FromWebContents(opener_web_contents.get())
      ->DidOpenRequestedURL(web_contents(), nullptr,
                            GURL("http://someurl.com/"), content::Referrer(),
                            ui::mojom::WindowOpenDisposition::kNewWindow,
                            ui::PAGE_TRANSITION_LINK, false, true);

  content::RenderFrameHostTester* main_rfh_tester =
      content::RenderFrameHostTester::For(main_rfh());
  main_rfh_tester->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* subframe = main_rfh_tester->AppendChild("subframe");
  NiceMock<content::MockNavigationHandle> navigation_handle(
      GURL("http://someurl.com"), subframe);
  navigation_handle.set_redirect_chain({GURL("http://someurl.com")});
  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(
          GURL("http://someurl.com"), base::Time(), 1, &navigation_handle);

  ASSERT_TRUE(args.opener.has_value());
  EXPECT_EQ(args.opener->url, GURL("https://opensnewtab.com/"));

  // When previous primary main frame is empty and our navigation type is LINK,
  // the top_level_url should be replaced by a valid opener URL.
  ASSERT_TRUE(args.top_level_url.has_value());
  EXPECT_EQ(args.top_level_url.value(), args.opener->url);
}

TEST_F(HistoryTabHelperTest, CreateAddPageArgsHasLiveOriginalOpenerChain) {
  // Prepare the original opener WebContents that will serve as the root of the
  // live original opener chain.
  std::unique_ptr<content::WebContents> live_original_opener =
      CreateTestWebContents();
  content::WebContentsTester* live_original_tester =
      content::WebContentsTester::For(live_original_opener.get());
  live_original_tester->NavigateAndCommit(GURL("https://opensnewtab.com/"));

  // The web_contents() for this test will have an empty opener property
  // but a valid live original opener chain. This mimics behavior such as
  // clicking on a link which opens in a new tab.
  content::WebContentsTester::For(web_contents())
      ->SetOriginalOpener(live_original_opener.get());

  // We want to create a HistoryTabHelper for the WebContents with an empty
  // opener, so the `top_level_url` is forced to be constructed with the live
  // original opener chain instead.
  HistoryTabHelper::CreateForWebContents(web_contents());
  HistoryTabHelper::FromWebContents(web_contents())
      ->DidOpenRequestedURL(web_contents(), nullptr,
                            GURL("http://someurl.com/"), content::Referrer(),
                            ui::mojom::WindowOpenDisposition::kNewWindow,
                            ui::PAGE_TRANSITION_LINK, false, true);

  // Preparing the NavigationHandle that HistoryTabHelper will use to construct
  // the HistoryAddPageArgs.
  content::RenderFrameHostTester* main_rfh_tester =
      content::RenderFrameHostTester::For(main_rfh());
  main_rfh_tester->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* subframe = main_rfh_tester->AppendChild("subframe");
  NiceMock<content::MockNavigationHandle> navigation_handle(
      GURL("http://someurl.com"), subframe);
  navigation_handle.set_redirect_chain({GURL("http://someurl.com")});

  // Construct the HistoryAddPageArgs taking into consideration the WebContents
  // environment and NavigationHandle.
  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(
          GURL("http://someurl.com"), base::Time(), 1, &navigation_handle);

  // When previous primary main frame and opener URLs are invalid, the
  // `top_level_url` should be populated with the live original opener URL.
  ASSERT_TRUE(args.top_level_url.has_value());
  EXPECT_EQ(args.top_level_url.value(), GURL("https://opensnewtab.com/"));
}

TEST_F(HistoryTabHelperTest, CreateAddPageArgsSameDocNavigationUsesOpener) {
  content::RenderFrameHostTester* main_rfh_tester =
      content::RenderFrameHostTester::For(main_rfh());
  main_rfh_tester->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* subframe = main_rfh_tester->AppendChild("subframe");
  NiceMock<content::MockNavigationHandle> navigation_handle(
      GURL("http://someurl.com"), subframe);
  navigation_handle.set_redirect_chain({GURL("https://someurl.com")});
  navigation_handle.set_previous_primary_main_frame_url(
      GURL("http://previousurl.com"));
  navigation_handle.set_is_same_document(true);
  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(
          GURL("http://someurl.com"), base::Time(), 1, &navigation_handle);

  ASSERT_TRUE(args.opener.has_value());
  EXPECT_EQ(args.opener->url, GURL("http://previousurl.com/"));
}

TEST_F(HistoryTabHelperTest,
       CreateAddPageArgsHasOpenerWebContentsNotFirstPage) {
  std::unique_ptr<content::WebContents> opener_web_contents =
      CreateTestWebContents();
  content::WebContentsTester* opener_web_contents_tester =
      content::WebContentsTester::For(opener_web_contents.get());
  opener_web_contents_tester->NavigateAndCommit(
      GURL("https://opensnewtab.com/"));

  HistoryTabHelper::CreateForWebContents(opener_web_contents.get());
  HistoryTabHelper::FromWebContents(opener_web_contents.get())
      ->DidOpenRequestedURL(web_contents(), nullptr,
                            GURL("http://someurl.com/"), content::Referrer(),
                            ui::mojom::WindowOpenDisposition::kNewWindow,
                            ui::PAGE_TRANSITION_LINK, false, true);

  content::RenderFrameHostTester* main_rfh_tester =
      content::RenderFrameHostTester::For(main_rfh());
  main_rfh_tester->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* subframe = main_rfh_tester->AppendChild("subframe");
  NiceMock<content::MockNavigationHandle> navigation_handle(
      GURL("http://someurl.com/2"), subframe);
  navigation_handle.set_redirect_chain({GURL("http://someurl.com/2")});
  navigation_handle.set_previous_primary_main_frame_url(
      GURL("http://someurl.com"));
  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(
          GURL("http://someurl.com"), base::Time(), 1, &navigation_handle);

  EXPECT_FALSE(args.opener.has_value());

  // When there is a valid previous primary main frame, top-level url should
  // not be overwritten by an opener or live opener chain URL.
  ASSERT_TRUE(args.top_level_url.has_value());
  ASSERT_EQ(args.top_level_url.value(), GURL("http://someurl.com"));
}

TEST_F(HistoryTabHelperTest,
       CreateAddPageArgsPopulatesOnVisitContextAnnotations) {
  NiceMock<content::MockNavigationHandle> navigation_handle(web_contents());
  navigation_handle.set_redirect_chain({GURL("https://someurl.com")});

  std::string raw_response_headers = "HTTP/1.1 234 OK\r\n\r\n";
  scoped_refptr<net::HttpResponseHeaders> response_headers =
      net::HttpResponseHeaders::TryToCreate(raw_response_headers);
  DCHECK(response_headers);
  navigation_handle.set_response_headers(response_headers);

  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(
          GURL("https://someurl.com"), base::Time(), 1, &navigation_handle);

  // Make sure the `context_annotations` are populated.
  ASSERT_TRUE(args.context_annotations.has_value());
  // Most of the actual fields can't be verified here, because the corresponding
  // data sources don't exist in this unit test (e.g. there's no Browser, no
  // other TabHelpers, etc). At least check the response code that was set up
  // above.
  EXPECT_EQ(args.context_annotations->response_code, 234);
}

TEST_F(HistoryTabHelperTest,
       CreateAddPageArgsWithoutActorTaskSetsBrowsedSource) {
  NiceMock<content::MockNavigationHandle> navigation_handle(web_contents());
  navigation_handle.set_redirect_chain({GURL("https://someurl.com")});

  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(
          GURL("https://someurl.com"), base::Time(), 1, &navigation_handle);

  EXPECT_EQ(args.visit_source, history::VisitSource::SOURCE_BROWSED);
  EXPECT_FALSE(args.actor_task_id.has_value());
}

TEST_F(HistoryTabHelperTest,
       CreateAddPageArgsPopulatesActorTaskIdFromServiceFallback) {
  base::test::ScopedFeatureList scoped_feature_list(features::kGlicActor);

  actor::ActorKeyedServiceFactory::GetInstance()->SetTestingFactory(
      profile(), base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
        return std::make_unique<actor::ActorKeyedServiceFake>(
            Profile::FromBrowserContext(context));
      }));

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetProfile).WillByDefault(testing::Return(profile()));
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                       &mock_tab);

  auto* actor_service = static_cast<actor::ActorKeyedServiceFake*>(
      actor::ActorKeyedService::Get(profile()));
  actor_service->GetSurfaceRegistry().OnTabCreated(mock_tab);
  actor::TaskId task_id = actor_service->CreateTaskForTesting();
  actor_service->GetTask(task_id)->AddActorSurface(
      actor::ActorSurfaceHandle::From(mock_tab.GetHandle()),
      /*stop_task_on_detach=*/true, base::DoNothing());

  // Mock navigation with no NavigationUIData (e.g. same-document navigation).
  NiceMock<content::MockNavigationHandle> navigation_handle(web_contents());
  navigation_handle.set_redirect_chain({GURL("https://someurl.com")});
  ON_CALL(navigation_handle, GetNavigationUIData())
      .WillByDefault(testing::Return(nullptr));

  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(
          GURL("https://someurl.com"), base::Time(), 1, &navigation_handle);

  EXPECT_EQ(args.visit_source, history::VisitSource::SOURCE_ACTOR);
  ASSERT_TRUE(args.actor_task_id.has_value());
  EXPECT_EQ(args.actor_task_id.value(), task_id.value());
}

TEST_F(HistoryTabHelperTest,
       SkipsHistoryRecordingWhenSkipActorHistoryRecordingInNavigationUIData) {
  base::test::ScopedFeatureList scoped_feature_list(features::kGlicActor);

  actor::ActorKeyedServiceFactory::GetInstance()->SetTestingFactory(
      profile(), base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
        return std::make_unique<actor::ActorKeyedServiceFake>(
            Profile::FromBrowserContext(context));
      }));
  web_contents_tester()->NavigateAndCommit(page_url_);

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetProfile).WillByDefault(testing::Return(profile()));
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                       &mock_tab);

  auto* actor_service = static_cast<actor::ActorKeyedServiceFake*>(
      actor::ActorKeyedService::Get(profile()));
  actor_service->GetSurfaceRegistry().OnTabCreated(mock_tab);
  actor::ActorTaskOptions options;
  options.skip_history_recording = true;
  actor::TaskId task_id = actor_service->CreateTaskForTesting(
      actor::TestTaskSourceInfo(), std::move(options));
  actor_service->GetTask(task_id)->AddActorSurface(
      actor::ActorSurfaceHandle::From(mock_tab.GetHandle()),
      /*stop_task_on_detach=*/true, base::DoNothing());

  testing::NiceMock<MockObserver> mock_observer;
  base::CallbackListSubscription subscription =
      history_tab_helper()->RegisterOnUpdatedHistoryForNavigationCallback(
          base::BindRepeating(&MockObserver::OnUpdatedHistoryForNavigation,
                              base::Unretained(&mock_observer)));

  const GURL skipped_url("https://skipped.example.com");
  web_contents()->GetController().GetLastCommittedEntry()->SetVirtualURL(
      skipped_url);
  NiceMock<content::MockNavigationHandle> navigation_handle(skipped_url,
                                                            main_rfh());
  navigation_handle.set_has_committed(true);
  navigation_handle.set_redirect_chain({skipped_url});
  ON_CALL(navigation_handle, ShouldUpdateHistory())
      .WillByDefault(testing::Return(true));

  ChromeNavigationUIData handle_ui_data(&navigation_handle);
  EXPECT_EQ(handle_ui_data.actor_task_id(), task_id);
  EXPECT_TRUE(handle_ui_data.skip_actor_history_recording());

  std::unique_ptr<content::NavigationUIData> cloned_ui_data =
      handle_ui_data.Clone();
  EXPECT_TRUE(static_cast<ChromeNavigationUIData*>(cloned_ui_data.get())
                  ->skip_actor_history_recording());

  ON_CALL(navigation_handle, GetNavigationUIData())
      .WillByDefault(testing::Return(&handle_ui_data));

  actor_service->StopTaskForTesting(
      task_id, actor::ActorTask::StoppedReason::kTaskComplete);

  EXPECT_CALL(mock_observer,
              OnUpdatedHistoryForNavigation(testing::_, testing::_, testing::_,
                                            testing::_))
      .Times(0);
  static_cast<content::WebContentsObserver*>(history_tab_helper())
      ->DidFinishNavigation(&navigation_handle);

  EXPECT_FALSE(HasURLInHistory(skipped_url));
}

TEST_F(HistoryTabHelperTest,
       SkipsHistoryRecordingFromServiceFallbackWhenSkipHistoryRecordingIsTrue) {
  base::test::ScopedFeatureList scoped_feature_list(features::kGlicActor);

  actor::ActorKeyedServiceFactory::GetInstance()->SetTestingFactory(
      profile(), base::BindRepeating([](content::BrowserContext* context)
                                         -> std::unique_ptr<KeyedService> {
        return std::make_unique<actor::ActorKeyedServiceFake>(
            Profile::FromBrowserContext(context));
      }));
  web_contents_tester()->NavigateAndCommit(page_url_);

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetProfile).WillByDefault(testing::Return(profile()));
  tabs::TabLookupFromWebContents::CreateForWebContents(web_contents(),
                                                       &mock_tab);

  auto* actor_service = static_cast<actor::ActorKeyedServiceFake*>(
      actor::ActorKeyedService::Get(profile()));
  actor_service->GetSurfaceRegistry().OnTabCreated(mock_tab);
  actor::ActorTaskOptions options;
  options.skip_history_recording = true;
  actor::TaskId task_id = actor_service->CreateTaskForTesting(
      actor::TestTaskSourceInfo(), std::move(options));
  actor_service->GetTask(task_id)->AddActorSurface(
      actor::ActorSurfaceHandle::From(mock_tab.GetHandle()),
      /*stop_task_on_detach=*/true, base::DoNothing());

  testing::NiceMock<MockObserver> mock_observer;
  base::CallbackListSubscription subscription =
      history_tab_helper()->RegisterOnUpdatedHistoryForNavigationCallback(
          base::BindRepeating(&MockObserver::OnUpdatedHistoryForNavigation,
                              base::Unretained(&mock_observer)));

  const GURL skipped_url("https://fallback-skipped.example.com");
  web_contents()->GetController().GetLastCommittedEntry()->SetVirtualURL(
      skipped_url);
  NiceMock<content::MockNavigationHandle> skipped_handle(skipped_url,
                                                         main_rfh());
  skipped_handle.set_has_committed(true);
  skipped_handle.set_redirect_chain({skipped_url});
  ON_CALL(skipped_handle, ShouldUpdateHistory())
      .WillByDefault(testing::Return(true));
  ON_CALL(skipped_handle, GetNavigationUIData())
      .WillByDefault(testing::Return(nullptr));

  EXPECT_CALL(mock_observer,
              OnUpdatedHistoryForNavigation(testing::_, testing::_, testing::_,
                                            testing::_))
      .Times(0);
  static_cast<content::WebContentsObserver*>(history_tab_helper())
      ->DidFinishNavigation(&skipped_handle);
  EXPECT_FALSE(HasURLInHistory(skipped_url));

  actor_service->StopTaskForTesting(
      task_id, actor::ActorTask::StoppedReason::kTaskComplete);

  actor::TaskId normal_task_id = actor_service->CreateTaskForTesting();
  actor_service->GetTask(normal_task_id)
      ->AddActorSurface(actor::ActorSurfaceHandle::From(mock_tab.GetHandle()),
                        /*stop_task_on_detach=*/true, base::DoNothing());

  const GURL recorded_url("https://recorded.example.com");
  web_contents()->GetController().GetLastCommittedEntry()->SetVirtualURL(
      recorded_url);
  NiceMock<content::MockNavigationHandle> recorded_handle(recorded_url,
                                                          main_rfh());
  recorded_handle.set_has_committed(true);
  recorded_handle.set_redirect_chain({recorded_url});
  ON_CALL(recorded_handle, ShouldUpdateHistory())
      .WillByDefault(testing::Return(true));
  ON_CALL(recorded_handle, GetNavigationUIData())
      .WillByDefault(testing::Return(nullptr));

  EXPECT_CALL(mock_observer, OnUpdatedHistoryForNavigation(
                                 testing::_, true, testing::_, recorded_url))
      .Times(1);
  static_cast<content::WebContentsObserver*>(history_tab_helper())
      ->DidFinishNavigation(&recorded_handle);
  EXPECT_TRUE(HasURLInHistory(recorded_url));
}

TEST_F(HistoryTabHelperTest, DoesNotUpdateTitleWhenHistoryRecordingIsSkipped) {
  base::test::ScopedFeatureList scoped_feature_list(features::kGlicActor);
  UseFakeActorService();

  web_contents_tester()->NavigateAndCommit(page_url_);
  web_contents()->UpdateTitleForEntry(
      web_contents()->GetController().GetLastCommittedEntry(), u"title1");
  ASSERT_EQ("title1", QueryPageTitleFromHistory(page_url_));

  tabs::MockTabInterface mock_tab;
  const actor::TaskId task_id = StartSkipHistoryTask(mock_tab);
  web_contents_tester()->NavigateAndCommit(page_url_);
  web_contents()->UpdateTitleForEntry(
      web_contents()->GetController().GetLastCommittedEntry(), u"title2");
  EXPECT_EQ("title1", QueryPageTitleFromHistory(page_url_));

  StopTask(task_id);
  web_contents()->UpdateTitleForEntry(
      web_contents()->GetController().GetLastCommittedEntry(),
      u"title_after_stop");
  EXPECT_EQ("title1", QueryPageTitleFromHistory(page_url_));

  web_contents_tester()->NavigateAndCommit(page_url_);
  web_contents()->UpdateTitleForEntry(
      web_contents()->GetController().GetLastCommittedEntry(), u"title3");
  EXPECT_EQ("title3", QueryPageTitleFromHistory(page_url_));
}

TEST_F(HistoryTabHelperTest,
       DoesNotAnnotateEarlierVisitWhenHistoryRecordingIsSkipped) {
  base::test::ScopedFeatureList scoped_feature_list(features::kGlicActor);
  UseFakeActorService();

  const GURL url1("https://url1.com/1");
  const GURL url2("https://url1.com/2");
  web_contents_tester()->NavigateAndCommit(url1);
  web_contents_tester()->NavigateAndCommit(url2);

  tabs::MockTabInterface mock_tab;
  const actor::TaskId task_id = StartSkipHistoryTask(mock_tab);

  web_contents_tester()->NavigateAndCommit(url1);
  translate::LanguageDetectionDetails details;
  details.adopted_language = "fr";
  static_cast<translate::TranslateDriver::LanguageDetectionObserver*>(
      history_tab_helper())
      ->OnLanguageDetermined(details);
  std::optional<history::VisitContentAnnotations> content_annotations =
      QueryLastVisitContentAnnotations(url1);
  ASSERT_TRUE(content_annotations);
  EXPECT_TRUE(content_annotations->page_language.empty());

  web_contents_tester()->NavigateAndCommit(url2);
  history_tab_helper()->OnPasswordStateUpdated(
      sessions::SerializedNavigationEntry::HAS_PASSWORD_FIELD);
  content_annotations = QueryLastVisitContentAnnotations(url2);
  ASSERT_TRUE(content_annotations);
  EXPECT_EQ(history::VisitContentAnnotations::PasswordState::kUnknown,
            content_annotations->password_state);

  StopTask(task_id);
  static_cast<translate::TranslateDriver::LanguageDetectionObserver*>(
      history_tab_helper())
      ->OnLanguageDetermined(details);
  history_tab_helper()->OnPasswordStateUpdated(
      sessions::SerializedNavigationEntry::HAS_PASSWORD_FIELD);
  content_annotations = QueryLastVisitContentAnnotations(url2);
  ASSERT_TRUE(content_annotations);
  EXPECT_TRUE(content_annotations->page_language.empty());
  EXPECT_EQ(history::VisitContentAnnotations::PasswordState::kUnknown,
            content_annotations->password_state);

  web_contents_tester()->NavigateAndCommit(url1);
  static_cast<translate::TranslateDriver::LanguageDetectionObserver*>(
      history_tab_helper())
      ->OnLanguageDetermined(details);
  content_annotations = QueryLastVisitContentAnnotations(url1);
  ASSERT_TRUE(content_annotations);
  EXPECT_EQ("fr", content_annotations->page_language);

  web_contents_tester()->NavigateAndCommit(url2);
  history_tab_helper()->OnPasswordStateUpdated(
      sessions::SerializedNavigationEntry::HAS_PASSWORD_FIELD);
  content_annotations = QueryLastVisitContentAnnotations(url2);
  ASSERT_TRUE(content_annotations);
  EXPECT_EQ(history::VisitContentAnnotations::PasswordState::kHasPasswordField,
            content_annotations->password_state);
}

TEST_F(HistoryTabHelperTest,
       DoesNotUpdateTitleOnErrorPageWhenHistoryRecordingIsSkipped) {
  base::test::ScopedFeatureList scoped_feature_list(features::kGlicActor);
  UseFakeActorService();

  web_contents_tester()->NavigateAndCommit(page_url_);
  web_contents()->UpdateTitleForEntry(
      web_contents()->GetController().GetLastCommittedEntry(), u"title1");
  ASSERT_EQ("title1", QueryPageTitleFromHistory(page_url_));

  tabs::MockTabInterface mock_tab;
  const actor::TaskId task_id = StartSkipHistoryTask(mock_tab);

  base::HistogramTester histogram_tester;
  auto actor_error_simulator =
      content::NavigationSimulator::CreateBrowserInitiated(page_url_,
                                                           web_contents());
  actor_error_simulator->Fail(net::ERR_CONNECTION_FAILED);
  actor_error_simulator->CommitErrorPage();
  histogram_tester.ExpectUniqueSample("History.ShouldUpdateHistory", false, 1);

  web_contents()->UpdateTitleForEntry(
      web_contents()->GetController().GetLastCommittedEntry(), u"error_title");
  EXPECT_EQ("title1", QueryPageTitleFromHistory(page_url_));

  StopTask(task_id);
  web_contents()->UpdateTitleForEntry(
      web_contents()->GetController().GetLastCommittedEntry(),
      u"error_title_after_stop");
  EXPECT_EQ("title1", QueryPageTitleFromHistory(page_url_));

  auto user_error_simulator =
      content::NavigationSimulator::CreateBrowserInitiated(page_url_,
                                                           web_contents());
  user_error_simulator->Fail(net::ERR_CONNECTION_FAILED);
  user_error_simulator->CommitErrorPage();
  histogram_tester.ExpectUniqueSample("History.ShouldUpdateHistory", false, 2);

  web_contents()->UpdateTitleForEntry(
      web_contents()->GetController().GetLastCommittedEntry(),
      u"user_error_title");
  EXPECT_EQ("user_error_title", QueryPageTitleFromHistory(page_url_));
}

TEST_F(HistoryTabHelperTest,
       PreservesSkippedStateAcrossSameDocumentReplaceState) {
  base::test::ScopedFeatureList scoped_feature_list(features::kGlicActor);
  UseFakeActorService();

  web_contents_tester()->NavigateAndCommit(page_url_);
  web_contents()->UpdateTitleForEntry(
      web_contents()->GetController().GetLastCommittedEntry(), u"title1");
  ASSERT_EQ("title1", QueryPageTitleFromHistory(page_url_));

  tabs::MockTabInterface mock_tab;
  const actor::TaskId task_id = StartSkipHistoryTask(mock_tab);
  web_contents_tester()->NavigateAndCommit(page_url_);
  StopTask(task_id);

  base::HistogramTester histogram_tester;
  auto replace_state_simulator =
      content::NavigationSimulator::CreateRendererInitiated(page_url_,
                                                            main_rfh());
  replace_state_simulator->SetHasUserGesture(false);
  replace_state_simulator->CommitSameDocument();
  histogram_tester.ExpectUniqueSample("History.ShouldUpdateHistory", false, 1);

  web_contents()->UpdateTitleForEntry(
      web_contents()->GetController().GetLastCommittedEntry(),
      u"title_after_replace_state");
  EXPECT_EQ("title1", QueryPageTitleFromHistory(page_url_));

  const GURL section_url = page_url_.Resolve("#section");
  auto same_doc_simulator =
      content::NavigationSimulator::CreateRendererInitiated(section_url,
                                                            main_rfh());
  same_doc_simulator->CommitSameDocument();
  histogram_tester.ExpectBucketCount("History.ShouldUpdateHistory", true, 1);

  web_contents()->UpdateTitleForEntry(
      web_contents()->GetController().GetLastCommittedEntry(), u"title2");
  EXPECT_EQ("title1", QueryPageTitleFromHistory(page_url_));
  EXPECT_EQ("title2", QueryPageTitleFromHistory(section_url));
}

TEST_F(HistoryTabHelperTest, PreservesSkippedStateAcrossSubframeNavigation) {
  base::test::ScopedFeatureList scoped_feature_list(features::kGlicActor);
  UseFakeActorService();

  web_contents_tester()->NavigateAndCommit(page_url_);
  web_contents()->UpdateTitleForEntry(
      web_contents()->GetController().GetLastCommittedEntry(), u"title1");
  ASSERT_EQ("title1", QueryPageTitleFromHistory(page_url_));

  tabs::MockTabInterface mock_tab;
  const actor::TaskId task_id = StartSkipHistoryTask(mock_tab);
  web_contents_tester()->NavigateAndCommit(page_url_);
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  subframe = content::NavigationSimulator::NavigateAndCommitFromDocument(
      GURL("https://subframe1.example.com"), subframe);
  StopTask(task_id);

  base::HistogramTester histogram_tester;
  auto subframe_simulator =
      content::NavigationSimulator::CreateRendererInitiated(
          GURL("https://subframe2.example.com"), subframe);
  subframe_simulator->SetTransition(ui::PAGE_TRANSITION_MANUAL_SUBFRAME);
  subframe_simulator->Commit();
  histogram_tester.ExpectUniqueSample("History.ShouldUpdateHistory", true, 1);

  web_contents()->UpdateTitleForEntry(
      web_contents()->GetController().GetLastCommittedEntry(),
      u"title_after_subframe");
  EXPECT_EQ("title1", QueryPageTitleFromHistory(page_url_));
}

#if BUILDFLAG(IS_ANDROID)
TEST_F(HistoryTabHelperTest, CreateAddPageArgsPopulatesAppId) {
  NiceMock<content::MockNavigationHandle> navigation_handle(web_contents());
  navigation_handle.set_redirect_chain({GURL("https://someurl.com")});

  std::string raw_response_headers = "HTTP/1.1 234 OK\r\n\r\n";
  scoped_refptr<net::HttpResponseHeaders> response_headers =
      net::HttpResponseHeaders::TryToCreate(raw_response_headers);
  DCHECK(response_headers);
  navigation_handle.set_response_headers(response_headers);

  history_tab_helper()->SetAppId("org.chromium.testapp");

  history::HistoryAddPageArgs args =
      history_tab_helper()->CreateHistoryAddPageArgs(
          GURL("https://someurl.com"), base::Time(), 1, &navigation_handle);

  // Make sure the `app_id` is populated.
  ASSERT_EQ(*args.app_id, "org.chromium.testapp");
}

TEST_F(HistoryTabHelperTest, NonFeedNavigationsDoContributeToMostVisited) {
  GURL new_url("http://newurl.com");

  EXPECT_CALL(test_feed_api_, WasUrlRecentlyNavigatedFromFeed(new_url))
      .WillOnce(testing::Return(false));
  web_contents_tester()->NavigateAndCommit(new_url,
                                           ui::PAGE_TRANSITION_AUTO_BOOKMARK);

  EXPECT_THAT(GetMostVisitedURLSet(), testing::Contains(new_url));
}

TEST_F(HistoryTabHelperTest, FeedNavigationsDoNotContributeToMostVisited) {
  GURL new_url("http://newurl.com");
  EXPECT_CALL(test_feed_api_, WasUrlRecentlyNavigatedFromFeed(new_url))
      .WillOnce(testing::Return(true));
  web_contents_tester()->NavigateAndCommit(new_url,
                                           ui::PAGE_TRANSITION_AUTO_BOOKMARK);

  EXPECT_THAT(GetMostVisitedURLSet(), testing::Not(testing::Contains(new_url)));
}

TEST_F(HistoryTabHelperTest,
       SetClearAppIdAfterFirstCommitSurvivesHistoryServiceShutdown) {
  // Build a profile without HistoryService so eager KeyedServices (e.g.
  // BrowsingDataHistoryObserverService) do not attach to HistoryService before
  // we shut it down mid-test out of DependencyManager order.
  std::unique_ptr<TestingProfile> local_profile =
      TestingProfile::Builder().Build();
  HistoryServiceFactory::GetInstance()->SetTestingFactory(
      local_profile.get(), HistoryServiceFactory::GetDefaultFactory());
  ASSERT_TRUE(HistoryServiceFactory::GetForProfile(
      local_profile.get(), ServiceAccessType::IMPLICIT_ACCESS));

  std::unique_ptr<content::WebContents> local_contents =
      content::WebContentsTester::CreateTestWebContents(local_profile.get(),
                                                        nullptr);
  HistoryTabHelper::CreateForWebContents(local_contents.get());
  HistoryTabHelper* tab_helper =
      HistoryTabHelper::FromWebContents(local_contents.get());
  tab_helper->SetAppId("org.chromium.testapp");
  tab_helper->SetClearAppIdAfterFirstCommit();

  // Shut down and destroy HistoryService while HistoryTabHelper is still alive.
  HistoryServiceFactory::GetInstance()->SetTestingFactory(
      local_profile.get(), BrowserContextKeyedServiceFactory::TestingFactory());

  // Destroying HistoryTabHelper after HistoryService deletion must not touch a
  // dangling HistoryService pointer.
  local_contents.reset();
}

TEST_F(HistoryTabHelperTest,
       SetClearAppIdAfterFirstCommitClearsAppIdAndResetsObservation) {
  history_tab_helper()->SetAppId("org.chromium.testapp");
  history_tab_helper()->SetClearAppIdAfterFirstCommit();
  // Calling SetClearAppIdAfterFirstCommit again before a commit should be safe
  // and not double-register the observer.
  history_tab_helper()->SetClearAppIdAfterFirstCommit();

  const GURL new_url("https://example.com/");
  web_contents_tester()->NavigateAndCommit(new_url);
  EXPECT_TRUE(HasURLInHistory(new_url));
  EXPECT_EQ(std::nullopt, history_tab_helper()->GetAppId());

  // Setting a new app_id and committing a second navigation must leave app_id
  // intact, proving OnURLVisited stopped observing HistoryService.
  history_tab_helper()->SetAppId("org.chromium.secondapp");
  const GURL second_url("https://example.com/second");
  web_contents_tester()->NavigateAndCommit(second_url);
  EXPECT_TRUE(HasURLInHistory(second_url));
  EXPECT_EQ("org.chromium.secondapp", history_tab_helper()->GetAppId());
}

#endif  // BUILDFLAG(IS_ANDROID)

class HistoryTabHelperMPArchTest : public HistoryTabHelperTest {
 public:
  HistoryTabHelperMPArchTest() {
    scoped_feature_list_.InitAndDisableFeature(
        // Disable the memory requirement of Prerender2 so the test can run
        // on any bot.
        blink::features::kPrerender2MemoryControls);
  }
  ~HistoryTabHelperMPArchTest() override = default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(HistoryTabHelperMPArchTest, DoNotAffectToLimitTitleUpdates) {
  content::test::ScopedPrerenderWebContentsDelegate web_contents_delegate(
      *web_contents());

  web_contents_tester()->NavigateAndCommit(page_url_);

  content::NavigationEntry* entry =
      web_contents()->GetController().GetLastCommittedEntry();
  ASSERT_NE(nullptr, entry);

  // The first 10 title updates are accepted and update history, as per
  // history::kMaxTitleChanges.
  for (int i = 1; i <= history::kMaxTitleChanges; ++i) {
    const std::string title = base::StringPrintf("title%d", i);
    web_contents()->UpdateTitleForEntry(entry, base::UTF8ToUTF16(title));
  }

  ASSERT_EQ("title10", QueryPageTitleFromHistory(page_url_));

  // Further updates should be ignored.
  web_contents()->UpdateTitleForEntry(entry, u"title11");
  EXPECT_EQ("title10", QueryPageTitleFromHistory(page_url_));

  // Navigate a prerendering page.
  const GURL prerender_url = page_url_.Resolve("?prerendering");
  std::unique_ptr<content::NavigationSimulator> simulator =
      content::WebContentsTester::For(web_contents())
          ->AddPrerenderAndStartNavigation(prerender_url);
  ASSERT_NE(nullptr, simulator);
  simulator->Commit();

  // Further updates should be ignored.
  web_contents()->UpdateTitleForEntry(entry, u"title12");
  EXPECT_EQ("title10", QueryPageTitleFromHistory(page_url_));
}
