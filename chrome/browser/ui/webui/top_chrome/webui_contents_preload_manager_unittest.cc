// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/top_chrome/webui_contents_preload_manager.h"

#include <memory>
#include <optional>
#include <string_view>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory_coordinator/test_memory_consumer_registry.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/top_chrome/preload_candidate_selector.h"
#include "chrome/browser/ui/webui/top_chrome/preload_context.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_web_ui_controller.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_config.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_profile.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_user_profile.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_preload_manager_test_api.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_preload_state.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/visibility.h"
#include "content/public/common/url_constants.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/scoped_web_ui_controller_factory_registration.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_MAC)
#include "chrome/browser/renderer_host/chrome_render_widget_host_view_mac_delegate_options.h"
#include "content/public/browser/web_ui_controller.h"
#include "content/public/browser/webui_config.h"
#endif  // BUILDFLAG(IS_MAC)

using testing::_;
using testing::Return;
using RequestResult = WebUIContentsPreloadManager::RequestResult;

namespace {

template <typename T>
T ExpectHasValue(std::optional<T> optional) {
  EXPECT_TRUE(optional.has_value());
  return *optional;
}

class MockPreloadCandidateSelector : public webui::PreloadCandidateSelector {
 public:
  MOCK_METHOD(void, Init, (const std::vector<GURL>&), (override));
  MOCK_METHOD(std::optional<GURL>,
              GetURLToPreload,
              (webui::PreloadContext),
              (const, override));
};

constexpr char kSharedWebUIURL[] = "chrome://webui-toolbar.top-chrome/";

class SharedTestUI : public TopChromeWebUIController {
 public:
  explicit SharedTestUI(content::WebUI* web_ui)
      : TopChromeWebUIController(web_ui) {}
  static constexpr std::string_view GetWebUIName() { return "SharedTest"; }
};

// A preloadable WebUI that replaces the WebUI toolbar, which is created in
// TopChromeWebUIProfile.
class SharedTestUIConfig : public DefaultTopChromeWebUIConfig<SharedTestUI> {
 public:
  SharedTestUIConfig()
      : DefaultTopChromeWebUIConfig(content::kChromeUIScheme,
                                    chrome::kChromeUIWebUIToolbarHost) {}
  bool IsPreloadable() override { return true; }
};

}  // namespace

class WebUIContentsPreloadManagerTest : public ChromeRenderViewHostTestHarness {
 public:
  WebUIContentsPreloadManagerTest()
      : ChromeRenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}
  // ChromeRenderViewHostTestHarness:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    test_api().ReregisterMemoryConsumer();
    // Always preload Tab Search.
    auto preload_candidate_selector =
        std::make_unique<testing::NiceMock<MockPreloadCandidateSelector>>();
    preload_candidate_selector_ = preload_candidate_selector.get();
    test_api().SetPreloadCandidateSelector(
        std::move(preload_candidate_selector));
    ON_CALL(*preload_candidate_selector_, GetURLToPreload(_))
        .WillByDefault(Return(GURL(chrome::kChromeUITabSearchURL)));
  }
  void TearDown() override {
    test_memory_consumer_registry_.NotifyUpdateMemoryLimit(
        base::MemoryLimit::Default());
    preload_candidate_selector_ = nullptr;
    // The mock object does not expect itself to leak outside of the test.
    // Clearing it from the preload manager to destroy it.
    test_api().SetPreloadCandidateSelector(nullptr);
    ChromeRenderViewHostTestHarness::TearDown();
  }

  // Fast forwards the time to trigger the preload.
  // Preloading is triggered by either:
  // 1. A delay deadline is reached.
  // 2. The WebContents specified as the busy WebContents to watch emits the
  // first non-empty paint.
  // Since in unit tests the web contents never actually paint, the only way to
  // trigger the preload is to fast forward the time.
  void FastForwardToTriggerPreload() {
    constexpr base::TimeDelta deadline = base::Seconds(3);
    task_environment()->FastForwardBy(deadline);
  }

  WebUIContentsPreloadManager* preload_manager() {
    return WebUIContentsPreloadManager::GetInstance();
  }

  MockPreloadCandidateSelector& preload_candidate_selector() {
    return *preload_candidate_selector_;
  }

  WebUIContentsPreloadManagerTestAPI& test_api() { return test_api_; }

  base::TestMemoryConsumerRegistry test_memory_consumer_registry_;

 private:
  base::test::ScopedFeatureList enabled_feature_{
      features::kPreloadTopChromeWebUI};
  WebUIContentsPreloadManagerTestAPI test_api_;
  raw_ptr<MockPreloadCandidateSelector> preload_candidate_selector_;
};

