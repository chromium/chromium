// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/command_line.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/strings/string_util.h"
#include "base/synchronization/lock.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/thread_annotations.h"
#include "build/build_config.h"
#include "chrome/browser/content_index/content_index_provider_impl.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/offline_items_collection/core/offline_content_provider.h"
#include "components/offline_items_collection/core/offline_item.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_navigation_observer.h"
#include "net/base/url_util.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/service_worker/service_worker_status_code.h"
#include "third_party/re2/src/re2/re2.h"
#include "url/gurl.h"
#include "url/origin.h"

using offline_items_collection::ContentId;
using offline_items_collection::OfflineContentProvider;
using offline_items_collection::OfflineItem;
using offline_items_collection::OfflineItemVisuals;

namespace {

std::string GetDescriptionIdFromOfflineItemKey(const std::string& id) {
  std::string description_id;
  bool result =
      re2::RE2::FullMatch(id, re2::RE2("\\d+#[^#]+#(.*)"), &description_id);
  EXPECT_TRUE(result);
  return description_id;
}

class ContentIndexTest : public InProcessBrowserTest,
                         public OfflineContentProvider::Observer {
 public:
  ContentIndexTest() = default;
  ~ContentIndexTest() override = default;

  void SetUpOnMainThread() override {
    https_server_ = std::make_unique<net::EmbeddedTestServer>(
        net::EmbeddedTestServer::TYPE_HTTPS);
    https_server_->ServeFilesFromSourceDirectory("chrome/test/data");
    ASSERT_TRUE(https_server_->Start());

    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), https_server_->GetURL("/content_index/content_index.html")));

    RunScript("RegisterServiceWorker()");

    auto* provider = browser()->GetProfile()->GetContentIndexProvider();
    DCHECK(provider);
    provider_ = static_cast<ContentIndexProviderImpl*>(provider);
    provider_->AddObserver(this);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(
        switches::kEnableExperimentalWebPlatformFeatures);
  }

  // OfflineContentProvider::Observer implementation:
  void OnItemsAdded(const std::vector<OfflineItem>& items) override {
    ASSERT_EQ(items.size(), 1u);
    offline_items_[GetDescriptionIdFromOfflineItemKey(items[0].id.id)] =
        items[0];
  }

  void OnItemRemoved(const ContentId& id) override {
    offline_items_.erase(GetDescriptionIdFromOfflineItemKey(id.id));
  }

  void OnItemUpdated(const OfflineItem& item,
                     const std::optional<offline_items_collection::UpdateDelta>&
                         update_delta) override {
    NOTREACHED();
  }

  void OnContentProviderGoingDown() override {
    // Clear the cached pointer to avoid a dangling pointer error later.
    provider_ = nullptr;
  }

  std::optional<OfflineItem> GetItem(const ContentId& id) {
    std::optional<OfflineItem> out_item;
    base::RunLoop run_loop;
    provider_->GetItemById(id, base::BindLambdaForTesting(
                                   [&](const std::optional<OfflineItem>& item) {
                                     out_item = item;
                                     run_loop.Quit();
                                   }));
    run_loop.Run();
    return out_item;
  }

  std::vector<OfflineItem> GetAllItems() {
    std::vector<OfflineItem> out_items;
    base::RunLoop run_loop;
    provider_->GetAllItems(
        base::BindLambdaForTesting([&](const std::vector<OfflineItem>& items) {
          out_items = items;
          run_loop.Quit();
        }));
    run_loop.Run();
    return out_items;
  }

  std::map<std::string, OfflineItem>& offline_items() { return offline_items_; }
  ContentIndexProviderImpl* provider() { return provider_; }

  std::string RunScript(const std::string& script) {
    std::string result =
        content::EvalJs(browser()
                            ->tab_strip_model()
                            ->GetActiveWebContents()
                            ->GetPrimaryMainFrame(),
                        "WrapFunction(async () => " + script + ")")
            .ExtractString();
    EXPECT_TRUE(base::StartsWith(result, "ok - ", base::CompareCase::SENSITIVE))
        << "Unexpected result: " << result;

    return result.substr(5);  // Ignore the leading "ok - ".
  }

 private:
  std::map<std::string, OfflineItem> offline_items_;
  raw_ptr<ContentIndexProviderImpl> provider_;
  std::unique_ptr<net::EmbeddedTestServer> https_server_;
};

