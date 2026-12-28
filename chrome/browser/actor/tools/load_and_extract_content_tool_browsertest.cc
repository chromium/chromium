// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback_list.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/actor/actor_enterprise_policy_checker.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_proto_conversion.h"
#include "chrome/browser/actor/actor_tab_close_skip_beforeunload_user_data.h"
#include "chrome/browser/actor/actor_task.h"
#include "chrome/browser/actor/actor_test_util.h"
#include "chrome/browser/actor/tools/load_and_extract_content_tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/common/actor.mojom.h"
#include "components/actor/core/actor_features.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/core/aggregated_journal.h"
#include "components/actor/core/safety_list_manager.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/optimization_guide/proto/features/actions_data.pb.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/page_content_annotations/content/page_context_fetcher_options.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver_set.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "net/base/url_util.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom-test-utils.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content.mojom.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace actor {

namespace {

using TabObservation = optimization_guide::proto::TabObservation;
using TabObservationResult = TabObservation::TabObservationResult;
using ActionsResult = optimization_guide::proto::ActionsResult;

// Returns a vector of URLs with all copies of `about:blank` removed.
std::vector<GURL> IgnoreAboutBlank(base::span<const GURL> urls) {
  std::vector<GURL> result;
  result.reserve(urls.size());
  std::ranges::remove_copy(urls, std::back_inserter(result),
                           GURL(url::kAboutBlankURL));
  return result;
}

class ActorLoadAndExtractContentToolBrowserTest : public ActorToolsTest {
 public:
  ActorLoadAndExtractContentToolBrowserTest() = default;
  ~ActorLoadAndExtractContentToolBrowserTest() override = default;

  void SetUpOnMainThread() override {
    ActorToolsTest::SetUpOnMainThread();
    browser()->GetWindow()->Show();
    browser()->GetWindow()->Activate();
    ASSERT_TRUE(base::test::RunUntil([&]() { return browser()->IsActive(); }));
    embedded_test_server()->RegisterRequestHandler(base::BindRepeating(
        &ActorLoadAndExtractContentToolBrowserTest::HandleStallRequest,
        base::Unretained(this)));
    embedded_test_server()->RegisterRequestHandler(
        base::BindRepeating(&ActorLoadAndExtractContentToolBrowserTest::
                                HandleReplaceStateBlockedRequest,
                            base::Unretained(this)));
    ASSERT_TRUE(embedded_test_server()->Start());

    std::string json = content::JsReplace(
        R"json({
      "navigation_allowed": [
        { "from": "*", "to": $1 }
      ],
      "navigation_blocked": [
        { "from": "*", "to": "blocked.example.com" }
      ]
    })json",
        net::GetHostAndPort(embedded_test_server()->base_url()));
    SetSafetyListsForTesting(SafetyListManager::GetInstance(), json);
  }

  void TearDownOnMainThread() override {
    ActorToolsTest::TearDownOnMainThread();
    // Wait until any stopped policy task is destroyed before resetting
    // `policy_checker_`.
    if (policy_task_) {
      ASSERT_TRUE(base::test::RunUntil([&]() { return !policy_task_; }));
    }
    policy_checker_.reset();
  }

  ActorEnterprisePolicyChecker& CreatePolicyChecker(Profile* profile) {
    policy_checker_ = std::make_unique<ActorEnterprisePolicyChecker>(profile);
    return *policy_checker_;
  }

  ActorTask* CreatePolicyTask(ActorEnterprisePolicyChecker& policy_checker) {
    TaskId task_id =
        actor_keyed_service().CreateTask(TestTaskSourceInfo(), &policy_checker);
    ActorTask* task = actor_keyed_service().GetTask(task_id);
    if (task) {
      policy_task_ = task->GetWeakPtr();
    }
    return task;
  }

  void StopAndWaitForTaskDestroyed(ActorTask& task) {
    base::WeakPtr<ActorTask> weak_task = task.GetWeakPtr();
    actor_keyed_service().StopTask(task.id(),
                                   ActorTask::StoppedReason::kTaskComplete);
    actor_keyed_service().ResetForTesting();
    ASSERT_TRUE(base::test::RunUntil([&]() { return !weak_task; }));
  }

 protected:
  struct ExpectedNode {
    optimization_guide::proto::ContentAttributeType type;
    std::optional<std::string> text;
    std::vector<ExpectedNode> children;
  };

  struct ExpectedTabObservation {
    TabObservationResult result;
    std::optional<std::string> expected_url;
    std::optional<std::string> expected_title;
    std::optional<ExpectedNode> expected_root_node;
  };

  std::unique_ptr<net::test_server::HttpResponse> HandleStallRequest(
      const net::test_server::HttpRequest& request) {
    if (request.GetURL().path() != "/stall") {
      return nullptr;
    }
    return std::make_unique<net::test_server::HungResponse>();
  }

  std::unique_ptr<net::test_server::HttpResponse>
  HandleReplaceStateBlockedRequest(
      const net::test_server::HttpRequest& request) {
    if (request.GetURL().path() != "/replace_state_blocked") {
      return nullptr;
    }
    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    response->set_code(net::HTTP_OK);
    response->set_content_type("text/html");
    response->set_content(
        "<!DOCTYPE html><html><body>"
        "<script>history.replaceState({}, '', '/blocked');</script>"
        "<p>Blocked content</p></body></html>");
    return response;
  }

  void VerifyActionsResult(
      mojom::ActionResultCode expected_code,
      ActResultFuture& result_future,
      base::span<const ExpectedTabObservation> expected_tab_observations) {
    base::test::TestFuture<
        base::TimeTicks, std::vector<actor::ToolResultWithLatencyInfo>,
        actor::TaskId, bool,
        std::optional<page_content_annotations::ScreenshotOptions::
                          ScreenshotCollectionOptions>,
        std::unique_ptr<ActionsResult>,
        std::unique_ptr<actor::AggregatedJournal::PendingAsyncEntry>>
        future;

    const std::vector<actor::ToolResultWithLatencyInfo>& action_results =
        result_future.Get();
    actor::BuildActionsResultWithObservations(
        *browser()->GetProfile(), /*start_time=*/base::TimeTicks::Now(),
        action_results, actor_task(),
        /*skip_async_observation_information=*/true,
        /*screenshot_collection_options=*/std::nullopt, future.GetCallback());

    const std::unique_ptr<ActionsResult>& actions_result = future.Get<5>();
    ASSERT_TRUE(actions_result);
    EXPECT_EQ(actions_result->action_result(),
              static_cast<int32_t>(expected_code));

    ASSERT_EQ(static_cast<size_t>(actions_result->tabs_size()),
              expected_tab_observations.size());

    for (size_t i = 0; i < expected_tab_observations.size(); ++i) {
      VerifyTabObservation(actions_result->tabs(i),
                           expected_tab_observations[i]);
    }
  }

  void VerifyTabObservation(const TabObservation& observation,
                            const ExpectedTabObservation& expected) {
    EXPECT_EQ(observation.result(), expected.result);

    const bool is_ok = expected.result == TabObservation::TAB_OBSERVATION_OK;
    EXPECT_EQ(observation.has_annotated_page_content(), is_ok);

    ASSERT_EQ(is_ok, expected.expected_url.has_value());
    ASSERT_EQ(is_ok, expected.expected_title.has_value());
    ASSERT_EQ(is_ok, expected.expected_root_node.has_value());

    if (is_ok) {
      const auto& apc = observation.annotated_page_content();
      ASSERT_TRUE(apc.has_main_frame_data());
      EXPECT_EQ(apc.main_frame_data().url(), *expected.expected_url);
      EXPECT_EQ(apc.main_frame_data().title(), *expected.expected_title);
      VerifyAPCStructure(apc.root_node(), *expected.expected_root_node);
    }
  }

  void VerifyAPCStructure(const optimization_guide::proto::ContentNode& actual,
                          const ExpectedNode& expected) {
    EXPECT_EQ(actual.content_attributes().attribute_type(), expected.type);
    ASSERT_EQ(actual.content_attributes().has_text_data(),
              expected.text.has_value());
    if (expected.text) {
      EXPECT_EQ(actual.content_attributes().text_data().text_content(),
                *expected.text);
    }

    ASSERT_EQ(static_cast<size_t>(actual.children_nodes_size()),
              expected.children.size());
    for (size_t i = 0; i < expected.children.size(); ++i) {
      VerifyAPCStructure(actual.children_nodes(i), expected.children[i]);
    }
  }

  ExpectedNode GetSimplePageExpectedNode() {
    return {.type = optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT,
            .text = std::nullopt,
            .children = {
                {.type = optimization_guide::proto::CONTENT_ATTRIBUTE_PARAGRAPH,
                 .text = std::nullopt,
                 .children = {
                     {.type = optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT,
                      .text = "This is a simple test page"}}}}};
  }

  ExpectedNode GetCookiePageExpectedNode(std::string_view expected_text) {
    return {
        .type = optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT,
        .text = std::nullopt,
        .children = {{.type = optimization_guide::proto::CONTENT_ATTRIBUTE_TEXT,
                      .text = std::string(expected_text)}}};
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_{
      kGlicActorLoadAndExtractContentTool};
  std::unique_ptr<ActorEnterprisePolicyChecker> policy_checker_;
  base::WeakPtr<ActorTask> policy_task_;
};