TEST_F(WebUIContentsPreloadManagerTest, PreloadedContentsIsNullWithoutWarmup) {
  EXPECT_EQ(preload_manager()->preloaded_web_contents(), nullptr);
}

TEST_F(WebUIContentsPreloadManagerTest, PreloadedContentsIsNotNullAfterWarmup) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  test_api().MaybePreloadForBrowserContext(browser_context.get());
  EXPECT_NE(preload_manager()->preloaded_web_contents(), nullptr);
}

TEST_F(WebUIContentsPreloadManagerTest, NoPreloadUnderHeavyMemoryPressure) {
  // Don't preload if the memory pressure is moderate or higher.
  preload_manager();
  test_memory_consumer_registry_.NotifyUpdateMemoryLimit(
      base::MemoryLimit::FromPercent(50));
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  test_api().MaybePreloadForBrowserContext(browser_context.get());
  EXPECT_EQ(preload_manager()->preloaded_web_contents(), nullptr);
}

TEST_F(WebUIContentsPreloadManagerTest, RequestReturnsNonNull) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  RequestResult result =
      preload_manager()->Request(GURL("about:blank"), browser_context.get());
  std::unique_ptr<content::WebContents> web_contents =
      std::move(result.web_contents);
  EXPECT_NE(web_contents, nullptr);
}

TEST_F(WebUIContentsPreloadManagerTest,
       PreloadedContentsIsNotNullAfterRequest) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  preload_manager()->Request(GURL("about:blank"), browser_context.get());
  FastForwardToTriggerPreload();
  EXPECT_NE(preload_manager()->preloaded_web_contents(), nullptr);
}

// With kTopChromeWebUISharedRenderer, a request for a WebUI that has moved to
// TopChromeWebUIProfile creates it there for the user profile.
TEST_F(WebUIContentsPreloadManagerTest,
       RequestCreatesMovedWebUIInTopChromeWebUIProfile) {
  base::test::ScopedFeatureList feature_list(
      features::kTopChromeWebUISharedRenderer);
  webui::ScopedTopChromeWebUIProfileForTesting scoped_profile;
  std::unique_ptr<TestingProfile> user_profile =
      std::make_unique<TestingProfile>();
  RequestResult result = preload_manager()->Request(
      GURL(chrome::kChromeUIWebUIToolbarURL), user_profile.get());
  EXPECT_EQ(webui::GetTopChromeWebUIProfile(),
            result.web_contents->GetBrowserContext());
  EXPECT_EQ(user_profile.get(),
            webui::GetUserProfile(result.web_contents.get()));
}

TEST_F(WebUIContentsPreloadManagerTest,
       PreloadedContentsChangesAfterSecondWarmupWithDifferentContext) {
  std::unique_ptr<content::BrowserContext> first_browser_context =
      std::make_unique<TestingProfile>();
  test_api().MaybePreloadForBrowserContext(first_browser_context.get());
  content::WebContents* first_preloaded_contents =
      preload_manager()->preloaded_web_contents();

  std::unique_ptr<content::BrowserContext> second_browser_context =
      std::make_unique<TestingProfile>();
  test_api().MaybePreloadForBrowserContext(second_browser_context.get());
  content::WebContents* second_preloaded_contents =
      preload_manager()->preloaded_web_contents();

  EXPECT_NE(first_preloaded_contents, second_preloaded_contents);
}

TEST_F(WebUIContentsPreloadManagerTest,
       WebContentsDiffersAfterWarmupThenRequestWithDifferentContext) {
  std::unique_ptr<content::BrowserContext> first_browser_context =
      std::make_unique<TestingProfile>();
  test_api().MaybePreloadForBrowserContext(first_browser_context.get());
  content::WebContents* pre_warmup_web_contents =
      preload_manager()->preloaded_web_contents();

  std::unique_ptr<content::BrowserContext> second_browser_context =
      std::make_unique<TestingProfile>();
  RequestResult result = preload_manager()->Request(
      GURL("about:blank"), second_browser_context.get());
  std::unique_ptr<content::WebContents> made_web_contents =
      std::move(result.web_contents);

  EXPECT_NE(pre_warmup_web_contents, made_web_contents.get());
}