IN_PROC_BROWSER_TEST_F(ContentIndexTest, OfflineItemObserversReceiveEvents) {
  RunScript("AddContent('my-id-1')");
  RunScript("AddContent('my-id-2')");
  base::RunLoop().RunUntilIdle();  // Wait for the provider to get the content.

  EXPECT_EQ(offline_items().size(), 2u);
  ASSERT_TRUE(offline_items().count("my-id-1"));
  EXPECT_TRUE(offline_items().count("my-id-2"));
  EXPECT_EQ(RunScript("GetIds()"), "my-id-1,my-id-2");
  EXPECT_EQ(GetAllItems().size(), 2u);

  std::string description1 = offline_items().at("my-id-1").description;
  RunScript("AddContent('my-id-1')");     // update
  RunScript("DeleteContent('my-id-2')");  // delete
  base::RunLoop().RunUntilIdle();  // Wait for the provider to get the content.

  EXPECT_EQ(offline_items().size(), 1u);
  ASSERT_TRUE(offline_items().count("my-id-1"));
  EXPECT_FALSE(offline_items().count("my-id-2"));

  // Expect the description to have been updated.
  EXPECT_NE(description1, offline_items().at("my-id-1").description);
}

IN_PROC_BROWSER_TEST_F(ContentIndexTest, OfflineItemIframe) {
  RunScript("AddContentForFrame('my-id-frame')");
  base::RunLoop().RunUntilIdle();

  // Not a top-level context, provider should ignore the entry.
  EXPECT_TRUE(offline_items().empty());

  // We should still be able to use the Content Index API against it though.
  EXPECT_EQ("my-id-frame", RunScript("GetIdsForFrame()"));
}

IN_PROC_BROWSER_TEST_F(ContentIndexTest, ContextAPI) {
  EXPECT_TRUE(GetAllItems().empty());

  RunScript("AddContent('my-id')");
  base::RunLoop().RunUntilIdle();  // Wait for the provider to get the content.
  {
    const auto& observed_item = offline_items().at("my-id");
    auto items = GetAllItems();
    ASSERT_EQ(items.size(), 1u);
    EXPECT_EQ(observed_item, items[0]);

    auto item = GetItem(observed_item.id);
    ASSERT_TRUE(item);
    EXPECT_EQ(*item, observed_item);
  }

  // Overwrite the existing entry.
  RunScript("AddContent('my-id')");
  base::RunLoop().RunUntilIdle();  // Wait for the provider to get the content.
  EXPECT_EQ(GetAllItems().size(), 1u);

  // Delete the registration.
  {
    ContentId id = offline_items().at("my-id").id;
    RunScript("DeleteContent('my-id')");
    EXPECT_TRUE(GetAllItems().empty());
    EXPECT_FALSE(GetItem(id));
  }
}

IN_PROC_BROWSER_TEST_F(ContentIndexTest, GetVisuals) {
  provider()->SetIconSizesForTesting({{92, 92}});
  RunScript("AddContent('my-id')");
  base::RunLoop().RunUntilIdle();  // Wait for the provider to get the content.

  base::RunLoop run_loop;
  SkBitmap icon;
  provider()->GetVisualsForItem(
      offline_items().at("my-id").id,
      OfflineContentProvider::GetVisualsOptions(),
      base::BindLambdaForTesting(
          [&](const ContentId& id,
              std::unique_ptr<OfflineItemVisuals> visuals) {
            ASSERT_EQ(offline_items().at("my-id").id, id);
            ASSERT_TRUE(visuals);
            icon = visuals->icon.AsBitmap();
            run_loop.Quit();
          }));
  run_loop.Run();

  EXPECT_FALSE(icon.isNull());
}