// An observer that watches for new tabs and their navigations.
//
// This class attaches a `SingleTabNavigationWatcher` to every new tab inserted
// into the `TabStripModel`. It collects the URLs of the first successful
// navigation in each of those tabs.
class TabNavigationObserver : public TabStripModelObserver {
 public:
  explicit TabNavigationObserver(BrowserWindowInterface* browser)
      : tab_strip_model_(browser->GetTabStripModel()),
        initial_tab_count_(tab_strip_model_->count()) {
    tab_strip_model_->AddObserver(this);
  }

  ~TabNavigationObserver() override { tab_strip_model_->RemoveObserver(this); }

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    if (change.type() == TabStripModelChange::kInserted) {
      for (const auto& contents : change.GetInsert()->contents) {
        tabs_added_count_++;
        actor::ActorTabCloseSkipBeforeUnloadUserData::CreateForWebContents(
            contents.contents);
        // Create a watcher for the new tab to track its navigation.
        web_contents_observers_.push_back(
            std::make_unique<SingleTabNavigationWatcher>(contents.contents,
                                                         this));
      }
      if (wait_for_added_tabs_run_loop_ &&
          tabs_added_count_ >= expected_tabs_to_add_) {
        wait_for_added_tabs_run_loop_->Quit();
      }
    }
  }

  void OnNavigationComplete(const GURL& url) { navigated_urls_.push_back(url); }

  void WaitForAddedTabs(int count) {
    if (tabs_added_count_ >= count) {
      return;
    }
    expected_tabs_to_add_ = count;
    wait_for_added_tabs_run_loop_ = std::make_unique<base::RunLoop>();
    wait_for_added_tabs_run_loop_->Run();
  }

  // If the tool is working correctly, it should closed all the tabs it opened.
  void VerifyTabCountRestored() const {
    EXPECT_EQ(tab_strip_model_->count(), initial_tab_count_);
  }

  int tabs_added_count() const { return tabs_added_count_; }
  std::vector<GURL> navigated_urls() const { return navigated_urls_; }

 private:
  // Observes a single WebContents for its committed navigations.
  class SingleTabNavigationWatcher : public content::WebContentsObserver {
   public:
    SingleTabNavigationWatcher(content::WebContents* web_contents,
                               TabNavigationObserver* owner)
        : content::WebContentsObserver(web_contents), owner_(owner) {}

    void DidFinishNavigation(
        content::NavigationHandle* navigation_handle) override {
      // We only care about the primary main frame's committed navigations.
      // We ignore error pages to ensure we capture the intended destination.
      if (navigation_handle->IsInPrimaryMainFrame() &&
          navigation_handle->HasCommitted() &&
          !navigation_handle->IsErrorPage()) {
        owner_->OnNavigationComplete(navigation_handle->GetURL());
      }
    }

   private:
    raw_ptr<TabNavigationObserver> owner_;
  };

  const raw_ptr<TabStripModel> tab_strip_model_;
  const int initial_tab_count_;
  int tabs_added_count_ = 0;
  int expected_tabs_to_add_ = 0;
  std::unique_ptr<base::RunLoop> wait_for_added_tabs_run_loop_;
  std::vector<GURL> navigated_urls_;
  // Holds the observers for each individual tab.
  std::vector<std::unique_ptr<SingleTabNavigationWatcher>>
      web_contents_observers_;
};