TEST_F(WebUIContentsPreloadManagerTest,
       WebContentsSameAfterWarmupThenRequestWithSameContext) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  test_api().MaybePreloadForBrowserContext(browser_context.get());
  content::WebContents* pre_warmup_web_contents =
      preload_manager()->preloaded_web_contents();

  RequestResult result =
      preload_manager()->Request(GURL("about:blank"), browser_context.get());

  std::unique_ptr<content::WebContents> made_web_contents =
      std::move(result.web_contents);

  EXPECT_EQ(pre_warmup_web_contents, made_web_contents.get());
}

TEST_F(WebUIContentsPreloadManagerTest,
       PreloadedContentsBecomesNullAfterProfileDestruction) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  test_api().MaybePreloadForBrowserContext(browser_context.get());

  EXPECT_NE(preload_manager()->preloaded_web_contents(), nullptr);

  // Destroy the BrowserContext.
  browser_context.reset();

  // Now, check if the preloaded contents have been cleared and become nullptr.
  // This assumes that WebUIContentsPreloadManager listens to BrowserContext
  // destruction and acts accordingly.
  EXPECT_EQ(preload_manager()->preloaded_web_contents(), nullptr);
}

// Verify that calling Request() navigates to the requested URL.
TEST_F(WebUIContentsPreloadManagerTest, RequestNavigation) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  GURL url_to_preload =
      *(test_api().GetNextWebUIURLToPreload(browser_context.get()));
  test_api().MaybePreloadForBrowserContext(browser_context.get());

  // Case 1: Request with the preloaded URL.
  {
    content::WebContents* preloaded_web_contents =
        preload_manager()->preloaded_web_contents();
    EXPECT_EQ(preloaded_web_contents->GetURL(), url_to_preload);

    RequestResult result =
        preload_manager()->Request(url_to_preload, browser_context.get());
    std::unique_ptr<content::WebContents> web_contents =
        std::move(result.web_contents);

    EXPECT_EQ(web_contents.get(), preloaded_web_contents);
  }

  // Case 2: Request with a different URL.
  {
    GURL different_url("about:blank");
    EXPECT_NE(url_to_preload,
              different_url);  // Ensure the URL is indeed different.
    FastForwardToTriggerPreload();
    content::WebContents* preloaded_web_contents =
        preload_manager()->preloaded_web_contents();

    RequestResult result =
        preload_manager()->Request(different_url, browser_context.get());

    std::unique_ptr<content::WebContents> web_contents =
        std::move(result.web_contents);
    // WebContents is reused and navigated to the given URL.
    EXPECT_EQ(web_contents.get(), preloaded_web_contents);
    EXPECT_EQ(web_contents->GetURL(), different_url);
  }
}

// Test that RequestResult::is_ready_to_show is initially false, and it
// becomes true after the preloaded WebUI calls
// TopChromeWebUIController::Embedder::ShowUI().
TEST_F(WebUIContentsPreloadManagerTest, IsReadyToShow) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  test_api().MaybePreloadForBrowserContext(browser_context.get());
  GURL preloaded_url = ExpectHasValue(test_api().GetPreloadedURL());

  // `is_ready_to_show` should be initially false.
  RequestResult result =
      preload_manager()->Request(preloaded_url, browser_context.get());
  EXPECT_NE(result.web_contents, nullptr);
  EXPECT_FALSE(result.is_ready_to_show);

  FastForwardToTriggerPreload();
  content::WebContents* preloaded_web_contents =
      preload_manager()->preloaded_web_contents();
  ASSERT_NE(preloaded_web_contents, nullptr);

  FastForwardToTriggerPreload();
  auto* webui_controller = static_cast<TopChromeWebUIController*>(
      preloaded_web_contents->GetWebUI()->GetController());
  ASSERT_NE(webui_controller, nullptr);
  webui_controller->embedder()->ShowUI();

  // `is_ready_to_show` should be true after ShowUI() call.
  result = preload_manager()->Request(preloaded_url, browser_context.get());
  EXPECT_TRUE(result.is_ready_to_show);
}