IN_PROC_BROWSER_TEST_F(ContentIndexTest, LaunchUrl) {
  RunScript("AddContent('my-id')");
  base::RunLoop().RunUntilIdle();  // Wait for the provider to get the content.

  EXPECT_EQ(browser()->tab_strip_model()->count(), 1);
  GURL current_url =
      browser()->tab_strip_model()->GetActiveWebContents()->GetVisibleURL();
  EXPECT_TRUE(base::EndsWith(current_url.spec(),
                             "/content_index/content_index.html",
                             base::CompareCase::SENSITIVE));

  ui_test_utils::TabAddedWaiter tab_added_waiter(browser());
  provider()->OpenItem(
      offline_items_collection::OpenParams(
          offline_items_collection::LaunchLocation::DOWNLOAD_HOME),
      offline_items().at("my-id").id);

  // Wait for the page to open.
  tab_added_waiter.Wait();
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(browser()->tab_strip_model()->count(), 2);
  current_url =
      browser()->tab_strip_model()->GetActiveWebContents()->GetVisibleURL();
  EXPECT_TRUE(base::EndsWith(current_url.spec(),
                             "/content_index/content_index.html?launch",
                             base::CompareCase::SENSITIVE));
}

IN_PROC_BROWSER_TEST_F(ContentIndexTest, UserDeletedEntryDispatchesEvent) {
  RunScript("AddContent('my-id')");
  base::RunLoop().RunUntilIdle();  // Wait for the provider to get the content.

  provider()->RemoveItem(offline_items().at("my-id").id);
  EXPECT_EQ(RunScript("waitForMessageFromServiceWorker()"), "my-id");
  EXPECT_TRUE(GetAllItems().empty());
}

// TODO(crbug.com/40691072): flaky.
IN_PROC_BROWSER_TEST_F(ContentIndexTest, DISABLED_MetricsCollected) {
  // Record that two articles were added.
  {
    base::HistogramTester histogram_tester;
    ukm::TestAutoSetUkmRecorder ukm_recorder;

    {
      base::RunLoop run_loop;
      ukm_recorder.SetOnAddEntryCallback(
          ukm::builders::ContentIndex_Added::kEntryName,
          run_loop.QuitClosure());
      RunScript("AddContent('my-id-1')");
      run_loop.Run();
    }
    {
      base::RunLoop run_loop;
      ukm_recorder.SetOnAddEntryCallback(
          ukm::builders::ContentIndex_Added::kEntryName,
          run_loop.QuitClosure());
      RunScript("AddContent('my-id-2')");
      run_loop.Run();
    }

    EXPECT_EQ(
        ukm_recorder
            .GetEntriesByName(ukm::builders::ContentIndex_Added::kEntryName)
            .size(),
        2u);
  }

  // User deletion will dispatch an event.
  {
    ukm::TestAutoSetUkmRecorder ukm_recorder;

    base::RunLoop run_loop;
    ukm_recorder.SetOnAddEntryCallback(
        ukm::builders::ContentIndex_DeletedByUser::kEntryName,
        run_loop.QuitClosure());
    provider()->RemoveItem(offline_items().at("my-id-1").id);
    EXPECT_EQ(RunScript("waitForMessageFromServiceWorker()"), "my-id-1");
    run_loop.Run();
    EXPECT_EQ(ukm_recorder
                  .GetEntriesByName(
                      ukm::builders::ContentIndex_DeletedByUser::kEntryName)
                  .size(),
              1u);
  }

  // Opening an article is recorded.
  {
    base::HistogramTester histogram_tester;
    ukm::TestAutoSetUkmRecorder ukm_recorder;

    ui_test_utils::TabAddedWaiter tab_added_waiter(browser());
    provider()->OpenItem(
        offline_items_collection::OpenParams(
            offline_items_collection::LaunchLocation::DOWNLOAD_HOME),
        offline_items().at("my-id-2").id);

    // Wait for the page to open.
    tab_added_waiter.Wait();

    EXPECT_EQ(
        ukm_recorder
            .GetEntriesByName(ukm::builders::ContentIndex_Opened::kEntryName)
            .size(),
        1u);
  }
}

