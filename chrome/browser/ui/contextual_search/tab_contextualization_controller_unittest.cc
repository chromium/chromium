// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/contextual_search/tab_contextualization_controller.h"

#include <memory>
#include <utility>

#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "base/unguessable_token.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/lens/contextual_input.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace lens {
namespace {

class TestTabContextualizationController
    : public TabContextualizationController {
 public:
  explicit TestTabContextualizationController(tabs::TabInterface* tab)
      : TabContextualizationController(tab) {}
  ~TestTabContextualizationController() override = default;

  int fetch_calls() const { return fetch_calls_; }

 protected:
  void FetchPageContextInternal(GetPageContextCallback callback) override {
    ++fetch_calls_;
    auto data = std::make_unique<lens::ContextualInputData>();
    data->page_url = web_contents()->GetLastCommittedURL();
    std::move(callback).Run(std::move(data));
  }

 private:
  int fetch_calls_ = 0;
};

class TabContextualizationControllerTest
    : public ChromeRenderViewHostTestHarness {
 public:
  TabContextualizationControllerTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
};

TEST_F(TabContextualizationControllerTest,
       DesktopFlushTimerFlushesCommittedLoadingPageAfterFiveSeconds) {
  const GURL url("https://example.com/slow-subresource");
  auto navigation =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  navigation->SetAutoAdvance(false);
  navigation->SetKeepLoading(true);
  navigation->Start();
  navigation->Commit();
  ASSERT_TRUE(web_contents()->IsLoading());
  ASSERT_FALSE(web_contents()->IsDocumentOnLoadCompletedInPrimaryMainFrame());

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents()));
  TestTabContextualizationController controller(&mock_tab);

  std::unique_ptr<lens::ContextualInputData> result;
  controller.GetPageContext(base::BindLambdaForTesting(
      [&](std::unique_ptr<lens::ContextualInputData> data) {
        result = std::move(data);
      }));

  task_environment()->FastForwardBy(base::Seconds(4));
  EXPECT_EQ(controller.fetch_calls(), 0);
  EXPECT_FALSE(result);

  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_EQ(controller.fetch_calls(), 1);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->page_url, url);
}

TEST_F(TabContextualizationControllerTest,
       DesktopFlushTimerDoesNotFlushUncommittedReloadBeforeCommit) {
  const GURL url("https://example.com/reloading");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(url);

  // Start a new navigation/reload that has not committed yet.
  auto navigation =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  navigation->SetAutoAdvance(false);
  navigation->SetKeepLoading(true);
  navigation->Start();
  ASSERT_TRUE(web_contents()->HasUncommittedNavigationInPrimaryMainFrame());

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents()));
  TestTabContextualizationController controller(&mock_tab);

  std::unique_ptr<lens::ContextualInputData> result;
  controller.GetPageContext(base::BindLambdaForTesting(
      [&](std::unique_ptr<lens::ContextualInputData> data) {
        result = std::move(data);
      }));

  // Should not flush while the navigation is still uncommitted.
  task_environment()->FastForwardBy(base::Seconds(10));
  EXPECT_EQ(controller.fetch_calls(), 0);
  EXPECT_FALSE(result);

  // Once the navigation commits (while still loading subresources), the 5s
  // flush timer arms in `DidFinishNavigation()` and extracts after 5s.
  navigation->Commit();
  ASSERT_FALSE(web_contents()->HasUncommittedNavigationInPrimaryMainFrame());
  ASSERT_TRUE(web_contents()->IsLoading());
  ASSERT_FALSE(web_contents()->IsDocumentOnLoadCompletedInPrimaryMainFrame());

  task_environment()->FastForwardBy(base::Seconds(4));
  EXPECT_EQ(controller.fetch_calls(), 0);
  EXPECT_FALSE(result);

  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_EQ(controller.fetch_calls(), 1);
  ASSERT_TRUE(result);
  EXPECT_EQ(result->page_url, url);
}

TEST_F(TabContextualizationControllerTest,
       CancelPageContextRequestStopsDesktopFlushTimerWhenEmpty) {
  const GURL url("https://example.com/cancel-timer");
  auto navigation =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents());
  navigation->SetAutoAdvance(false);
  navigation->SetKeepLoading(true);
  navigation->Start();
  navigation->Commit();
  ASSERT_TRUE(web_contents()->IsLoading());

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents())
      .WillByDefault(testing::Return(web_contents()));
  TestTabContextualizationController controller(&mock_tab);

  const base::UnguessableToken first_id = base::UnguessableToken::Create();
  bool first_called = false;
  controller.GetPageContext(
      base::BindLambdaForTesting(
          [&](std::unique_ptr<lens::ContextualInputData>) {
            first_called = true;
          }),
      first_id);

  // Advance 4s, then cancel the only deferred request so the 5s timer stops.
  task_environment()->FastForwardBy(base::Seconds(4));
  EXPECT_TRUE(controller.CancelPageContextRequest(first_id));
  EXPECT_FALSE(first_called);

  // A new deferred request should get a fresh 5s window rather than firing 1s
  // later on the old timer.
  const base::UnguessableToken second_id = base::UnguessableToken::Create();
  bool second_called = false;
  controller.GetPageContext(
      base::BindLambdaForTesting(
          [&](std::unique_ptr<lens::ContextualInputData>) {
            second_called = true;
          }),
      second_id);

  task_environment()->FastForwardBy(base::Seconds(2));
  EXPECT_EQ(controller.fetch_calls(), 0);
  EXPECT_FALSE(second_called);

  task_environment()->FastForwardBy(base::Seconds(3));
  EXPECT_EQ(controller.fetch_calls(), 1);
  EXPECT_TRUE(second_called);
  EXPECT_FALSE(first_called);
}

}  // namespace
}  // namespace lens