// Verifies that the tool works with multiple valid URLs, returns an `OK`
// result, and correctly manages (opens and closes) browser tabs.
IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolBrowserTest, Success) {
  const GURL url1 = embedded_test_server()->GetURL("/actor/simple.html?1");
  const GURL url2 = embedded_test_server()->GetURL("/actor/simple.html?2");
  std::vector<GURL> expected_urls = {url1, url2};

  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(expected_urls);
  ASSERT_NE(request, nullptr);

  TabNavigationObserver observer(browser());

  ActResultFuture result;
  actor_task().Act(ToRequestList(request), result.GetCallback());
  ExpectOkResult(result);

  std::vector<ExpectedTabObservation> expected_tab_observations = {
      {TabObservation::TAB_OBSERVATION_OK, url1.spec(),
       /*expected_title=*/"Simple Page", GetSimplePageExpectedNode()},
      {TabObservation::TAB_OBSERVATION_OK, url2.spec(),
       /*expected_title=*/"Simple Page", GetSimplePageExpectedNode()}};

  VerifyActionsResult(mojom::ActionResultCode::kOk, result,
                      expected_tab_observations);

  // The tool should have opened two tabs.
  EXPECT_EQ(observer.tabs_added_count(), std::ssize(expected_urls));

  // The tool should have successfully navigated in the opened tabs.
  std::vector<GURL> actual_urls = IgnoreAboutBlank(observer.navigated_urls());
  EXPECT_THAT(actual_urls, testing::UnorderedElementsAreArray(expected_urls));

  // The tool should have closed the tabs it opened.
  observer.VerifyTabCountRestored();
}

IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolBrowserTest,
                       SameSiteStrictCookieNotSent) {
  const GURL url = embedded_test_server()->GetURL("/echoheader?cookie");

  ASSERT_TRUE(content::SetCookie(browser()->GetProfile(), url,
                                 "strict_cookie=1; SameSite=Strict"));
  ASSERT_TRUE(content::SetCookie(browser()->GetProfile(), url,
                                 "lax_cookie=1; SameSite=Lax"));

  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(std::vector{url});

  TabNavigationObserver observer(browser());

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);

  VerifyActionsResult(
      mojom::ActionResultCode::kOk, result,
      {{TabObservation::TAB_OBSERVATION_OK, url.spec(),
        /*expected_title=*/"", GetCookiePageExpectedNode("lax_cookie=1")}});

  EXPECT_EQ(observer.tabs_added_count(), 1);
  EXPECT_THAT(IgnoreAboutBlank(observer.navigated_urls()),
              testing::ElementsAre(url));
  observer.VerifyTabCountRestored();
}

// Verifies that the tool works with a single valid URL.
IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolBrowserTest, SingleURL) {
  const GURL url = embedded_test_server()->GetURL("/actor/simple.html");
  std::vector<GURL> expected_urls = {url};

  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(expected_urls);

  TabNavigationObserver observer(browser());

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);

  std::vector<ExpectedTabObservation> expected_tab_observations = {
      {TabObservation::TAB_OBSERVATION_OK, url.spec(),
       /*expected_title=*/"Simple Page", GetSimplePageExpectedNode()}};

  VerifyActionsResult(mojom::ActionResultCode::kOk, result,
                      expected_tab_observations);

  EXPECT_EQ(observer.tabs_added_count(), 1);
  EXPECT_THAT(IgnoreAboutBlank(observer.navigated_urls()),
              testing::ElementsAre(url));
  observer.VerifyTabCountRestored();
}

// Verifies that the tool works with a navigation to about:blank.
IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolBrowserTest, AboutBlank) {
  const GURL url(url::kAboutBlankURL);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(std::vector{url});

  TabNavigationObserver observer(browser());

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);

  VerifyActionsResult(
      mojom::ActionResultCode::kOk, result,
      {
          {
              TabObservation::TAB_OBSERVATION_OK,
              url::kAboutBlankURL,
              /*expected_title=*/"",
              ExpectedNode{
                  .type = optimization_guide::proto::CONTENT_ATTRIBUTE_ROOT,
              },
          },
      });

  EXPECT_EQ(observer.tabs_added_count(), 1);
  EXPECT_THAT(observer.navigated_urls(), testing::ElementsAre(url));
  observer.VerifyTabCountRestored();
}

