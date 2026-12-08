// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/reader_mode/lazy_reader_mode_service.h"

#include <memory>
#include <string>
#include <utility>

#include "base/callback_list.h"
#include "base/location.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/reader_mode/reader_mode_service_factory.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/web_distiller/content/browser/distiller_javascript_utils.h"
#include "components/web_distiller/content/browser/distiller_page_web_contents.h"
#include "components/web_distiller/core/article_entry.h"
#include "components/web_distiller/core/distilled_content_store.h"
#include "components/web_distiller/core/distilled_page_prefs.h"
#include "components/web_distiller/core/distiller.h"
#include "components/web_distiller/core/distiller_options.h"
#include "components/web_distiller/core/distiller_page.h"
#include "components/web_distiller/core/distiller_ui_handle.h"
#include "components/web_distiller/core/proto/distilled_article.pb.h"
#include "components/web_distiller/core/task_tracker.h"
#include "content/public/browser/browser_context.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"

namespace reader_mode {

namespace {

class FakeDistillerUIHandle : public web_distiller::DistillerUIHandle {
 public:
  void OpenSettings() override {}
};

class RecordingViewRequestDelegate : public web_distiller::ViewRequestDelegate {
 public:
  void OnArticleReady(
      const web_distiller::DistilledArticleProto* article_proto) override {
    ++ready_count_;
    if (article_proto && article_proto->pages_size() > 0) {
      received_html_ = article_proto->pages(0).html();
    }
  }

  int ready_count() const { return ready_count_; }
  const std::string& received_html() const { return received_html_; }

 private:
  int ready_count_ = 0;
  std::string received_html_;
};

void EnsureDistillerJavaScriptWorldId() {
  if (!web_distiller::DistillerJavaScriptWorldIdIsSet()) {
    web_distiller::SetDistillerJavaScriptWorldId(
        ISOLATED_WORLD_ID_CHROME_INTERNAL);
  }
}

}  // namespace

class LazyReaderModeServiceTest : public ChromeRenderViewHostTestHarness {
 protected:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    EnsureDistillerJavaScriptWorldId();
    ReaderModeServiceFactory::GetInstance()->SetTestingFactory(
        profile(),
        base::BindLambdaForTesting([this](content::BrowserContext* context)
                                       -> std::unique_ptr<KeyedService> {
          ++build_count_;
          return std::make_unique<ReaderModeContextKeyedService>(
              std::make_unique<web_distiller::DistillerFactoryImpl>(
                  web_distiller::DistillerOptions()),
              std::make_unique<web_distiller::DistillerPageWebContentsFactory>(
                  context),
              std::make_unique<web_distiller::DistilledPagePrefs>(
                  Profile::FromBrowserContext(context)->GetPrefs()),
              std::make_unique<FakeDistillerUIHandle>(),
              base::CallbackListSubscription());
        }));
  }

  int build_count() const { return build_count_; }

  // Drains all tasks (including `DeleteSoon` deletions and async cache loads)
  // already posted to the UI thread, in FIFO order.
  void FlushPendingUiTasks() {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, task_environment()->QuitClosure());
    task_environment()->RunUntilQuit();
  }

 private:
  int build_count_ = 0;
};

TEST_F(LazyReaderModeServiceTest,
       CreateDoesNotBuildBackingServiceUntilFirstUse) {
  LazyReaderModeService* lazy_service =
      LazyReaderModeService::Create(profile());
  ASSERT_NE(lazy_service, nullptr);
  EXPECT_EQ(build_count(), 0);

  web_distiller::DistilledPagePrefs* prefs =
      lazy_service->GetDistilledPagePrefs();
  EXPECT_EQ(build_count(), 1);
  ASSERT_NE(prefs, nullptr);

  ReaderModeContextKeyedService* backing_service =
      ReaderModeServiceFactory::GetForBrowserContext(profile());
  ASSERT_NE(backing_service, nullptr);
  EXPECT_EQ(prefs, backing_service->GetDistilledPagePrefs());

  web_distiller::DistillerUIHandle* ui_handle =
      lazy_service->GetDistillerUIHandle();
  EXPECT_EQ(build_count(), 1);
  ASSERT_NE(ui_handle, nullptr);
  EXPECT_EQ(ui_handle, backing_service->GetDistillerUIHandle());

  std::unique_ptr<web_distiller::DistillerPage> page =
      lazy_service->CreateDefaultDistillerPage(gfx::Size(800, 600));
  EXPECT_EQ(build_count(), 1);
  EXPECT_NE(page, nullptr);
}