// The preloaded contents loads visible, then hides once it's ready to show so
// that it doesn't keep the shared top-chrome renderer at foreground priority.
TEST_F(WebUIContentsPreloadManagerTest, HidesPreloadedContentsWhenReadyToShow) {
  base::test::ScopedFeatureList feature_list{
      features::kPreloadTopChromeWebUIHideWhenReady};
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  test_api().MaybePreloadForBrowserContext(browser_context.get());
  FastForwardToTriggerPreload();
  content::WebContents* preloaded_web_contents =
      preload_manager()->preloaded_web_contents();
  ASSERT_NE(preloaded_web_contents, nullptr);
  EXPECT_EQ(preloaded_web_contents->GetVisibility(),
            content::Visibility::VISIBLE);

  auto* webui_controller = static_cast<TopChromeWebUIController*>(
      preloaded_web_contents->GetWebUI()->GetController());
  ASSERT_NE(webui_controller, nullptr);
  webui_controller->embedder()->ShowUI();

  EXPECT_EQ(preloaded_web_contents->GetVisibility(),
            content::Visibility::HIDDEN);
}

// Regression test for crbug.com/329954901.
TEST_F(WebUIContentsPreloadManagerTest, RequestThenWarmupShouldNotCrash) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  std::unique_ptr<content::BrowserContext> browser_context2 =
      std::make_unique<TestingProfile>();
  const GURL url_to_preload =
      *(test_api().GetNextWebUIURLToPreload(browser_context.get()));

  RequestResult result =
      preload_manager()->Request(url_to_preload, browser_context.get());
  // Preload for a different browser context.
  test_api().MaybePreloadForBrowserContext(browser_context2.get());
}

// Tests that the preload manager preloads the WebUI decided by the candidate
// selector.
TEST_F(WebUIContentsPreloadManagerTest, CandidateSelector) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  const GURL url1("chrome://example1"), url2("chrome://example2");

  ON_CALL(preload_candidate_selector(), GetURLToPreload(_))
      .WillByDefault(Return(url1));
  test_api().MaybePreloadForBrowserContext(browser_context.get());
  EXPECT_EQ(preload_manager()->preloaded_web_contents()->GetVisibleURL(), url1);

  ON_CALL(preload_candidate_selector(), GetURLToPreload(_))
      .WillByDefault(Return(url2));
  RequestResult result =
      preload_manager()->Request(url1, browser_context.get());
  EXPECT_EQ(result.web_contents->GetVisibleURL(), url1);

  FastForwardToTriggerPreload();
  EXPECT_EQ(preload_manager()->preloaded_web_contents()->GetVisibleURL(), url2);
}

// Tests that WebUI destroy may trigger new preloading.
TEST_F(WebUIContentsPreloadManagerTest, PreloadOnWebUIDestroy) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  const GURL url1("chrome://example1"), url2("chrome://example2");

  // URL1 is preferred over URL2.
  ON_CALL(preload_candidate_selector(), GetURLToPreload(_))
      .WillByDefault(Return(url1));
  test_api().MaybePreloadForBrowserContext(browser_context.get());
  // Initially, URL1 is preloaded.
  EXPECT_EQ(preload_manager()->preloaded_web_contents()->GetVisibleURL(), url1);

  // Now, show URL1, then URL2 is preloaded.
  ON_CALL(preload_candidate_selector(), GetURLToPreload(_))
      .WillByDefault(Return(url2));
  RequestResult result =
      preload_manager()->Request(url1, browser_context.get());
  EXPECT_EQ(result.web_contents->GetVisibleURL(), url1);
  FastForwardToTriggerPreload();
  EXPECT_EQ(preload_manager()->preloaded_web_contents()->GetVisibleURL(), url2);

  // Destroy URL1. Since URL1 is preferred over URL2, URL1 should be preloaded.
  ON_CALL(preload_candidate_selector(), GetURLToPreload(_))
      .WillByDefault(Return(url1));
  result.web_contents.reset();
  FastForwardToTriggerPreload();
  EXPECT_EQ(preload_manager()->preloaded_web_contents()->GetVisibleURL(), url1);
}