// Checks if the tool can handle HTTP redirects, following them to the final
// destination.
IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolBrowserTest, Redirect) {
  const GURL destination_url =
      embedded_test_server()->GetURL("/actor/simple.html");
  const GURL redirect_url = embedded_test_server()->GetURL(
      "/server-redirect?" + destination_url.spec());
  std::vector<GURL> urls = {redirect_url};

  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(urls);

  TabNavigationObserver observer(browser());

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);

  std::vector<ExpectedTabObservation> expected_tab_observations = {
      {TabObservation::TAB_OBSERVATION_OK, destination_url.spec(),
       /*expected_title=*/"Simple Page", GetSimplePageExpectedNode()}};

  VerifyActionsResult(mojom::ActionResultCode::kOk, result,
                      expected_tab_observations);

  EXPECT_EQ(observer.tabs_added_count(), 1);
  EXPECT_THAT(IgnoreAboutBlank(observer.navigated_urls()),
              testing::ElementsAre(destination_url));
  observer.VerifyTabCountRestored();
}

// Tests behavior with a URL that leads to a navigation error (e.g., 404 Not
// Found).
IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolBrowserTest,
                       NavigationError) {
  const GURL url = embedded_test_server()->GetURL("/non-existent");
  std::vector<GURL> urls = {url};

  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(urls);

  TabNavigationObserver observer(browser());

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  // The overall tool result is ok unless new tab creation fails.
  ExpectOkResult(result);

  std::vector<ExpectedTabObservation> expected_tab_observations = {
      {TabObservation::TAB_OBSERVATION_UNKNOWN_ERROR}};

  VerifyActionsResult(mojom::ActionResultCode::kOk, result,
                      expected_tab_observations);

  EXPECT_EQ(observer.tabs_added_count(), 1);
  EXPECT_THAT(IgnoreAboutBlank(observer.navigated_urls()), testing::IsEmpty());
  observer.VerifyTabCountRestored();
}

// Confirms the tool returns `kArgumentsInvalid` when given an empty list of
// URLs.
IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolBrowserTest,
                       EmptyURLList) {
  std::vector<GURL> urls = {};

  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(urls);

  TabNavigationObserver observer(browser());

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectErrorResult(result, mojom::ActionResultCode::kArgumentsInvalid);

  EXPECT_EQ(observer.tabs_added_count(), 0);
  EXPECT_THAT(IgnoreAboutBlank(observer.navigated_urls()), testing::IsEmpty());
  observer.VerifyTabCountRestored();
}

// Provides a list with both a valid URL and one that causes a navigation error.
// It should return an error and properly close *all* opened tabs.
IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolBrowserTest,
                       MixedSuccessAndNavigationError) {
  const GURL valid_url = embedded_test_server()->GetURL("/actor/simple.html");
  const GURL invalid_url = embedded_test_server()->GetURL("/non-existent");
  std::vector<GURL> urls = {valid_url, invalid_url};

  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(urls);

  TabNavigationObserver observer(browser());

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  // The overall tool result is ok unless new tab creation fails.
  ExpectOkResult(result);

  std::vector<ExpectedTabObservation> expected_tab_observations = {
      {TabObservation::TAB_OBSERVATION_OK, valid_url.spec(),
       /*expected_title=*/"Simple Page", GetSimplePageExpectedNode()},
      {TabObservation::TAB_OBSERVATION_UNKNOWN_ERROR}};

  VerifyActionsResult(mojom::ActionResultCode::kOk, result,
                      expected_tab_observations);

  EXPECT_EQ(observer.tabs_added_count(), 2);
  EXPECT_THAT(IgnoreAboutBlank(observer.navigated_urls()),
              testing::ElementsAre(valid_url));
  observer.VerifyTabCountRestored();
}

// Simulates a tab being closed by an external actor while the tool is running.
IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolBrowserTest,
                       TabClosedPrematurely) {
  const GURL url = embedded_test_server()->GetURL("/actor/simple.html");
  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(
          std::vector<GURL>{url});

  TabNavigationObserver observer(browser());

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  observer.WaitForAddedTabs(1);

  // Close the newly added tab. The initial tab is at index 0.
  const ActorSurfaceHandle closed_tab = ActorSurfaceHandle::From(
      browser()->tab_strip_model()->GetTabAtIndex(1)->GetHandle());
  ASSERT_TRUE(actor_task().HasActorSurface(closed_tab));
  actor::ActorTabCloseSkipBeforeUnloadUserData::CreateForWebContents(
      browser()->tab_strip_model()->GetWebContentsAt(1));
  browser()->tab_strip_model()->CloseWebContentsAt(1,
                                                   TabCloseTypes::CLOSE_NONE);

  // The overall tool result is ok unless new tab creation fails.
  ExpectOkResult(result);

  std::vector<ExpectedTabObservation> expected_tab_observations = {
      {TabObservation::TAB_OBSERVATION_TAB_WENT_AWAY}};

  VerifyActionsResult(mojom::ActionResultCode::kOk, result,
                      expected_tab_observations);

  // The task doesn't keep the closed tab. Check by surface handle: the closed
  // tab no longer maps to its surface, so HasTab() would pass regardless.
  EXPECT_FALSE(actor_task().HasActorSurface(closed_tab));
}

