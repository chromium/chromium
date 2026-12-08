// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/reader_mode/tab_utils.h"

#include <memory>
#include <string>

#include "base/location.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "chrome/browser/reader_mode/reader_mode_service_factory.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/back_forward_cache/back_forward_cache_disable.h"
#include "components/web_distiller/content/browser/distiller_javascript_utils.h"
#include "components/web_distiller/core/article_entry.h"
#include "components/web_distiller/core/distilled_content_store.h"
#include "components/web_distiller/core/proto/distilled_article.pb.h"
#include "components/web_distiller/core/url_constants.h"
#include "components/web_distiller/core/url_utils.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/back_forward_cache_util.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

namespace reader_mode {

namespace {

web_distiller::ArticleEntry CreateTestEntry(const std::string& entry_id,
                                            const GURL& page_url) {
  web_distiller::ArticleEntry entry;
  entry.entry_id = entry_id;
  entry.pages.push_back(page_url);
  return entry;
}

web_distiller::DistilledArticleProto CreateTestArticle(
    const GURL& page_url,
    const std::string& html) {
  web_distiller::DistilledArticleProto article;
  web_distiller::DistilledPageProto* page = article.add_pages();
  page->set_url(page_url.spec());
  page->set_html(html);
  return article;
}

void EnsureDistillerJavaScriptWorldId() {
  if (!web_distiller::DistillerJavaScriptWorldIdIsSet()) {
    web_distiller::SetDistillerJavaScriptWorldId(
        ISOLATED_WORLD_ID_CHROME_INTERNAL);
  }
}

void InjectCachedArticle(ReaderModeContextKeyedService* service,
                         const std::string& entry_id,
                         const GURL& page_url,
                         const web_distiller::DistilledArticleProto& article) {
  static_cast<web_distiller::InMemoryContentStore*>(
      service->GetContentStoreForTesting())
      ->InjectContent(CreateTestEntry(entry_id, page_url), article);
}

}  // namespace

class TabUtilsTest : public ChromeRenderViewHostTestHarness {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    EnsureDistillerJavaScriptWorldId();
  }

  ReaderModeContextKeyedService* GetService() {
    return ReaderModeServiceFactory::GetForBrowserContext(profile());
  }

  // Drains all tasks (including `DeleteSoon` deletions) already posted to the
  // UI thread, in FIFO order.
  void FlushPendingUiTasks() {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, task_environment()->QuitClosure());
    task_environment()->RunUntilQuit();
  }
};

TEST_F(TabUtilsTest, NonDistillableUrlsFailWithoutDistillingOrNavigating) {
  ReaderModeContextKeyedService* service = GetService();
  ASSERT_NE(service, nullptr);

  content::BackForwardCacheDisabledTester bfcache_tester;
  const GURL kNonDistillableUrls[] = {
      GURL("chrome://version/"),
      GURL("file:///tmp/a.html"),
      GURL("about:blank"),
  };

  for (const GURL& url : kNonDistillableUrls) {
    SCOPED_TRACE(url.spec());
    NavigateAndCommit(url);
    const content::GlobalRenderFrameHostId rfh_id = main_rfh()->GetGlobalId();

    int call_count = 0;
    bool callback_result = true;
    DistillCurrentPageAndViewIfSuccessful(
        web_contents(), base::BindLambdaForTesting([&](bool success) {
          ++call_count;
          callback_result = success;
        }));

    EXPECT_EQ(call_count, 1);
    EXPECT_FALSE(callback_result);
    EXPECT_FALSE(service->HasTaskTrackerForTesting(url));
    EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);
    EXPECT_FALSE(bfcache_tester.IsDisabledForFrameWithReason(
        rfh_id.child_id.GetUnsafeValue(), rfh_id.frame_routing_id,
        back_forward_cache::DisabledReason(
            back_forward_cache::DisabledReasonId::
                kDomDistiller_SelfDeletingRequestDelegate)));
    FlushPendingUiTasks();
    EXPECT_EQ(call_count, 1);
  }
}