// Tests that `Request(url)` retains the url path if it exists.
TEST_F(WebUIContentsPreloadManagerTest, RequestURLHasPath) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  const GURL url1("chrome://example1"), url2("chrome://example2");
  ON_CALL(preload_candidate_selector(), GetURLToPreload(_))
      .WillByDefault(Return(url1));
  test_api().MaybePreloadForBrowserContext(browser_context.get());

  // Case 1: request a WebUI that is preloaded.
  {
    EXPECT_EQ(preload_manager()->preloaded_web_contents()->GetVisibleURL(),
              url1);
    const GURL url1_with_path = url1.Resolve("path");
    RequestResult result =
        preload_manager()->Request(url1_with_path, browser_context.get());
    EXPECT_EQ(result.web_contents->GetVisibleURL(), url1_with_path);
  }

  // Case 2: request a WebUI that is not preloaded.
  {
    FastForwardToTriggerPreload();
    EXPECT_EQ(preload_manager()->preloaded_web_contents()->GetVisibleURL(),
              url1);
    const GURL url2_with_path = url2.Resolve("path");
    RequestResult result =
        preload_manager()->Request(url2_with_path, browser_context.get());
    EXPECT_EQ(result.web_contents->GetVisibleURL(), url2_with_path);
  }
}

// Tests that the preloading does not happen until the observed web contents
// emits the non-empty paint.
TEST_F(WebUIContentsPreloadManagerTest, DelayPreloadUntilNonEmptyPaint) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  std::unique_ptr<content::WebContents> test_web_contents =
      content::WebContentsTester::CreateTestWebContents(browser_context.get(),
                                                        nullptr);
  test_api().MaybePreloadForBrowserContextLater(
      browser_context.get(), test_web_contents.get(), base::TimeDelta::Max());
  // Not yet preload.
  EXPECT_EQ(preload_manager()->preloaded_web_contents(), nullptr);
  // Notify the first non-empty paint.
  content::WebContentsTester::For(test_web_contents.get())
      ->TestDidFirstVisuallyNonEmptyPaint();
  // Now it's preloaded.
  EXPECT_NE(preload_manager()->preloaded_web_contents(), nullptr);
}

// Tests that the preloading does not happen until the deadline has passed.
TEST_F(WebUIContentsPreloadManagerTest, DelayPreloadUntilDeadline) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  const base::TimeDelta deadline = base::Seconds(3);
  test_api().MaybePreloadForBrowserContextLater(browser_context.get(), nullptr,
                                                deadline);
  // Not yet preload.
  EXPECT_EQ(preload_manager()->preloaded_web_contents(), nullptr);
  // Fast forward time to pass deadline.
  FastForwardToTriggerPreload();
  // Now it's preloaded.
  EXPECT_NE(preload_manager()->preloaded_web_contents(), nullptr);
}

// Tests that a pending preload is cancelled when a new preload comes in.
TEST_F(WebUIContentsPreloadManagerTest, PendingDelayCancelDueToNewPreload) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  std::unique_ptr<content::WebContents> test_web_contents =
      content::WebContentsTester::CreateTestWebContents(browser_context.get(),
                                                        nullptr);
  std::unique_ptr<content::BrowserContext> browser_context2 =
      std::make_unique<TestingProfile>();
  std::unique_ptr<content::WebContents> test_web_contents2 =
      content::WebContentsTester::CreateTestWebContents(browser_context2.get(),
                                                        nullptr);
  test_api().MaybePreloadForBrowserContextLater(
      browser_context.get(), test_web_contents.get(), base::TimeDelta::Max());
  // Not yet preload.
  EXPECT_EQ(preload_manager()->preloaded_web_contents(), nullptr);
  // Preload under another profile.
  test_api().MaybePreloadForBrowserContextLater(
      browser_context2.get(), test_web_contents2.get(), base::TimeDelta::Max());
  // Notify the 1st non-empty paint of the first web contents.
  content::WebContentsTester::For(test_web_contents.get())
      ->TestDidFirstVisuallyNonEmptyPaint();
  // Still not preloaded.
  EXPECT_EQ(preload_manager()->preloaded_web_contents(), nullptr);
  // Notify the 2nd non-empty paint of the first web contents.
  content::WebContentsTester::For(test_web_contents2.get())
      ->TestDidFirstVisuallyNonEmptyPaint();
  // Now it's preloaded.
  EXPECT_NE(preload_manager()->preloaded_web_contents(), nullptr);
  EXPECT_EQ(preload_manager()->preloaded_web_contents()->GetBrowserContext(),
            browser_context2.get());
}