// Tests the tool being cancelled because the task is paused while a page is
// navigating. The task continues, so the tool's tab must be removed from it as
// well as closed.
IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolBrowserTest,
                       ToolCancelledByPauseRemovesTab) {
  const GURL url = embedded_test_server()->GetURL("/actor/simple.html");
  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(
          std::vector<GURL>{url});

  TabNavigationObserver observer(browser());

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());
  observer.WaitForAddedTabs(1);
  const ActorSurfaceHandle tool_tab = ActorSurfaceHandle::From(
      browser()->tab_strip_model()->GetTabAtIndex(1)->GetHandle());
  ASSERT_TRUE(actor_task().HasActorSurface(tool_tab));

  actor_task().Pause(/*from_actor=*/false);

  ExpectErrorResult(result, mojom::ActionResultCode::kTaskPaused);
  observer.VerifyTabCountRestored();
  EXPECT_FALSE(actor_task().HasActorSurface(tool_tab));
}

IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolBrowserTest,
                       ToolDeletedImmediatelyAfterInvocation) {
  const GURL url = embedded_test_server()->GetURL("/actor/simple.html");
  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(
          std::vector<GURL>{url});

  TabNavigationObserver observer(browser());

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  // Delete the task, which deletes the tool.
  actor_keyed_service().StopTask(task_id_,
                                 ActorTask::StoppedReason::kStoppedByUser);

  observer.VerifyTabCountRestored();

  // The callback should be called with kTaskWentAway when the task is stopped.
  ExpectErrorResult(result, mojom::ActionResultCode::kTaskWentAway);
}

IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolBrowserTest,
                       ToolDeletedAfterTabAdded) {
  const GURL url = embedded_test_server()->GetURL("/actor/simple.html");
  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(
          std::vector<GURL>{url});

  TabNavigationObserver observer(browser());

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  observer.WaitForAddedTabs(1);

  // Delete the task, which deletes the tool.
  actor_keyed_service().StopTask(task_id_,
                                 ActorTask::StoppedReason::kStoppedByUser);

  // The tool's destructor should close the tab that was opened.
  EXPECT_EQ(observer.tabs_added_count(), 1);
  observer.VerifyTabCountRestored();

  // The callback should be called with kTaskWentAway when the task is stopped.
  ExpectErrorResult(result, mojom::ActionResultCode::kTaskWentAway);
}

// Simulates the entire browser window being closed while the tool is running.
// TODO(https://crbug.com/493408082): Fix the failure.
IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolBrowserTest,
                       WindowClosedPrematurely) {
  const GURL url = embedded_test_server()->GetURL("/actor/simple.html");
  std::vector<GURL> urls = {url};

  // Create a second browser window for the tool to operate in.
  BrowserWindowInterface* second_browser =
      CreateBrowser(browser()->GetProfile());
  ASSERT_TRUE(second_browser);

  // We need a way to ensure the tool uses the second browser, the tool
  // currently uses the active window.
  // TODO(b/478282022): Update this test to use a specific window ID once the
  // tool supports that.
  second_browser->GetWindow()->Show();

  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(urls);

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  // Close the active window.
  CloseBrowserSynchronously(second_browser);

  ExpectErrorResult(result, mojom::ActionResultCode::kWindowWentAway);
}

class ActorLoadAndExtractContentToolTimeoutBrowserTest
    : public ActorLoadAndExtractContentToolBrowserTest {
 public:
  ActorLoadAndExtractContentToolTimeoutBrowserTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        kGlicActorLoadAndExtractContentTool, {{"timeout", "1ms"}});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Simulates a page that takes too long to load to verify that the tool times
// out gracefully.
IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolTimeoutBrowserTest,
                       Timeout) {
  const GURL url = embedded_test_server()->GetURL("/stall");
  std::vector<GURL> urls = {url};

  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(urls);

  TabNavigationObserver observer(browser());

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  // The overall tool result is ok unless new tab creation fails.
  ExpectOkResult(result);

  VerifyActionsResult(mojom::ActionResultCode::kOk, result,
                      {{TabObservation::TAB_OBSERVATION_UNKNOWN_ERROR}});

  observer.VerifyTabCountRestored();
  EXPECT_EQ(observer.tabs_added_count(), 1);
  EXPECT_THAT(IgnoreAboutBlank(observer.navigated_urls()), testing::IsEmpty());
}

// Simulates a user cancelling a navigation before it completes.
IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolBrowserTest,
                       NavigationCancelled) {
  const GURL url = embedded_test_server()->GetURL("/stall");
  std::vector<GURL> urls = {url};

  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(urls);

  TabNavigationObserver observer(browser());

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  observer.WaitForAddedTabs(1);

  content::WebContents* web_contents =
      browser()->tab_strip_model()->GetWebContentsAt(1);

  // Use a NavigationManager to ensure we catch it before it commits.
  content::TestNavigationManager navigation_manager(web_contents, url);

  // Stop the navigation while it's stalled.
  web_contents->Stop();

  // The overall tool result is ok unless new tab creation fails.
  ExpectOkResult(result);

  observer.VerifyTabCountRestored();
  EXPECT_EQ(observer.tabs_added_count(), 1);
  EXPECT_THAT(IgnoreAboutBlank(observer.navigated_urls()), testing::IsEmpty());
}

// Tests the tool object being deleted while a page is in the middle of
// navigating.
IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolBrowserTest,
                       ToolDeletedDuringNavigation) {
  const GURL url = embedded_test_server()->GetURL("/actor/simple.html");
  std::vector<GURL> urls = {url};

  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(urls);

  TabNavigationObserver observer(browser());

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  // Wait for the tab to be created but potentially before navigation completes.
  observer.WaitForAddedTabs(1);

  // Delete the task immediately.
  actor_keyed_service().StopTask(task_id_,
                                 ActorTask::StoppedReason::kStoppedByUser);

  observer.VerifyTabCountRestored();
  ExpectErrorResult(result, mojom::ActionResultCode::kTaskWentAway);
}

IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolBrowserTest,
                       RedirectBlocked) {
  const GURL destination_url =
      embedded_test_server()->GetURL("blocked.example.com", "/title1.html");
  const GURL redirect_url = embedded_test_server()->GetURL(
      base::StrCat({"/server-redirect?", destination_url.spec()}));

  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(
          std::vector{redirect_url});

  TabNavigationObserver observer(browser());

  ActResultFuture result;
  actor_task().Act(ToRequestList(std::move(request)), result.GetCallback());

  ExpectErrorResult(result,
                    mojom::ActionResultCode::kActionsBlockedForSiteRisk);

  observer.VerifyTabCountRestored();
  EXPECT_EQ(observer.tabs_added_count(), 1);
}

IN_PROC_BROWSER_TEST_F(ActorLoadAndExtractContentToolBrowserTest,
                       WithholdsEnterpriseBlockedPageViaPolicyChecker) {
  const GURL url = embedded_test_server()->GetURL("/replace_state_blocked");
  ActorEnterprisePolicyChecker& policy_checker =
      CreatePolicyChecker(browser()->GetProfile());
  base::test::TestFuture<void> on_url_lists_updated;
  base::CallbackListSubscription list_update_subscription =
      policy_checker.AddUrlListsUpdateObserver(
          on_url_lists_updated.GetRepeatingCallback());

  base::ListValue blocklist;
  blocklist.Append(base::StrCat(
      {net::GetHostAndPort(embedded_test_server()->base_url()), "/blocked"}));
  browser()->GetProfile()->GetPrefs()->SetList(
      glic::prefs::kGlicActuationOnWebBlockedForURLs, std::move(blocklist));
  ASSERT_TRUE(on_url_lists_updated.Wait());

  ActorTask* policy_task = CreatePolicyTask(policy_checker);
  ASSERT_TRUE(policy_task);

  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(
          std::vector<GURL>{url});

  ActResultFuture result;
  policy_task->Act(ToRequestList(std::move(request)), result.GetCallback());
  ExpectOkResult(result);

  base::test::TestFuture<
      base::TimeTicks, std::vector<actor::ToolResultWithLatencyInfo>,
      actor::TaskId, bool,
      std::optional<page_content_annotations::ScreenshotOptions::
                        ScreenshotCollectionOptions>,
      std::unique_ptr<ActionsResult>,
      std::unique_ptr<actor::AggregatedJournal::PendingAsyncEntry>>
      obs_future;
  const std::vector<actor::ToolResultWithLatencyInfo>& action_results =
      result.Get();
  actor::BuildActionsResultWithObservations(
      *browser()->GetProfile(), /*start_time=*/base::TimeTicks::Now(),
      action_results, *policy_task,
      /*skip_async_observation_information=*/true,
      /*screenshot_collection_options=*/std::nullopt, obs_future.GetCallback());

  const std::unique_ptr<ActionsResult>& actions_result = obs_future.Get<5>();
  ASSERT_TRUE(actions_result);
  ASSERT_EQ(actions_result->tabs_size(), 1);
  EXPECT_EQ(actions_result->tabs(0).result(),
            TabObservation::TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE);
  EXPECT_FALSE(actions_result->tabs(0).has_annotated_page_content());

  StopAndWaitForTaskDestroyed(*policy_task);
}

// Intercepts `AIPageContentAgent` requests on a `RenderFrameHost` and holds
// them until `Respond()` is called, while specifically distinguishing the
// request initiated by `LoadAndExtractContentTool` from concurrent background
// extractions (e.g., `PageContentExtractionService`).
class DelayedAIPageContentInterceptor
    : public blink::mojom::AIPageContentAgentInterceptorForTesting {
 public:
  explicit DelayedAIPageContentInterceptor(
      content::RenderFrameHost* render_frame_host)
      : render_frame_host_(render_frame_host) {
    service_manager::InterfaceProvider::TestApi(
        render_frame_host_->GetRemoteInterfaces())
        .SetBinderForName(
            blink::mojom::AIPageContentAgent::Name_,
            base::BindRepeating(&DelayedAIPageContentInterceptor::Bind,
                                base::Unretained(this)));
  }

  ~DelayedAIPageContentInterceptor() override {
    receivers_.Clear();
    if (render_frame_host_ && render_frame_host_->IsRenderFrameLive()) {
      service_manager::InterfaceProvider::TestApi test_api(
          render_frame_host_->GetRemoteInterfaces());
      if (test_api.HasBinderForName(blink::mojom::AIPageContentAgent::Name_)) {
        test_api.ClearBinderForName(blink::mojom::AIPageContentAgent::Name_);
      }
    }
  }

  void OnRenderFrameDeleted() { render_frame_host_ = nullptr; }

  void ExpectToolBind() { awaiting_tool_bind_ = true; }

  void WaitForToolRequest() {
    if (tool_request_received_) {
      return;
    }
    tool_request_loop_.emplace();
    tool_request_loop_->Run();
    tool_request_loop_.reset();
  }

  void Respond() {
    ASSERT_TRUE(render_frame_host_);
    ASSERT_FALSE(responded_);
    responded_ = true;
    service_manager::InterfaceProvider::TestApi test_api(
        render_frame_host_->GetRemoteInterfaces());
    ASSERT_TRUE(
        test_api.HasBinderForName(blink::mojom::AIPageContentAgent::Name_));
    test_api.ClearBinderForName(blink::mojom::AIPageContentAgent::Name_);

    render_frame_host_->GetRemoteInterfaces()->GetInterface(
        agent_.BindNewPipeAndPassReceiver());
    for (auto& request : std::exchange(saved_requests_, {})) {
      agent_->GetAIPageContent(std::move(request.first),
                               std::move(request.second));
    }
  }

  // blink::mojom::AIPageContentAgentInterceptorForTesting:
  void GetAIPageContent(blink::mojom::AIPageContentOptionsPtr options,
                        GetAIPageContentCallback callback) override {
    if (responded_) {
      if (agent_.is_bound() && agent_.is_connected()) {
        agent_->GetAIPageContent(std::move(options), std::move(callback));
      } else {
        std::move(callback).Run(nullptr);
      }
      return;
    }
    saved_requests_.emplace_back(std::move(options), std::move(callback));
    if (tool_receiver_id_.has_value() &&
        receivers_.current_receiver() == *tool_receiver_id_) {
      tool_request_received_ = true;
      if (tool_request_loop_) {
        tool_request_loop_->Quit();
      }
    }
  }

  blink::mojom::AIPageContentAgent* GetForwardingInterface() override {
    NOTREACHED();
  }

 private:
  void Bind(mojo::ScopedMessagePipeHandle handle) {
    mojo::ReceiverId id = receivers_.Add(
        this, mojo::PendingReceiver<blink::mojom::AIPageContentAgent>(
                  std::move(handle)));
    if (awaiting_tool_bind_) {
      awaiting_tool_bind_ = false;
      tool_receiver_id_ = id;
    }
  }

  raw_ptr<content::RenderFrameHost> render_frame_host_;
  mojo::Remote<blink::mojom::AIPageContentAgent> agent_;
  bool awaiting_tool_bind_ = false;
  std::optional<mojo::ReceiverId> tool_receiver_id_;
  bool tool_request_received_ = false;
  bool responded_ = false;
  std::optional<base::RunLoop> tool_request_loop_;
  std::vector<std::pair<blink::mojom::AIPageContentOptionsPtr,
                        GetAIPageContentCallback>>
      saved_requests_;
  mojo::ReceiverSet<blink::mojom::AIPageContentAgent> receivers_;
};

