// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/tools/site_based_search_tool_request.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/check.h"
#include "base/time/time.h"
#include "chrome/browser/actor/execution_engine_dispatcher.h"
#include "chrome/browser/actor/tools/tab_disposition.h"
#include "chrome/browser/actor/tools/template_url_search_tool_request.h"
#include "chrome/browser/actor/tools/tool_request.h"
#include "chrome/browser/actor/tools/tool_result.h"
#include "chrome/browser/actor/tools/tools_test_util.h"
#include "chrome/common/actor/action_result.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace actor {
namespace {

class SiteBasedSearchToolRequestTest : public testing::Test {
 public:
  SiteBasedSearchToolRequestTest() = default;
  ~SiteBasedSearchToolRequestTest() override = default;

 protected:
  // Creates the dispatcher for a `site_based_search` of `site_url` for `query`
  // and returns it after its first `GetNext()` call, which must return the
  // `TemplateUrlSearchToolRequest` that searches the site.
  std::unique_ptr<ExecutionEngineDispatcher> StartSearch(
      const GURL& site_url,
      const std::string& query,
      TabDisposition tab_disposition = TabDisposition::kDefault) {
    SiteBasedSearchToolRequest request(surface_handle_, site_url, query,
                                       tab_disposition);
    std::unique_ptr<ExecutionEngineDispatcher> dispatcher =
        request.CreateDispatcher();
    CHECK(dispatcher);
    ExecutionEngineDispatcher::NextAction next = dispatcher->GetNext(delegate_);
    CHECK(std::holds_alternative<std::unique_ptr<ToolRequest>>(next));
    CHECK_EQ(std::get<std::unique_ptr<ToolRequest>>(next)->Name(),
             TemplateUrlSearchToolRequest::kName);
    return dispatcher;
  }

  // Completes the dispatcher's in-flight sub-request named `tool_name` with
  // `result`.
  static void CompleteSubRequest(ExecutionEngineDispatcher& dispatcher,
                                 std::string_view tool_name,
                                 mojom::ActionResultPtr result) {
    const base::TimeTicks now = base::TimeTicks::Now();
    CompleteSubRequest(dispatcher, tool_name, std::move(result), now, now);
  }

  static void CompleteSubRequest(ExecutionEngineDispatcher& dispatcher,
                                 std::string_view tool_name,
                                 mojom::ActionResultPtr result,
                                 base::TimeTicks start_time,
                                 base::TimeTicks end_time) {
    dispatcher.OnToolCompleted(ToolResultWithLatencyInfo(
        start_time, end_time, std::move(result), tool_name));
  }

  static mojom::ActionResultPtr MakeErrorResult(mojom::ActionResultCode code) {
    return MakeResult(code, /*requires_page_stabilization=*/false, "error");
  }