// Tests that a pending preload is cancelled when its profile is destroying.
TEST_F(WebUIContentsPreloadManagerTest, PendingDelayCancelDueToProfileDestroy) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  std::unique_ptr<content::WebContents> test_web_contents =
      content::WebContentsTester::CreateTestWebContents(browser_context.get(),
                                                        nullptr);
  const base::TimeDelta deadline = base::Seconds(3);
  test_api().MaybePreloadForBrowserContextLater(
      browser_context.get(), test_web_contents.get(), deadline);
  // Not yet preload.
  EXPECT_EQ(preload_manager()->preloaded_web_contents(), nullptr);
  // Destroy the profile.
  test_web_contents.reset();
  browser_context.reset();
  // Fast forward time to pass deadline.
  FastForwardToTriggerPreload();
  // Still not preloaded.
  EXPECT_EQ(preload_manager()->preloaded_web_contents(), nullptr);
}

// Tests that delayed preload is eventually fired only once due to non-empty
// paint or deadline passing, but not both.
TEST_F(WebUIContentsPreloadManagerTest, DelayPreloadFireOnce) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();
  std::unique_ptr<content::WebContents> test_web_contents =
      content::WebContentsTester::CreateTestWebContents(browser_context.get(),
                                                        nullptr);
  const base::TimeDelta deadline = base::Seconds(3);

  // == 1st preload ==
  test_api().MaybePreloadForBrowserContextLater(
      browser_context.get(), test_web_contents.get(), deadline);
  // Not yet preload.
  EXPECT_EQ(preload_manager()->preloaded_web_contents(), nullptr);
  // Notify the first non-empty paint.
  content::WebContentsTester::For(test_web_contents.get())
      ->TestDidFirstVisuallyNonEmptyPaint();
  // Now it's preloaded.
  EXPECT_NE(preload_manager()->preloaded_web_contents(), nullptr);
  test_api().SetPreloadedContents(nullptr);

  // Fast forward to pass deadline should not trigger preload.
  FastForwardToTriggerPreload();
  EXPECT_EQ(preload_manager()->preloaded_web_contents(), nullptr);

  // == 2nd preload ==
  test_api().MaybePreloadForBrowserContextLater(
      browser_context.get(), test_web_contents.get(), deadline);
  // Not yet preload.
  EXPECT_EQ(preload_manager()->preloaded_web_contents(), nullptr);
  // Fast forward to pass deadline should trigger preload.
  task_environment()->FastForwardBy(deadline);
  EXPECT_NE(preload_manager()->preloaded_web_contents(), nullptr);
  test_api().SetPreloadedContents(nullptr);

  // The first non-empty paint should not trigger preload.
  content::WebContentsTester::For(test_web_contents.get())
      ->TestDidFirstVisuallyNonEmptyPaint();
  EXPECT_EQ(preload_manager()->preloaded_web_contents(), nullptr);
}

// Tests that SetPreloadedContents() does not lead to a new
// PendingPreload due to the destruction of old preloaded
// contents.
TEST_F(WebUIContentsPreloadManagerTest,
       NoPendingPreloadAfterSetPreloadedContents) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();

  // First, preload a WebContents.
  test_api().MaybePreloadForBrowserContext(browser_context.get());
  ASSERT_NE(preload_manager()->preloaded_web_contents(), nullptr);
  base::WeakPtr<content::WebContents> old_preloaded_contents =
      preload_manager()->preloaded_web_contents()->GetWeakPtr();

  // Then, simulate setting a new preloaded contents.
  std::unique_ptr<content::WebContents> new_preloaded_contents =
      content::WebContentsTester::CreateTestWebContents(browser_context.get(),
                                                        nullptr);
  WebUIContentsPreloadState::GetOrCreateForWebContents(
      new_preloaded_contents.get());
  test_api().SetPreloadedContents(std::move(new_preloaded_contents));
  EXPECT_TRUE(old_preloaded_contents.WasInvalidated());
  EXPECT_FALSE(test_api().HasPendingPreload());
}