class ContentIndexInitiatorOriginTest
    : public InProcessBrowserTest,
      public OfflineContentProvider::Observer {
 public:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    command_line->AppendSwitch(
        switches::kEnableExperimentalWebPlatformFeatures);
  }

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    auto* provider = browser()->GetProfile()->GetContentIndexProvider();
    ASSERT_TRUE(provider);
    provider_ = static_cast<ContentIndexProviderImpl*>(provider);
    provider_->AddObserver(this);
  }

  void TearDownOnMainThread() override {
    if (provider_) {
      provider_->RemoveObserver(this);
      provider_ = nullptr;
    }
    InProcessBrowserTest::TearDownOnMainThread();
  }

  // OfflineContentProvider::Observer implementation:
  void OnItemsAdded(const std::vector<OfflineItem>& items) override {
    for (const auto& item : items) {
      offline_items_[GetDescriptionIdFromOfflineItemKey(item.id.id)] = item;
    }
    if (item_added_callback_) {
      std::move(item_added_callback_).Run();
    }
  }

  void OnItemRemoved(const ContentId& id) override {
    offline_items_.erase(GetDescriptionIdFromOfflineItemKey(id.id));
  }

  void OnItemUpdated(const OfflineItem& item,
                     const std::optional<offline_items_collection::UpdateDelta>&
                         update_delta) override {
    NOTREACHED();
  }

  void OnContentProviderGoingDown() override {
    // Clear the cached pointer to avoid a dangling pointer error later.
    provider_ = nullptr;
  }

 protected:
  struct RecordedHeaders {
    std::string cookie;
    std::optional<std::string> referer;
    std::string sec_fetch_site;
    std::string sec_fetch_user;
  };

  struct RequestRecorder {
    void Record(const std::string& key,
                const net::test_server::HttpRequest& request) {
      RecordedHeaders entry;
      if (auto it = request.headers.find("Cookie");
          it != request.headers.end()) {
        entry.cookie = it->second;
      }
      if (auto it = request.headers.find("Referer");
          it != request.headers.end()) {
        entry.referer = it->second;
      }
      if (auto it = request.headers.find("Sec-Fetch-Site");
          it != request.headers.end()) {
        entry.sec_fetch_site = it->second;
      }
      if (auto it = request.headers.find("Sec-Fetch-User");
          it != request.headers.end()) {
        entry.sec_fetch_user = it->second;
      }
      base::AutoLock auto_lock(lock);
      headers[key] = std::move(entry);
    }

    std::optional<RecordedHeaders> Get(const std::string& key) {
      base::AutoLock auto_lock(lock);
      auto it = headers.find(key);
      if (it == headers.end()) {
        return std::nullopt;
      }
      return it->second;
    }

    base::Lock lock;
    std::map<std::string, RecordedHeaders> headers GUARDED_BY(lock);
  };

  static bool MatchesHost(const net::test_server::HttpRequest& request,
                          std::string_view expected_host_and_port) {
    auto it = request.headers.find("Host");
    return it != request.headers.end() &&
           base::EqualsCaseInsensitiveASCII(it->second, expected_host_and_port);
  }

  // Registers handlers serving `/page.html`, `/sw.js`, and `/launch` on
  // `origin_a`. When `redirect_target` is provided, `/launch` responds with a
  // 302 redirect to it and `redirect_target`'s host and path serve a 200 OK
  // target page. The caller must keep `recorder` alive until the server stops
  // accepting connections (i.e., declare `EmbeddedTestServerHandle` after
  // `server` and `recorder`).
  static void RegisterRequestHandlers(net::EmbeddedTestServer& server,
                                      RequestRecorder& recorder,
                                      const GURL& origin_a,
                                      std::optional<GURL> redirect_target) {
    const std::string host_a = net::GetHostAndPort(origin_a);
    const std::string redirect_host =
        redirect_target ? net::GetHostAndPort(*redirect_target) : std::string();
    server.RegisterRequestHandler(base::BindLambdaForTesting(
        [&recorder, host_a, redirect_target = std::move(redirect_target),
         redirect_host](const net::test_server::HttpRequest& request)
            -> std::unique_ptr<net::test_server::HttpResponse> {
          auto make_response = [](net::HttpStatusCode code,
                                  std::string_view content_type,
                                  std::string_view content = {}) {
            auto response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            response->set_code(code);
            response->set_content_type(content_type);
            if (!content.empty()) {
              response->set_content(content);
            }
            return response;
          };

          if (request.relative_url == "/page.html" &&
              MatchesHost(request, host_a)) {
            return make_response(
                net::HTTP_OK, "text/html; charset=utf-8",
                "<!DOCTYPE html><body>content index page</body>");
          }
          if (request.relative_url == "/sw.js" &&
              MatchesHost(request, host_a)) {
            return make_response(net::HTTP_OK,
                                 "application/javascript; charset=utf-8",
                                 "self.addEventListener('install', e => "
                                 "e.waitUntil(skipWaiting()));"
                                 "self.addEventListener('activate', e => "
                                 "e.waitUntil(clients.claim()));");
          }
          if (request.relative_url == "/launch" &&
              MatchesHost(request, host_a)) {
            recorder.Record("a_launch", request);
            if (redirect_target) {
              auto response =
                  make_response(net::HTTP_FOUND, "text/html; charset=utf-8");
              response->AddCustomHeader("Location", redirect_target->spec());
              return response;
            }
            return make_response(net::HTTP_OK, "text/html; charset=utf-8",
                                 "<!DOCTYPE html><body>direct page</body>");
          }
          if (redirect_target &&
              request.relative_url == redirect_target->path() &&
              MatchesHost(request, redirect_host)) {
            recorder.Record("b_target", request);
            return make_response(net::HTTP_OK, "text/html; charset=utf-8",
                                 "<!DOCTYPE html><body>target page</body>");
          }
          return nullptr;
        }));
  }

  ContentId WaitForOfflineItem(const std::string& description_id) {
    while (!offline_items_.contains(description_id)) {
      base::RunLoop run_loop;
      item_added_callback_ = run_loop.QuitClosure();
      run_loop.Run();
    }
    return offline_items_.at(description_id).id;
  }

  void RegisterAndOpenEntry(const GURL& origin_a,
                            const GURL& page_a,
                            const GURL& expected_target_url) {
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), page_a));
    ASSERT_EQ("ok", content::EvalJs(browser()
                                        ->tab_strip_model()
                                        ->GetActiveWebContents()
                                        ->GetPrimaryMainFrame(),
                                    R"(
      (async () => {
        await navigator.serviceWorker.register('/sw.js');
        const registration = await navigator.serviceWorker.ready;
        await registration.index.add({
          id: 'entry-1',
          title: 'title',
          description: 'description',
          category: 'article',
          icons: [],
          url: '/launch',
        });
        return 'ok';
      })()
    )"));

    const ContentId item_id = WaitForOfflineItem("entry-1");

    content::TestNavigationObserver nav_observer(expected_target_url);
    nav_observer.StartWatchingNewWebContents();

    provider_->OpenItem(
        offline_items_collection::OpenParams(
            offline_items_collection::LaunchLocation::DOWNLOAD_HOME),
        item_id);

    nav_observer.Wait();
    ASSERT_TRUE(nav_observer.last_navigation_succeeded());
    EXPECT_EQ(nav_observer.last_navigation_url(), expected_target_url);
    EXPECT_EQ(nav_observer.last_initiator_origin(),
              url::Origin::Create(origin_a));
  }

 private:
  std::map<std::string, OfflineItem> offline_items_;
  base::OnceClosure item_added_callback_;
  raw_ptr<ContentIndexProviderImpl> provider_ = nullptr;
};

