// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/reader_mode/reader_mode_service_factory.h"

#include <memory>
#include <string>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/ref_counted_memory.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/reader_mode/tab_utils.h"
#include "chrome/browser/ui/zoom/chrome_zoom_level_prefs.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_profile.h"
#include "components/web_distiller/content/browser/distiller_javascript_utils.h"
#include "components/web_distiller/content/browser/web_distiller_viewer_source.h"
#include "components/web_distiller/core/article_entry.h"
#include "components/web_distiller/core/distilled_content_store.h"
#include "components/web_distiller/core/distilled_page_prefs.h"
#include "components/web_distiller/core/mojom/distilled_page_prefs.mojom.h"
#include "components/web_distiller/core/proto/distilled_article.pb.h"
#include "components/web_distiller/core/url_constants.h"
#include "components/web_distiller/core/url_utils.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "url/gurl.h"

namespace reader_mode {

namespace {

class NullZoomTestingProfile : public TestingProfile {
 public:
  ChromeZoomLevelPrefs* GetZoomLevelPrefs() override { return nullptr; }
};

web_distiller::ArticleEntry CreateTestEntry(const std::string& entry_id,
                                            const GURL& page_url) {
  web_distiller::ArticleEntry entry;
  entry.entry_id = entry_id;
  entry.pages.push_back(page_url);
  return entry;
}

web_distiller::DistilledArticleProto CreateTestArticle(const GURL& page_url) {
  web_distiller::DistilledArticleProto article;
  web_distiller::DistilledPageProto* page = article.add_pages();
  page->set_url(page_url.spec());
  page->set_html("<div>Distilled article body</div>");
  return article;
}

void EnsureDistillerJavaScriptWorldId() {
  if (!web_distiller::DistillerJavaScriptWorldIdIsSet()) {
    web_distiller::SetDistillerJavaScriptWorldId(
        ISOLATED_WORLD_ID_CHROME_INTERNAL);
  }
}

}  // namespace

class ReaderModeServiceFactoryTest : public ChromeRenderViewHostTestHarness {
 protected:
  // Drains all tasks (including `DeleteSoon` deletions) already posted to the
  // UI thread, in FIFO order.
  void FlushPendingUiTasks() {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, task_environment()->QuitClosure());
    task_environment()->RunUntilQuit();
  }
};

TEST_F(ReaderModeServiceFactoryTest, IsolatesRegularAndIncognitoOtrProfiles) {
  TestingProfile regular_profile;
  Profile* incognito_profile =
      regular_profile.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_NE(incognito_profile, nullptr);

  ReaderModeContextKeyedService* regular_service =
      ReaderModeServiceFactory::GetForBrowserContext(&regular_profile);
  ReaderModeContextKeyedService* incognito_service =
      ReaderModeServiceFactory::GetForBrowserContext(incognito_profile);

  ASSERT_NE(regular_service, nullptr);
  ASSERT_NE(incognito_service, nullptr);
  EXPECT_NE(regular_service, incognito_service);

  // Content stores must be isolated so Incognito distilled articles never
  // populate the regular profile's in-memory cache.
  web_distiller::DistilledContentStore* regular_store =
      regular_service->GetContentStoreForTesting();
  web_distiller::DistilledContentStore* incognito_store =
      incognito_service->GetContentStoreForTesting();
  ASSERT_NE(regular_store, nullptr);
  ASSERT_NE(incognito_store, nullptr);
  EXPECT_NE(regular_store, incognito_store);

  const GURL article_url("https://example.test/incognito-article");
  const web_distiller::ArticleEntry entry =
      CreateTestEntry("incognito-entry", article_url);
  base::test::TestFuture<bool> save_future;
  incognito_store->SaveContent(entry, CreateTestArticle(article_url),
                               save_future.GetCallback());
  EXPECT_TRUE(save_future.Get());

  base::test::TestFuture<bool,
                         std::unique_ptr<web_distiller::DistilledArticleProto>>
      regular_load_future;
  regular_store->LoadContent(entry, regular_load_future.GetCallback());
  EXPECT_FALSE(regular_load_future.Get<0>());

  // DistilledPagePrefs must be isolated so OTR pref changes stay in the OTR
  // overlay without mutating the regular profile's prefs.
  web_distiller::DistilledPagePrefs* regular_prefs =
      regular_service->GetDistilledPagePrefs();
  web_distiller::DistilledPagePrefs* incognito_prefs =
      incognito_service->GetDistilledPagePrefs();
  ASSERT_NE(regular_prefs, nullptr);
  ASSERT_NE(incognito_prefs, nullptr);
  EXPECT_NE(regular_prefs, incognito_prefs);

  regular_prefs->SetUserPrefTheme(web_distiller::mojom::Theme::kSepia);
  incognito_prefs->SetUserPrefTheme(web_distiller::mojom::Theme::kDark);
  incognito_prefs->SetFontFamily(web_distiller::mojom::FontFamily::kMonospace);
  incognito_prefs->SetUserPrefFontScaling(1.5f);
  incognito_prefs->SetLinksEnabled(false);

  EXPECT_EQ(web_distiller::mojom::Theme::kSepia, regular_prefs->GetTheme());
  EXPECT_EQ(web_distiller::mojom::FontFamily::kSansSerif,
            regular_prefs->GetFontFamily());
  EXPECT_FLOAT_EQ(1.0f, regular_prefs->GetFontScaling());
  EXPECT_TRUE(regular_prefs->GetLinksEnabled());
}