TEST_F(TabUtilsTest, CachedArticleSucceedsAndNavigatesToViewer) {
  ReaderModeContextKeyedService* service = GetService();
  ASSERT_NE(service, nullptr);

  const GURL article_url("https://example.test/cached-article");
  NavigateAndCommit(article_url);
  InjectCachedArticle(
      service, "cached-entry", article_url,
      CreateTestArticle(article_url, "<div>Distilled body</div>"));

  int call_count = 0;
  bool callback_result = false;
  DistillCurrentPageAndViewIfSuccessful(
      web_contents(), base::BindLambdaForTesting([&](bool success) {
        ++call_count;
        callback_result = success;
      }));

  ASSERT_TRUE(base::test::RunUntil([&]() { return call_count > 0; }));
  FlushPendingUiTasks();

  EXPECT_EQ(call_count, 1);
  EXPECT_TRUE(callback_result);

  content::NavigationEntry* pending_entry =
      web_contents()->GetController().GetPendingEntry();
  ASSERT_NE(pending_entry, nullptr);
  EXPECT_EQ(pending_entry->GetURL().scheme(),
            web_distiller::kWebDistillerScheme);
  EXPECT_EQ(web_distiller::url_utils::GetOriginalUrlFromDistillerUrl(
                pending_entry->GetURL()),
            article_url);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(pending_entry->GetTransitionType(),
                                           ui::PAGE_TRANSITION_AUTO_BOOKMARK));
}

TEST_F(TabUtilsTest, EmptyArticleFailsWithoutNavigating) {
  ReaderModeContextKeyedService* service = GetService();
  ASSERT_NE(service, nullptr);

  const GURL empty_html_url("https://example.test/empty-html");
  NavigateAndCommit(empty_html_url);
  InjectCachedArticle(service, "empty-html-entry", empty_html_url,
                      CreateTestArticle(empty_html_url, ""));

  int call_count = 0;
  bool callback_result = true;
  DistillCurrentPageAndViewIfSuccessful(
      web_contents(), base::BindLambdaForTesting([&](bool success) {
        ++call_count;
        callback_result = success;
      }));

  ASSERT_TRUE(base::test::RunUntil([&]() { return call_count > 0; }));
  FlushPendingUiTasks();

  EXPECT_EQ(call_count, 1);
  EXPECT_FALSE(callback_result);
  EXPECT_EQ(web_contents()->GetController().GetPendingEntry(), nullptr);
}

TEST_F(TabUtilsTest, NavigationAwayCancelsInFlightDistillation) {
  ReaderModeContextKeyedService* service = GetService();
  ASSERT_NE(service, nullptr);

  const GURL article_url("https://example.test/inflight-nav-away");
  NavigateAndCommit(article_url);

  int call_count = 0;
  bool callback_result = true;
  DistillCurrentPageAndViewIfSuccessful(
      web_contents(), base::BindLambdaForTesting([&](bool success) {
        ++call_count;
        callback_result = success;
      }));

  EXPECT_TRUE(service->HasTaskTrackerForTesting(article_url));
  EXPECT_EQ(call_count, 0);

  NavigateAndCommit(GURL("https://example.test/other"));
  EXPECT_EQ(call_count, 1);
  EXPECT_FALSE(callback_result);
  EXPECT_FALSE(service->HasTaskTrackerForTesting(article_url));

  // Further navigation must not re-invoke the callback.
  NavigateAndCommit(GURL("https://example.test/third"));
  FlushPendingUiTasks();
  EXPECT_EQ(call_count, 1);
}

TEST_F(TabUtilsTest, RendererCrashCancelsInFlightDistillation) {
  ReaderModeContextKeyedService* service = GetService();
  ASSERT_NE(service, nullptr);

  const GURL article_url("https://example.test/inflight-crash");
  NavigateAndCommit(article_url);

  int call_count = 0;
  bool callback_result = true;
  DistillCurrentPageAndViewIfSuccessful(
      web_contents(), base::BindLambdaForTesting([&](bool success) {
        ++call_count;
        callback_result = success;
      }));

  EXPECT_TRUE(service->HasTaskTrackerForTesting(article_url));
  EXPECT_EQ(call_count, 0);

  process()->SimulateCrash();
  EXPECT_EQ(call_count, 1);
  EXPECT_FALSE(callback_result);
  EXPECT_FALSE(service->HasTaskTrackerForTesting(article_url));

  FlushPendingUiTasks();
  EXPECT_EQ(call_count, 1);
}

TEST_F(TabUtilsTest, WebContentsDestroyedCancelsInFlightDistillation) {
  ReaderModeContextKeyedService* service = GetService();
  ASSERT_NE(service, nullptr);

  const GURL article_url("https://example.test/inflight-destroy");
  std::unique_ptr<content::WebContents> separate_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  content::WebContentsTester::For(separate_contents.get())
      ->NavigateAndCommit(article_url);

  int call_count = 0;
  bool callback_result = true;
  DistillCurrentPageAndViewIfSuccessful(
      separate_contents.get(), base::BindLambdaForTesting([&](bool success) {
        ++call_count;
        callback_result = success;
      }));

  EXPECT_TRUE(service->HasTaskTrackerForTesting(article_url));
  EXPECT_EQ(call_count, 0);

  separate_contents.reset();
  EXPECT_EQ(call_count, 1);
  EXPECT_FALSE(callback_result);
  EXPECT_FALSE(service->HasTaskTrackerForTesting(article_url));

  FlushPendingUiTasks();
  EXPECT_EQ(call_count, 1);
}