TEST_F(WebUIContentsPreloadManagerTest, NoPreloadWhenBrowserShuttingDown) {
  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();

  // Schedule a delayed preload before shutdown starts, then begin shutdown
  // before the deadline passes.
  test_api().MaybePreloadForBrowserContextLater(browser_context.get(), nullptr,
                                                base::Seconds(3));
  EXPECT_TRUE(test_api().HasPendingPreload());

  TestingBrowserProcess::GetGlobal()->SetShuttingDown(true);
  base::ScopedClosureRunner reset_shutting_down(base::BindOnce(
      [](TestingBrowserProcess* browser_process) {
        browser_process->SetShuttingDown(false);
      },
      TestingBrowserProcess::GetGlobal()));

  FastForwardToTriggerPreload();
  EXPECT_EQ(preload_manager()->preloaded_web_contents(), nullptr);

  // Neither immediate nor delayed preloads should be started during shutdown.
  test_api().MaybePreloadForBrowserContext(browser_context.get());
  EXPECT_EQ(preload_manager()->preloaded_web_contents(), nullptr);

  test_api().MaybePreloadForBrowserContextLater(browser_context.get(), nullptr,
                                                base::Seconds(3));
  EXPECT_FALSE(test_api().HasPendingPreload());
  FastForwardToTriggerPreload();
  EXPECT_EQ(preload_manager()->preloaded_web_contents(), nullptr);
}

// Tests that a WebUI that uses TopChromeWebUIProfile is preloaded there for the
// user profile, and that only a request for that user profile takes it.
TEST_F(WebUIContentsPreloadManagerTest, PreloadsInTopChromeWebUIProfile) {
  base::test::ScopedFeatureList feature_list(
      features::kTopChromeWebUISharedRenderer);
  webui::ScopedTopChromeWebUIProfileForTesting scoped_profile;
  Profile* top_chrome_webui_profile = webui::GetTopChromeWebUIProfile();
  ASSERT_TRUE(top_chrome_webui_profile);
  content::ScopedWebUIConfigRegistration config_registration(
      std::make_unique<SharedTestUIConfig>());
  const GURL url(kSharedWebUIURL);
  ON_CALL(preload_candidate_selector(), GetURLToPreload(_))
      .WillByDefault(Return(url));
  std::unique_ptr<TestingProfile> user_profile =
      std::make_unique<TestingProfile>();
  std::unique_ptr<TestingProfile> other_user_profile =
      std::make_unique<TestingProfile>();

  test_api().MaybePreloadForBrowserContext(user_profile.get());
  content::WebContents* preloaded = preload_manager()->preloaded_web_contents();
  ASSERT_TRUE(preloaded);
  EXPECT_EQ(top_chrome_webui_profile, preloaded->GetBrowserContext());
  EXPECT_EQ(user_profile.get(), webui::GetUserProfile(preloaded));

  // A request for another user profile doesn't take it.
  RequestResult other_result =
      preload_manager()->Request(url, other_user_profile.get());
  EXPECT_NE(preloaded, other_result.web_contents.get());
  EXPECT_EQ(top_chrome_webui_profile,
            other_result.web_contents->GetBrowserContext());
  EXPECT_EQ(other_user_profile.get(),
            webui::GetUserProfile(other_result.web_contents.get()));
  EXPECT_EQ(preloaded, preload_manager()->preloaded_web_contents());

  // A request for the user profile takes it.
  RequestResult result = preload_manager()->Request(url, user_profile.get());
  EXPECT_EQ(preloaded, result.web_contents.get());

  // Destroying the user profile destroys its preloaded contents.
  FastForwardToTriggerPreload();
  ASSERT_TRUE(preload_manager()->preloaded_web_contents());
  EXPECT_EQ(user_profile.get(),
            webui::GetUserProfile(preload_manager()->preloaded_web_contents()));
  result.web_contents.reset();
  other_result.web_contents.reset();
  user_profile.reset();
  EXPECT_FALSE(preload_manager()->preloaded_web_contents());
}

// Tests that a WebUI that uses TopChromeWebUIProfile isn't preloaded for an
// Incognito user profile, like a WebUI in the user profile.
TEST_F(WebUIContentsPreloadManagerTest,
       DoesNotPreloadInTopChromeWebUIProfileForIncognito) {
  base::test::ScopedFeatureList feature_list(
      features::kTopChromeWebUISharedRenderer);
  webui::ScopedTopChromeWebUIProfileForTesting scoped_profile;
  ASSERT_TRUE(webui::GetTopChromeWebUIProfile());
  content::ScopedWebUIConfigRegistration config_registration(
      std::make_unique<SharedTestUIConfig>());
  std::unique_ptr<TestingProfile> profile = std::make_unique<TestingProfile>();
  Profile* incognito_profile =
      profile->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  ON_CALL(preload_candidate_selector(), GetURLToPreload(_))
      .WillByDefault(Return(GURL("chrome://example1")));
  test_api().MaybePreloadForBrowserContext(incognito_profile);
  EXPECT_FALSE(preload_manager()->preloaded_web_contents());

  ON_CALL(preload_candidate_selector(), GetURLToPreload(_))
      .WillByDefault(Return(GURL(kSharedWebUIURL)));
  test_api().MaybePreloadForBrowserContext(incognito_profile);
  EXPECT_FALSE(preload_manager()->preloaded_web_contents());
}