TEST_F(ReaderModeServiceFactoryTest, IsolatesGuestOtrProfile) {
  TestingProfile::Builder guest_builder;
  guest_builder.SetGuestSession();
  std::unique_ptr<TestingProfile> guest_parent = guest_builder.Build();
  Profile* guest_otr =
      guest_parent->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_NE(guest_otr, nullptr);

  ReaderModeContextKeyedService* guest_parent_service =
      ReaderModeServiceFactory::GetForBrowserContext(guest_parent.get());
  ReaderModeContextKeyedService* guest_otr_service =
      ReaderModeServiceFactory::GetForBrowserContext(guest_otr);

  ASSERT_NE(guest_parent_service, nullptr);
  ASSERT_NE(guest_otr_service, nullptr);
  EXPECT_NE(guest_parent_service, guest_otr_service);
  EXPECT_NE(guest_parent_service->GetContentStoreForTesting(),
            guest_otr_service->GetContentStoreForTesting());
  EXPECT_NE(guest_parent_service->GetDistilledPagePrefs(),
            guest_otr_service->GetDistilledPagePrefs());

  guest_otr_service->GetDistilledPagePrefs()->SetUserPrefTheme(
      web_distiller::mojom::Theme::kDark);
  EXPECT_EQ(web_distiller::mojom::Theme::kLight,
            guest_parent_service->GetDistilledPagePrefs()->GetTheme());
}

// Default-zoom updates on the regular profile reach both services' zoom
// subscriptions, and destroying the OTR profile unregisters its subscription.
// Only Android derives the default distilled font scale from the default page
// zoom (see `DistilledPagePrefs::GetFontScaling()`), so the propagation asserts
// are Android-only. The OTR teardown part runs on every platform.
TEST_F(ReaderModeServiceFactoryTest,
       DefaultZoomUpdatesReachOtrAndSurviveOtrDestruction) {
  TestingProfile regular_profile;
  Profile* incognito_profile =
      regular_profile.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_NE(incognito_profile, nullptr);
  ASSERT_NE(regular_profile.GetZoomLevelPrefs(), nullptr);

  ReaderModeContextKeyedService* regular_service =
      ReaderModeServiceFactory::GetForBrowserContext(&regular_profile);
  ReaderModeContextKeyedService* incognito_service =
      ReaderModeServiceFactory::GetForBrowserContext(incognito_profile);
  ASSERT_NE(regular_service, nullptr);
  ASSERT_NE(incognito_service, nullptr);
  EXPECT_NE(regular_service, incognito_service);

  regular_profile.GetZoomLevelPrefs()->SetDefaultZoomLevelPref(
      blink::ZoomFactorToZoomLevel(1.5));
#if BUILDFLAG(IS_ANDROID)
  EXPECT_FLOAT_EQ(1.5f,
                  regular_service->GetDistilledPagePrefs()->GetFontScaling());
  EXPECT_FLOAT_EQ(1.5f,
                  incognito_service->GetDistilledPagePrefs()->GetFontScaling());
#endif  // BUILDFLAG(IS_ANDROID)

  // Destroying the OTR profile must unregister its zoom subscription so
  // subsequent parent default-zoom updates do not dereference freed OTR memory.
  regular_profile.DestroyOffTheRecordProfile(incognito_profile);
  regular_profile.GetZoomLevelPrefs()->SetDefaultZoomLevelPref(
      blink::ZoomFactorToZoomLevel(2.0));
#if BUILDFLAG(IS_ANDROID)
  EXPECT_FLOAT_EQ(2.0f,
                  regular_service->GetDistilledPagePrefs()->GetFontScaling());
#endif  // BUILDFLAG(IS_ANDROID)
}