class AIPageContentInterceptObserver : public TabStripModelObserver,
                                       public content::WebContentsObserver,
                                       public AggregatedJournal::Observer {
 public:
  AIPageContentInterceptObserver(BrowserWindowInterface* browser,
                                 AggregatedJournal& journal,
                                 const GURL& target_url)
      : tab_strip_model_(*browser->GetTabStripModel()),
        target_url_(target_url) {
    tab_strip_model_->AddObserver(this);
    journal_observation_.Observe(&journal);
  }
  ~AIPageContentInterceptObserver() override {
    tab_strip_model_->RemoveObserver(this);
  }

  void WillAddJournalEntry(const AggregatedJournal::Entry& entry) override {
    if (entry.data->event ==
            "LoadAndExtractContentTool::ExtractingPageContent" &&
        interceptor_) {
      interceptor_->ExpectToolBind();
    }
  }

  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override {
    if (change.type() == TabStripModelChange::kInserted &&
        !change.GetInsert()->contents.empty()) {
      Observe(change.GetInsert()->contents[0].contents);
    }
  }

  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (!navigation_handle->HasCommitted() ||
        !navigation_handle->IsInPrimaryMainFrame()) {
      return;
    }
    if (!interceptor_ && navigation_handle->GetURL() == target_url_) {
      intercepted_rfh_ = web_contents()->GetPrimaryMainFrame();
      interceptor_ =
          std::make_unique<DelayedAIPageContentInterceptor>(intercepted_rfh_);
      ready_loop_.Quit();
      return;
    }
    if (interceptor_ && navigation_handle->IsSameDocument()) {
      same_document_navigations_++;
      if (same_document_wait_loop_ &&
          same_document_navigations_ >= expected_same_document_navigations_) {
        same_document_wait_loop_->Quit();
      }
    }
  }

  void RenderFrameDeleted(
      content::RenderFrameHost* render_frame_host) override {
    if (render_frame_host == intercepted_rfh_) {
      if (interceptor_) {
        interceptor_->OnRenderFrameDeleted();
        interceptor_.reset();
      }
      intercepted_rfh_ = nullptr;
    }
  }

  DelayedAIPageContentInterceptor* WaitForInterceptor() {
    ready_loop_.Run();
    return interceptor_.get();
  }

  void WaitForSameDocumentNavigations(size_t count) {
    if (same_document_navigations_ >= count) {
      return;
    }
    expected_same_document_navigations_ = count;
    same_document_wait_loop_.emplace();
    same_document_wait_loop_->Run();
    same_document_wait_loop_.reset();
  }

 private:
  const raw_ref<TabStripModel> tab_strip_model_;
  const GURL target_url_;
  base::ScopedObservation<AggregatedJournal, AggregatedJournal::Observer>
      journal_observation_{this};
  base::RunLoop ready_loop_;
  size_t same_document_navigations_ = 0;
  size_t expected_same_document_navigations_ = 0;
  std::optional<base::RunLoop> same_document_wait_loop_;
  raw_ptr<content::RenderFrameHost> intercepted_rfh_ = nullptr;
  std::unique_ptr<DelayedAIPageContentInterceptor> interceptor_;
};