// Verifies that opening a Content Index entry whose launch URL redirects
// cross-site attributes the navigation to the entry's origin, excluding the
// redirect target's SameSite=Strict cookies and sending
// `Sec-Fetch-Site: cross-site`.
IN_PROC_BROWSER_TEST_F(ContentIndexInitiatorOriginTest,
                       CrossSiteRedirectExcludesSameSiteStrictCookies) {
  RequestRecorder recorder;

  net::EmbeddedTestServer server(net::EmbeddedTestServer::TYPE_HTTPS);
  server.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
  ASSERT_TRUE(server.InitializeAndListen());

  const GURL origin_a = server.GetURL("a.test", "/");
  const GURL page_a = server.GetURL("a.test", "/page.html");
  const GURL target_b = server.GetURL("b.test", "/target");

  RegisterRequestHandlers(server, recorder, origin_a, target_b);
  // Destroy `server_handle` before `server` and `recorder` so no request
  // callback races with local destruction.
  net::test_server::EmbeddedTestServerHandle server_handle =
      server.StartAcceptingConnectionsAndReturnHandle();

  Profile* profile = browser()->GetProfile();
  ASSERT_TRUE(content::SetCookie(
      profile, origin_a, "strict_a=1; SameSite=Strict; Path=/; Secure"));
  ASSERT_TRUE(content::SetCookie(profile, origin_a,
                                 "lax_a=1; SameSite=Lax; Path=/; Secure"));
  ASSERT_TRUE(content::SetCookie(
      profile, target_b, "strict_b=1; SameSite=Strict; Path=/; Secure"));
  ASSERT_TRUE(content::SetCookie(profile, target_b,
                                 "lax_b=1; SameSite=Lax; Path=/; Secure"));

  ASSERT_NO_FATAL_FAILURE(RegisterAndOpenEntry(origin_a, page_a, target_b));

  std::optional<RecordedHeaders> a_launch = recorder.Get("a_launch");
  ASSERT_TRUE(a_launch.has_value());
  EXPECT_EQ(a_launch->referer, std::nullopt);
  EXPECT_EQ(a_launch->sec_fetch_site, "same-origin");
  EXPECT_EQ(a_launch->sec_fetch_user, "?1");
  EXPECT_THAT(a_launch->cookie, testing::HasSubstr("strict_a=1"));
  EXPECT_THAT(a_launch->cookie, testing::HasSubstr("lax_a=1"));

  std::optional<RecordedHeaders> b_target = recorder.Get("b_target");
  ASSERT_TRUE(b_target.has_value());
  EXPECT_EQ(b_target->referer, std::nullopt);
  EXPECT_EQ(b_target->sec_fetch_site, "cross-site");
  EXPECT_EQ(b_target->sec_fetch_user, "?1");
  EXPECT_THAT(b_target->cookie, testing::Not(testing::HasSubstr("strict_b=1")));
  EXPECT_THAT(b_target->cookie, testing::HasSubstr("lax_b=1"));
}