TEST_F(ReaderModeServiceFactoryTest, HandlesNullZoomLevelPrefs) {
  NullZoomTestingProfile null_zoom_profile;
  ASSERT_EQ(null_zoom_profile.GetZoomLevelPrefs(), nullptr);

  ReaderModeContextKeyedService* regular_service =
      ReaderModeServiceFactory::GetForBrowserContext(&null_zoom_profile);
  ASSERT_NE(regular_service, nullptr);
  EXPECT_FLOAT_EQ(1.0f,
                  regular_service->GetDistilledPagePrefs()->GetFontScaling());

  Profile* otr_profile =
      null_zoom_profile.GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_NE(otr_profile, nullptr);
  ReaderModeContextKeyedService* otr_service =
      ReaderModeServiceFactory::GetForBrowserContext(otr_profile);
  ASSERT_NE(otr_service, nullptr);
  EXPECT_NE(regular_service, otr_service);
  EXPECT_FLOAT_EQ(1.0f, otr_service->GetDistilledPagePrefs()->GetFontScaling());
}

TEST_F(ReaderModeServiceFactoryTest,
       OtrTeardownCancelsViewerSourceAndOwnedDistillerPageWithoutUaf) {
  EnsureDistillerJavaScriptWorldId();

  Profile* incognito_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_NE(incognito_profile, nullptr);
  ReaderModeContextKeyedService* incognito_service =
      ReaderModeServiceFactory::GetForBrowserContext(incognito_profile);
  ASSERT_NE(incognito_service, nullptr);

  {
    web_distiller::WebDistillerViewerSource viewer_source(incognito_service);

    // 1. Commit a cached chrome-distiller:// viewer tab where OnArticleReady
    // completes and resets viewer_handle_ while RequestViewerHandle stays alive
    // observing OTR DistilledPagePrefs for the lifetime of the document.
    const GURL cached_article_url("https://example.test/otr-cached-article");
    static_cast<web_distiller::InMemoryContentStore*>(
        incognito_service->GetContentStoreForTesting())
        ->InjectContent(CreateTestEntry("otr-cached-entry", cached_article_url),
                        CreateTestArticle(cached_article_url));
    const GURL cached_viewer_url =
        web_distiller::url_utils::GetDistillerViewUrlFromUrl(
            web_distiller::kWebDistillerScheme, cached_article_url,
            "Cached Title");
    std::unique_ptr<content::WebContents> completed_viewer_contents =
        content::WebContentsTester::CreateTestWebContents(incognito_profile,
                                                          nullptr);
    auto cached_sim = content::NavigationSimulator::CreateBrowserInitiated(
        cached_viewer_url, completed_viewer_contents.get());
    cached_sim->Start();
    base::test::TestFuture<scoped_refptr<base::RefCountedMemory>>
        cached_response;
    viewer_source.StartDataRequest(
        cached_viewer_url,
        base::BindRepeating([](content::WebContents* wc) { return wc; },
                            completed_viewer_contents.get()),
        cached_response.GetCallback());
    ASSERT_NE(cached_response.Get(), nullptr);
    cached_sim->Commit();
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return !incognito_service->HasTaskTrackerForTesting(cached_article_url);
    }));

    // 2. Commit an uncached chrome-distiller:// viewer tab that spawns an
    // in-flight TaskTracker, DistillerImpl, and owned never-composited
    // WebContents.
    const GURL inflight_article_url(
        "https://example.test/otr-inflight-article");
    const GURL inflight_viewer_url =
        web_distiller::url_utils::GetDistillerViewUrlFromUrl(
            web_distiller::kWebDistillerScheme, inflight_article_url,
            "Inflight Title");
    std::unique_ptr<content::WebContents> inflight_viewer_contents =
        content::WebContentsTester::CreateTestWebContents(incognito_profile,
                                                          nullptr);
    auto inflight_sim = content::NavigationSimulator::CreateBrowserInitiated(
        inflight_viewer_url, inflight_viewer_contents.get());
    inflight_sim->Start();
    base::test::TestFuture<scoped_refptr<base::RefCountedMemory>>
        inflight_response;
    viewer_source.StartDataRequest(
        inflight_viewer_url,
        base::BindRepeating([](content::WebContents* wc) { return wc; },
                            inflight_viewer_contents.get()),
        inflight_response.GetCallback());
    ASSERT_NE(inflight_response.Get(), nullptr);
    inflight_sim->Commit();
    EXPECT_TRUE(
        incognito_service->HasTaskTrackerForTesting(inflight_article_url));

    // 3. Synchronously close the OTR tabs before destroying the OTR profile and
    // before DeleteSoon tasks execute, matching ProfileDestroyer when zero
    // RenderProcessHosts remain.
    completed_viewer_contents.reset();
    inflight_viewer_contents.reset();
    EXPECT_FALSE(
        incognito_service->HasTaskTrackerForTesting(inflight_article_url));
  }

  profile()->DestroyOffTheRecordProfile(incognito_profile);
  FlushPendingUiTasks();
}