  const ActorSurfaceHandle surface_handle_ =
      ActorSurfaceHandle::CreateForTesting();
  testing::NiceMock<MockToolDelegate> delegate_;
};

// First searches the site with its search TemplateURL.
TEST_F(SiteBasedSearchToolRequestTest, FirstRunsTemplateUrlSearch) {
  SiteBasedSearchToolRequest request(
      surface_handle_, GURL("https://www.example.com/"), "  kittens ");
  std::unique_ptr<ExecutionEngineDispatcher> dispatcher =
      request.CreateDispatcher();
  ASSERT_TRUE(dispatcher);

  ExecutionEngineDispatcher::NextAction next = dispatcher->GetNext(delegate_);
  ASSERT_TRUE(std::holds_alternative<std::unique_ptr<ToolRequest>>(next));
  const ToolRequest& sub_request =
      *std::get<std::unique_ptr<ToolRequest>>(next);
  ASSERT_EQ(sub_request.Name(), TemplateUrlSearchToolRequest::kName);
  const auto& template_url_search =
      static_cast<const TemplateUrlSearchToolRequest&>(sub_request);
  EXPECT_EQ(template_url_search.site_url(), GURL("https://www.example.com/"));
  EXPECT_EQ(template_url_search.query(), "kittens");
  EXPECT_EQ(template_url_search.GetActorSurfaceHandle(), surface_handle_);
}

// The site search's result is reported as the result of the
// `site_based_search` tool.
TEST_F(SiteBasedSearchToolRequestTest, ReportsSiteSearchResultAsOwn) {
  std::unique_ptr<ExecutionEngineDispatcher> dispatcher =
      StartSearch(GURL("https://example.com/"), "kittens");
  CompleteSubRequest(*dispatcher, TemplateUrlSearchToolRequest::kName,
                     MakeOkResult());

  ExecutionEngineDispatcher::NextAction next = dispatcher->GetNext(delegate_);
  ASSERT_TRUE(std::holds_alternative<ToolResultWithLatencyInfo>(next));
  const ToolResultWithLatencyInfo& result =
      std::get<ToolResultWithLatencyInfo>(next);
  EXPECT_TRUE(result.tool_result.Ok());
  EXPECT_EQ(result.tool_name, SiteBasedSearchToolRequest::kName);
}

// When the site has no usable search TemplateURL, runs a default search
// restricted to the site's registrable domain.
TEST_F(SiteBasedSearchToolRequestTest, FallsBackToSiteScopedDefaultSearch) {
  std::unique_ptr<ExecutionEngineDispatcher> dispatcher =
      StartSearch(GURL("https://www.example.com/"), "  kittens ");
  CompleteSubRequest(
      *dispatcher, TemplateUrlSearchToolRequest::kName,
      MakeErrorResult(mojom::ActionResultCode::kSiteBasedSearchNotAvailable));

  ExecutionEngineDispatcher::NextAction next = dispatcher->GetNext(delegate_);
  ASSERT_TRUE(std::holds_alternative<std::unique_ptr<ToolRequest>>(next));
  const ToolRequest& sub_request =
      *std::get<std::unique_ptr<ToolRequest>>(next);
  ASSERT_EQ(sub_request.Name(), TemplateUrlSearchToolRequest::kName);
  const auto& fallback_search =
      static_cast<const TemplateUrlSearchToolRequest&>(sub_request);
  EXPECT_EQ(fallback_search.site_url(), std::nullopt);
  EXPECT_EQ(fallback_search.query(), "kittens site:example.com");
  EXPECT_EQ(fallback_search.GetActorSurfaceHandle(), surface_handle_);
}

// The fallback search's result, merged across sub-requests, is reported as the
// result of the `site_based_search` tool.
TEST_F(SiteBasedSearchToolRequestTest, ReportsFallbackResultAsOwn) {
  const base::TimeTicks t0 = base::TimeTicks::Now();
  const base::TimeTicks t1 = t0 + base::Milliseconds(10);
  const base::TimeTicks t2 = t1 + base::Milliseconds(20);

  std::unique_ptr<ExecutionEngineDispatcher> dispatcher =
      StartSearch(GURL("https://example.com/"), "kittens");
  CompleteSubRequest(
      *dispatcher, TemplateUrlSearchToolRequest::kName,
      MakeErrorResult(mojom::ActionResultCode::kSiteBasedSearchNotAvailable),
      t0, t1);
  ASSERT_TRUE(std::holds_alternative<std::unique_ptr<ToolRequest>>(
      dispatcher->GetNext(delegate_)));
  CompleteSubRequest(*dispatcher, TemplateUrlSearchToolRequest::kName,
                     MakeOkResult(), t1, t2);

  ExecutionEngineDispatcher::NextAction next = dispatcher->GetNext(delegate_);
  ASSERT_TRUE(std::holds_alternative<ToolResultWithLatencyInfo>(next));
  const ToolResultWithLatencyInfo& result =
      std::get<ToolResultWithLatencyInfo>(next);
  EXPECT_TRUE(result.tool_result.Ok());
  EXPECT_EQ(result.tool_name, SiteBasedSearchToolRequest::kName);
  EXPECT_EQ(result.start_time, t0);
  EXPECT_EQ(result.end_time, t2);
}

// Other site search failures (e.g. invalid arguments, or search engines that
// haven't loaded yet) are reported without falling back.
TEST_F(SiteBasedSearchToolRequestTest, DoesNotFallBackOnOtherFailures) {
  std::unique_ptr<ExecutionEngineDispatcher> dispatcher =
      StartSearch(GURL("https://example.com/"), "kittens");
  CompleteSubRequest(
      *dispatcher, TemplateUrlSearchToolRequest::kName,
      MakeErrorResult(mojom::ActionResultCode::kSearchServiceUnavailable));

  ExecutionEngineDispatcher::NextAction next = dispatcher->GetNext(delegate_);
  ASSERT_TRUE(std::holds_alternative<ToolResultWithLatencyInfo>(next));
  const ToolResultWithLatencyInfo& result =
      std::get<ToolResultWithLatencyInfo>(next);
  EXPECT_EQ(result.tool_result.deprecated_action_result()->code,
            mojom::ActionResultCode::kSearchServiceUnavailable);
  EXPECT_EQ(result.tool_name, SiteBasedSearchToolRequest::kName);
}

TEST_F(SiteBasedSearchToolRequestTest,
       ForwardsDefaultDispositionToSiteAndFallback) {
  SiteBasedSearchToolRequest request(
      surface_handle_, GURL("https://www.example.com/"), "kittens");
  std::unique_ptr<ExecutionEngineDispatcher> dispatcher =
      request.CreateDispatcher();
  ASSERT_TRUE(dispatcher);

  ExecutionEngineDispatcher::NextAction first = dispatcher->GetNext(delegate_);
  ASSERT_TRUE(std::holds_alternative<std::unique_ptr<ToolRequest>>(first));
  const auto& site_search = static_cast<const TemplateUrlSearchToolRequest&>(
      *std::get<std::unique_ptr<ToolRequest>>(first));
  EXPECT_EQ(site_search.site_url(), GURL("https://www.example.com/"));
  EXPECT_EQ(site_search.tab_disposition(), TabDisposition::kDefault);

  CompleteSubRequest(
      *dispatcher, TemplateUrlSearchToolRequest::kName,
      MakeErrorResult(mojom::ActionResultCode::kSiteBasedSearchNotAvailable));

  ExecutionEngineDispatcher::NextAction second = dispatcher->GetNext(delegate_);
  ASSERT_TRUE(std::holds_alternative<std::unique_ptr<ToolRequest>>(second));
  const auto& fallback_search =
      static_cast<const TemplateUrlSearchToolRequest&>(
          *std::get<std::unique_ptr<ToolRequest>>(second));
  EXPECT_EQ(fallback_search.site_url(), std::nullopt);
  EXPECT_EQ(fallback_search.query(), "kittens site:example.com");
  EXPECT_EQ(fallback_search.tab_disposition(), TabDisposition::kDefault);
}

TEST_F(SiteBasedSearchToolRequestTest,
       ForwardsExplicitDispositionsToSiteAndFallback) {
  for (TabDisposition disposition :
       {TabDisposition::kExistingTab, TabDisposition::kNewForegroundTab}) {
    SiteBasedSearchToolRequest request(surface_handle_,
                                       GURL("https://www.example.com/"),
                                       "kittens", disposition);
    std::unique_ptr<ExecutionEngineDispatcher> dispatcher =
        request.CreateDispatcher();
    ASSERT_TRUE(dispatcher);

    ExecutionEngineDispatcher::NextAction first =
        dispatcher->GetNext(delegate_);
    ASSERT_TRUE(std::holds_alternative<std::unique_ptr<ToolRequest>>(first));
    const auto& site_search = static_cast<const TemplateUrlSearchToolRequest&>(
        *std::get<std::unique_ptr<ToolRequest>>(first));
    EXPECT_EQ(site_search.tab_disposition(), disposition);

    CompleteSubRequest(
        *dispatcher, TemplateUrlSearchToolRequest::kName,
        MakeErrorResult(mojom::ActionResultCode::kSiteBasedSearchNotAvailable));

    ExecutionEngineDispatcher::NextAction second =
        dispatcher->GetNext(delegate_);
    ASSERT_TRUE(std::holds_alternative<std::unique_ptr<ToolRequest>>(second));
    const auto& fallback_search =
        static_cast<const TemplateUrlSearchToolRequest&>(
            *std::get<std::unique_ptr<ToolRequest>>(second));
    EXPECT_EQ(fallback_search.site_url(), std::nullopt);
    EXPECT_EQ(fallback_search.tab_disposition(), disposition);
  }
}

TEST_F(SiteBasedSearchToolRequestTest, DoesNotFallbackOnTabWentAway) {
  std::unique_ptr<ExecutionEngineDispatcher> dispatcher =
      StartSearch(GURL("https://www.example.com/"), "kittens");
  CompleteSubRequest(*dispatcher, TemplateUrlSearchToolRequest::kName,
                     MakeErrorResult(mojom::ActionResultCode::kTabWentAway));

  ExecutionEngineDispatcher::NextAction next = dispatcher->GetNext(delegate_);
  ASSERT_TRUE(std::holds_alternative<ToolResultWithLatencyInfo>(next));
  const ToolResultWithLatencyInfo& result =
      std::get<ToolResultWithLatencyInfo>(next);
  EXPECT_EQ(result.tool_result.deprecated_action_result()->code,
            mojom::ActionResultCode::kTabWentAway);
  EXPECT_EQ(result.tool_name, SiteBasedSearchToolRequest::kName);
}

}  // namespace
}  // namespace actor