TEST_F(LazyReaderModeServiceTest, ViewUrlDelegatesToBackingService) {
  LazyReaderModeService* lazy_service =
      LazyReaderModeService::Create(profile());
  ASSERT_NE(lazy_service, nullptr);

  ReaderModeContextKeyedService* backing_service =
      ReaderModeServiceFactory::GetForBrowserContext(profile());
  ASSERT_NE(backing_service, nullptr);
  EXPECT_EQ(build_count(), 1);

  const GURL article_url("https://example.test/lazy-cached-article");
  constexpr char kExpectedHtml[] = "<div>Cached via lazy service</div>";

  web_distiller::ArticleEntry entry;
  entry.entry_id = "lazy-entry";
  entry.pages.push_back(article_url);
  web_distiller::DistilledArticleProto article;
  web_distiller::DistilledPageProto* page = article.add_pages();
  page->set_url(article_url.spec());
  page->set_html(kExpectedHtml);
  static_cast<web_distiller::InMemoryContentStore*>(
      backing_service->GetContentStoreForTesting())
      ->InjectContent(entry, article);

  // ViewUrl serves from the backing service's cache.
  RecordingViewRequestDelegate cached_delegate;
  std::unique_ptr<web_distiller::ViewerHandle> cached_handle =
      lazy_service->ViewUrl(
          &cached_delegate,
          lazy_service->CreateDefaultDistillerPage(gfx::Size(800, 600)),
          article_url);
  ASSERT_NE(cached_handle, nullptr);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return cached_delegate.ready_count() > 0; }));
  EXPECT_EQ(cached_delegate.ready_count(), 1);
  EXPECT_EQ(cached_delegate.received_html(), kExpectedHtml);
  cached_handle.reset();
  EXPECT_FALSE(backing_service->HasTaskTrackerForTesting(article_url));

  // ViewUrlIgnoreCache bypasses the cache and starts an in-flight TaskTracker
  // that stays pending even after posted UI tasks flush (ruling out a cache hit
  // via ViewUrl), and is cancelled when the returned ViewerHandle is reset.
  RecordingViewRequestDelegate uncached_delegate;
  std::unique_ptr<web_distiller::ViewerHandle> uncached_handle =
      lazy_service->ViewUrlIgnoreCache(
          &uncached_delegate,
          lazy_service->CreateDefaultDistillerPage(gfx::Size(800, 600)),
          article_url);
  ASSERT_NE(uncached_handle, nullptr);
  FlushPendingUiTasks();
  EXPECT_TRUE(backing_service->HasTaskTrackerForTesting(article_url));
  EXPECT_EQ(uncached_delegate.ready_count(), 0);
  EXPECT_TRUE(uncached_delegate.received_html().empty());

  uncached_handle.reset();
  EXPECT_FALSE(backing_service->HasTaskTrackerForTesting(article_url));
  FlushPendingUiTasks();
  EXPECT_EQ(build_count(), 1);
}

TEST_F(LazyReaderModeServiceTest,
       CreateDefaultDistillerPageWithHandleDelegates) {
  LazyReaderModeService* lazy_service =
      LazyReaderModeService::Create(profile());
  ASSERT_NE(lazy_service, nullptr);
  EXPECT_EQ(build_count(), 0);

  auto handle = std::make_unique<web_distiller::SourcePageHandleWebContents>(
      web_contents(), /*owned=*/false);
  std::unique_ptr<web_distiller::DistillerPage> page =
      lazy_service->CreateDefaultDistillerPageWithHandle(std::move(handle));
  EXPECT_EQ(build_count(), 1);
  EXPECT_NE(page, nullptr);
}

}  // namespace reader_mode