TEST_F(TabUtilsTest, DistillAndViewNavigatesDestinationToViewerForSourceUrl) {
  ReaderModeContextKeyedService* service = GetService();
  ASSERT_NE(service, nullptr);

  const GURL source_url("https://example.test/source-article");
  std::unique_ptr<content::WebContents> source_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  content::WebContentsTester::For(source_contents.get())
      ->NavigateAndCommit(source_url);

  DistillAndView(source_contents.get(), web_contents());

  EXPECT_TRUE(service->HasTaskTrackerForTesting(source_url));
  EXPECT_EQ(source_contents->GetController().GetPendingEntry(), nullptr);

  content::NavigationEntry* dest_pending =
      web_contents()->GetController().GetPendingEntry();
  ASSERT_NE(dest_pending, nullptr);
  EXPECT_EQ(dest_pending->GetURL().scheme(),
            web_distiller::kWebDistillerScheme);
  EXPECT_EQ(web_distiller::url_utils::GetOriginalUrlFromDistillerUrl(
                dest_pending->GetURL()),
            source_url);
  EXPECT_TRUE(ui::PageTransitionCoreTypeIs(dest_pending->GetTransitionType(),
                                           ui::PAGE_TRANSITION_AUTO_BOOKMARK));

  source_contents.reset();
  EXPECT_FALSE(service->HasTaskTrackerForTesting(source_url));
  FlushPendingUiTasks();
}

TEST_F(TabUtilsTest,
       DistillCurrentPageStartsDistillationAndDisablesBackForwardCache) {
  ReaderModeContextKeyedService* service = GetService();
  ASSERT_NE(service, nullptr);

  content::BackForwardCacheDisabledTester bfcache_tester;
  const GURL article_url("https://example.test/distill-current-page");
  NavigateAndCommit(article_url);

  const content::GlobalRenderFrameHostId rfh_id = main_rfh()->GetGlobalId();
  DistillCurrentPage(web_contents());

  EXPECT_TRUE(service->HasTaskTrackerForTesting(article_url));
  EXPECT_TRUE(bfcache_tester.IsDisabledForFrameWithReason(
      rfh_id.child_id.GetUnsafeValue(), rfh_id.frame_routing_id,
      back_forward_cache::DisabledReason(
          back_forward_cache::DisabledReasonId::
              kDomDistiller_SelfDeletingRequestDelegate)));

  NavigateAndCommit(GURL("https://example.test/cleanup"));
  EXPECT_FALSE(service->HasTaskTrackerForTesting(article_url));
  FlushPendingUiTasks();
}

TEST_F(TabUtilsTest, DistillCurrentPageIgnoresNonDistillableUrl) {
  ReaderModeContextKeyedService* service = GetService();
  ASSERT_NE(service, nullptr);

  content::BackForwardCacheDisabledTester bfcache_tester;
  const GURL url("chrome://version/");
  NavigateAndCommit(url);

  const content::GlobalRenderFrameHostId rfh_id = main_rfh()->GetGlobalId();
  DistillCurrentPage(web_contents());

  EXPECT_FALSE(service->HasTaskTrackerForTesting(url));
  EXPECT_FALSE(bfcache_tester.IsDisabledForFrameWithReason(
      rfh_id.child_id.GetUnsafeValue(), rfh_id.frame_routing_id,
      back_forward_cache::DisabledReason(
          back_forward_cache::DisabledReasonId::
              kDomDistiller_SelfDeletingRequestDelegate)));
  FlushPendingUiTasks();
}

TEST_F(TabUtilsTest,
       RunHeuristicsOnWebContentsReturnsFalseOnWebContentsDestroyed) {
  std::unique_ptr<content::WebContents> separate_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  content::WebContentsTester::For(separate_contents.get())
      ->NavigateAndCommit(GURL("https://example.test/heuristics"));

  int call_count = 0;
  bool callback_result = true;
  RunHeuristicsOnWebContents(separate_contents.get(),
                             base::BindLambdaForTesting([&](bool result) {
                               ++call_count;
                               callback_result = result;
                             }));

  separate_contents.reset();
  FlushPendingUiTasks();

  EXPECT_EQ(call_count, 1);
  EXPECT_FALSE(callback_result);
}

}  // namespace reader_mode