// Verifies that opening a Content Index entry without a cross-site redirect
// preserves the entry origin's SameSite=Strict cookies and sends
// `Sec-Fetch-Site: same-origin`.
IN_PROC_BROWSER_TEST_F(ContentIndexInitiatorOriginTest,
                       SameOriginNavigationPreservesSameSiteStrictCookies) {
  RequestRecorder recorder;

  net::EmbeddedTestServer server(net::EmbeddedTestServer::TYPE_HTTPS);
  server.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
  ASSERT_TRUE(server.InitializeAndListen());

  const GURL origin_a = server.GetURL("a.test", "/");
  const GURL page_a = server.GetURL("a.test", "/page.html");
  const GURL launch_a = server.GetURL("a.test", "/launch");

  RegisterRequestHandlers(server, recorder, origin_a, std::nullopt);
  // Destroy `server_handle` before `server` and `recorder` so no request
  // callback races with local destruction.
  net::test_server::EmbeddedTestServerHandle server_handle =
      server.StartAcceptingConnectionsAndReturnHandle();

  Profile* profile = browser()->GetProfile();
  ASSERT_TRUE(content::SetCookie(
      profile, origin_a, "strict_a=1; SameSite=Strict; Path=/; Secure"));
  ASSERT_TRUE(content::SetCookie(profile, origin_a,
                                 "lax_a=1; SameSite=Lax; Path=/; Secure"));

  ASSERT_NO_FATAL_FAILURE(RegisterAndOpenEntry(origin_a, page_a, launch_a));

  std::optional<RecordedHeaders> a_launch = recorder.Get("a_launch");
  ASSERT_TRUE(a_launch.has_value());
  EXPECT_EQ(a_launch->referer, std::nullopt);
  EXPECT_EQ(a_launch->sec_fetch_site, "same-origin");
  EXPECT_EQ(a_launch->sec_fetch_user, "?1");
  EXPECT_THAT(a_launch->cookie, testing::HasSubstr("strict_a=1"));
  EXPECT_THAT(a_launch->cookie, testing::HasSubstr("lax_a=1"));
}

}  // namespace