TEST_F(ReaderModeServiceFactoryTest,
       OtrTeardownCancelsInFlightTabDistillationWithoutUaf) {
  EnsureDistillerJavaScriptWorldId();

  Profile* incognito_profile =
      profile()->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ASSERT_NE(incognito_profile, nullptr);
  ReaderModeContextKeyedService* incognito_service =
      ReaderModeServiceFactory::GetForBrowserContext(incognito_profile);
  ASSERT_NE(incognito_service, nullptr);

  const GURL url_1("https://example.test/otr-tab-1");
  std::unique_ptr<content::WebContents> distill_page_contents =
      content::WebContentsTester::CreateTestWebContents(incognito_profile,
                                                        nullptr);
  content::WebContentsTester::For(distill_page_contents.get())
      ->NavigateAndCommit(url_1);
  DistillCurrentPage(distill_page_contents.get());
  EXPECT_TRUE(incognito_service->HasTaskTrackerForTesting(url_1));

  const GURL url_2("https://example.test/otr-tab-2");
  std::unique_ptr<content::WebContents> distill_and_view_contents =
      content::WebContentsTester::CreateTestWebContents(incognito_profile,
                                                        nullptr);
  content::WebContentsTester::For(distill_and_view_contents.get())
      ->NavigateAndCommit(url_2);
  base::test::TestFuture<bool> distill_future;
  DistillCurrentPageAndViewIfSuccessful(distill_and_view_contents.get(),
                                        distill_future.GetCallback());
  EXPECT_TRUE(incognito_service->HasTaskTrackerForTesting(url_2));

  // Synchronously destroy both OTR tabs and immediately tear down the OTR
  // profile before queued DeleteSoon tasks run.
  distill_page_contents.reset();
  distill_and_view_contents.reset();
  EXPECT_FALSE(distill_future.Get());
  EXPECT_FALSE(incognito_service->HasTaskTrackerForTesting(url_1));
  EXPECT_FALSE(incognito_service->HasTaskTrackerForTesting(url_2));

  profile()->DestroyOffTheRecordProfile(incognito_profile);
  FlushPendingUiTasks();
}

}  // namespace reader_mode