void RunPostFetchSameDocumentTest(
    ActorLoadAndExtractContentToolBrowserTest& test,
    BrowserWindowInterface* browser,
    Profile* profile,
    ActorKeyedService& actor_keyed_service,
    ActorEnterprisePolicyChecker& policy_checker,
    const net::EmbeddedTestServer& test_server,
    bool set_url_blocklist,
    bool use_replace_state,
    base::span<const std::string_view> paths,
    TabObservation::TabObservationResult expected_result) {
  const GURL url = test_server.GetURL("/actor/simple.html");
  if (set_url_blocklist) {
    base::test::TestFuture<void> on_url_lists_updated;
    base::CallbackListSubscription list_update_subscription =
        policy_checker.AddUrlListsUpdateObserver(
            on_url_lists_updated.GetRepeatingCallback());

    base::ListValue blocklist;
    blocklist.Append(base::StrCat(
        {net::GetHostAndPort(test_server.base_url()), "/blocked"}));
    profile->GetPrefs()->SetList(glic::prefs::kGlicActuationOnWebBlockedForURLs,
                                 std::move(blocklist));
    ASSERT_TRUE(on_url_lists_updated.Wait());
  }

  ActorTask* policy_task = test.CreatePolicyTask(policy_checker);
  ASSERT_TRUE(policy_task);

  AIPageContentInterceptObserver intercept_observer(
      browser, actor_keyed_service.GetJournal(), url);
  std::unique_ptr<ToolRequest> request =
      std::make_unique<LoadAndExtractContentToolRequest>(
          std::vector<GURL>{url});

  ActResultFuture result;
  policy_task->Act(ToRequestList(std::move(request)), result.GetCallback());

  auto* interceptor = intercept_observer.WaitForInterceptor();
  ASSERT_TRUE(interceptor);
  interceptor->WaitForToolRequest();
  EXPECT_FALSE(result.IsReady());

  const char* script = use_replace_state ? "history.replaceState({}, '', $1);"
                                         : "history.pushState({}, '', $1);";
  for (std::string_view path : paths) {
    ASSERT_TRUE(content::ExecJs(intercept_observer.web_contents(),
                                content::JsReplace(script, path)));
  }
  intercept_observer.WaitForSameDocumentNavigations(paths.size());
  ASSERT_NO_FATAL_FAILURE(interceptor->Respond());

  ExpectOkResult(result);

  base::test::TestFuture<
      base::TimeTicks, std::vector<actor::ToolResultWithLatencyInfo>,
      actor::TaskId, bool,
      std::optional<page_content_annotations::ScreenshotOptions::
                        ScreenshotCollectionOptions>,
      std::unique_ptr<ActionsResult>,
      std::unique_ptr<actor::AggregatedJournal::PendingAsyncEntry>>
      obs_future;
  const std::vector<actor::ToolResultWithLatencyInfo>& action_results =
      result.Get();
  actor::BuildActionsResultWithObservations(
      *profile, /*start_time=*/base::TimeTicks::Now(), action_results,
      *policy_task,
      /*skip_async_observation_information=*/true,
      /*screenshot_collection_options=*/std::nullopt, obs_future.GetCallback());

  const std::unique_ptr<ActionsResult>& actions_result = obs_future.Get<5>();
  ASSERT_TRUE(actions_result);
  ASSERT_EQ(actions_result->tabs_size(), 1);
  EXPECT_EQ(actions_result->tabs(0).result(), expected_result);
  EXPECT_EQ(actions_result->tabs(0).has_annotated_page_content(),
            expected_result == TabObservation::TAB_OBSERVATION_OK);
  if (expected_result ==
      TabObservation::TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE) {
    EXPECT_FALSE(actions_result->tabs(0).has_screenshot_result());
    EXPECT_FALSE(actions_result->tabs(0).has_annotated_page_content_result());
  }

  test.StopAndWaitForTaskDestroyed(*policy_task);
}

IN_PROC_BROWSER_TEST_F(
    ActorLoadAndExtractContentToolBrowserTest,
    WithholdsEnterpriseBlockedPageCapturedPostFetchViaPushState) {
  static constexpr std::string_view kPaths[] = {"/blocked"};
  RunPostFetchSameDocumentTest(
      *this, browser(), browser()->GetProfile(), actor_keyed_service(),
      CreatePolicyChecker(browser()->GetProfile()), *embedded_test_server(),
      /*set_url_blocklist=*/true,
      /*use_replace_state=*/false, kPaths,
      TabObservation::TAB_OBSERVATION_PAGE_CONTEXT_NOT_ELIGIBLE);
}

IN_PROC_BROWSER_TEST_F(
    ActorLoadAndExtractContentToolBrowserTest,
    WithholdsEnterpriseBlockedPageCapturedPostFetchOnABARoundTrip) {
  static constexpr std::string_view kPaths[] = {"/blocked",
                                                "/actor/simple.html"};
  RunPostFetchSameDocumentTest(
      *this, browser(), browser()->GetProfile(), actor_keyed_service(),
      CreatePolicyChecker(browser()->GetProfile()), *embedded_test_server(),
      /*set_url_blocklist=*/true,
      /*use_replace_state=*/false, kPaths,
      TabObservation::TAB_OBSERVATION_FETCH_ERROR);
}

IN_PROC_BROWSER_TEST_F(
    ActorLoadAndExtractContentToolBrowserTest,
    AllowsSameDocumentReplaceStateWithoutEnterpriseUrlPolicy) {
  static constexpr std::string_view kPaths[] = {"/actor/simple.html?q=1"};
  RunPostFetchSameDocumentTest(
      *this, browser(), browser()->GetProfile(), actor_keyed_service(),
      CreatePolicyChecker(browser()->GetProfile()), *embedded_test_server(),
      /*set_url_blocklist=*/false,
      /*use_replace_state=*/true, kPaths, TabObservation::TAB_OBSERVATION_OK);
}

}  // namespace

}  // namespace actor