#if BUILDFLAG(IS_MAC)
TEST_F(WebUIContentsPreloadManagerTest,
       SetsMacDelegateOptionsForEligibleWebUIs) {
  class DedicatedTestUIConfig
      : public DefaultTopChromeWebUIConfig<SharedTestUI> {
   public:
    DedicatedTestUIConfig()
        : DefaultTopChromeWebUIConfig(content::kChromeUIScheme,
                                      "dedicated-test",
                                      ProcessModel::kDedicatedProcess) {}
  };
  class TestUntrustedWebUIConfig
      : public content::DefaultWebUIConfig<content::WebUIController> {
   public:
    explicit TestUntrustedWebUIConfig(std::string_view host)
        : DefaultWebUIConfig(content::kChromeUIUntrustedScheme, host) {}
  };

  content::ScopedWebUIConfigRegistration dedicated_registration(
      std::make_unique<DedicatedTestUIConfig>());
  content::ScopedWebUIConfigRegistration read_anything_registration(
      std::make_unique<TestUntrustedWebUIConfig>(
          chrome::kChromeUIUntrustedReadAnythingSidePanelHost));
  content::ScopedWebUIConfigRegistration other_untrusted_registration(
      std::make_unique<TestUntrustedWebUIConfig>("other-untrusted-test"));

  std::unique_ptr<content::BrowserContext> browser_context =
      std::make_unique<TestingProfile>();

  // Shared-process `chrome://` Top Chrome WebUIs opt into
  // `BrowserUIDefaults()`.
  test_api().MaybePreloadForBrowserContext(browser_context.get());
  content::WebContents* preloaded = preload_manager()->preloaded_web_contents();
  ASSERT_TRUE(preloaded);
  EXPECT_EQ(ChromeRenderWidgetHostViewMacDelegateOptions::Get(preloaded),
            ChromeRenderWidgetHostViewMacDelegateOptions::BrowserUIDefaults());

  // Redirecting a preloaded `WebContents` to `about:blank` resets to defaults.
  RequestResult blank_result =
      preload_manager()->Request(GURL("about:blank"), browser_context.get());
  EXPECT_EQ(blank_result.web_contents.get(), preloaded);
  EXPECT_EQ(ChromeRenderWidgetHostViewMacDelegateOptions::Get(
                blank_result.web_contents.get()),
            ChromeRenderWidgetHostViewMacDelegateOptions{});

  // Untrusted Read Anything side panel opts into `BrowserUIDefaults()`.
  RequestResult read_anything_result = preload_manager()->Request(
      GURL(chrome::kChromeUIUntrustedReadAnythingSidePanelURL),
      browser_context.get());
  EXPECT_EQ(ChromeRenderWidgetHostViewMacDelegateOptions::Get(
                read_anything_result.web_contents.get()),
            ChromeRenderWidgetHostViewMacDelegateOptions::BrowserUIDefaults());

  // Dedicated-process `chrome://` and other `chrome-untrusted://` WebUIs stay
  // on default options.
  RequestResult dedicated_result = preload_manager()->Request(
      GURL("chrome://dedicated-test/"), browser_context.get());
  EXPECT_EQ(ChromeRenderWidgetHostViewMacDelegateOptions::Get(
                dedicated_result.web_contents.get()),
            ChromeRenderWidgetHostViewMacDelegateOptions{});

  RequestResult other_untrusted_result = preload_manager()->Request(
      GURL("chrome-untrusted://other-untrusted-test/"), browser_context.get());
  EXPECT_EQ(ChromeRenderWidgetHostViewMacDelegateOptions::Get(
                other_untrusted_result.web_contents.get()),
            ChromeRenderWidgetHostViewMacDelegateOptions{});
}
#endif  // BUILDFLAG(IS_MAC)
