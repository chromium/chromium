// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_network_warmer.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/command_line.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/synchronization/lock.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/test_timeouts.h"
#include "base/thread_annotations.h"
#include "base/timer/timer.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/base/features.h"
#include "net/base/schemeful_site.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/shared_dictionary/shared_dictionary_isolation_key.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/mojom/network_context.mojom.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/origin.h"

namespace glic {
namespace {

constexpr char kEntryHost[] = "a.test";
constexpr char kStaticHost[] = "b.test";
constexpr char kDictionaryBody[] =
    "A test dictionary payload for glic network warmer end to end tests.";

class GlicNetworkWarmerBrowserTest : public PlatformBrowserTest {
 public:
  GlicNetworkWarmerBrowserTest()
      : http_server_(net::EmbeddedTestServer::TYPE_HTTP),
        https_server_(net::EmbeddedTestServer::TYPE_HTTPS) {
    // EmbeddedTestServer's test CA is not a public known root; disable the
    // known-root-cert check so cross-site HTTPS (`a.test` -> `b.test`) can
    // exercise end-to-end Available-Dictionary emission.
    scoped_feature_list_.InitWithFeatures(
        {features::kGlicNoWebview, features::kGlicNetworkWarmup},
        {net::features::kCompressionDictionaryTransportRequireKnownRootCert});
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    PlatformBrowserTest::SetUpCommandLine(command_line);
    http_server_.RegisterRequestHandler(base::BindRepeating(
        &GlicNetworkWarmerBrowserTest::HandleRequest, base::Unretained(this)));
    ASSERT_TRUE(http_server_.InitializeAndListen());

    https_server_.SetCertHostnames({kEntryHost, kStaticHost});
    https_server_.RegisterRequestHandler(base::BindRepeating(
        &GlicNetworkWarmerBrowserTest::HandleRequest, base::Unretained(this)));
    ASSERT_TRUE(https_server_.InitializeAndListen());

    // Configure --glic-guest-url before browser startup threads spawn so tests
    // never mutate the process CommandLine concurrently.
    command_line->RemoveSwitch(::switches::kGlicGuestURL);
    command_line->AppendSwitchASCII(
        ::switches::kGlicGuestURL,
        https_server_.GetURL(kEntryHost, "/glic-dynamic").spec());
  }

  void SetUpOnMainThread() override {
    PlatformBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("*", "127.0.0.1");
    http_server_.StartAcceptingConnections();
    https_server_.StartAcceptingConnections();
  }

  void TearDownOnMainThread() override {
    if (https_server_.Started()) {
      ASSERT_TRUE(https_server_.ShutdownAndWaitUntilComplete());
    }
    if (http_server_.Started()) {
      ASSERT_TRUE(http_server_.ShutdownAndWaitUntilComplete());
    }
    PlatformBrowserTest::TearDownOnMainThread();
  }

 protected:
  void SetDynamicEntryReturnsLinks(bool returns_links) {
    base::AutoLock lock(lock_);
    dynamic_entry_returns_links_ = returns_links;
  }
  int GetHitCount(const std::string& path) {
    base::AutoLock lock(lock_);
    auto it = hit_counts_.find(path);
    return it == hit_counts_.end() ? 0 : it->second;
  }

  std::optional<std::string> GetLastHeader(const std::string& path,
                                           const std::string& header_lower) {
    base::AutoLock lock(lock_);
    auto it = recorded_headers_.find(path);
    if (it == recorded_headers_.end()) {
      return std::nullopt;
    }
    auto hit = it->second.find(header_lower);
    if (hit == it->second.end()) {
      return std::nullopt;
    }
    return hit->second;
  }

  // SharedDictionaryStorageOnDisk commits dictionary metadata asynchronously
  // after the response stream finishes; wait for it to appear in storage before
  // navigating using a single RunLoop to avoid nested message loops.
  bool WaitForSharedDictionaryCount(const GURL& entry_url,
                                    size_t expected_count) {
    struct Poller {
      Poller(network::mojom::NetworkContext* context,
             net::SharedDictionaryIsolationKey key,
             size_t expected_count,
             base::OnceClosure quit)
          : context(context),
            key(std::move(key)),
            expected_count(expected_count),
            quit(std::move(quit)) {}

      void Poll() {
        context->GetSharedDictionaryInfo(
            key, base::BindOnce(&Poller::OnInfo, weak_factory.GetWeakPtr()));
      }

      void OnInfo(std::vector<network::mojom::SharedDictionaryInfoPtr> infos) {
        if (infos.size() >= expected_count) {
          matched = true;
          if (quit) {
            std::move(quit).Run();
          }
          return;
        }
        base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
            FROM_HERE, base::BindOnce(&Poller::Poll, weak_factory.GetWeakPtr()),
            base::Milliseconds(25));
      }

      raw_ptr<network::mojom::NetworkContext> context;
      net::SharedDictionaryIsolationKey key;
      size_t expected_count;
      base::OnceClosure quit;
      bool matched = false;
      base::WeakPtrFactory<Poller> weak_factory{this};
    };

    const url::Origin origin = url::Origin::Create(entry_url);
    base::RunLoop run_loop;
    Poller poller(
        GetProfile()->GetDefaultStoragePartition()->GetNetworkContext(),
        net::SharedDictionaryIsolationKey(origin, net::SchemefulSite(origin)),
        expected_count, run_loop.QuitClosure());
    base::OneShotTimer timeout_timer;
    timeout_timer.Start(FROM_HERE, TestTimeouts::action_timeout(),
                        run_loop.QuitClosure());
    poller.Poll();
    run_loop.Run();
    return poller.matched;
  }

  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    const std::string path(request.GetURL().path());
    {
      base::AutoLock lock(lock_);
      hit_counts_[path]++;
      auto& map = recorded_headers_[path];
      for (const auto& [key, value] : request.headers) {
        map[base::ToLowerASCII(key)] = value;
      }
    }

    auto response = std::make_unique<net::test_server::BasicHttpResponse>();
    const GURL static_base = https_server_.GetURL(kStaticHost, "/");

    if (path == "/glic") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->AddCustomHeader("Cache-Control", "no-store");
      response->AddCustomHeader(
          "Link",
          base::StrCat({"<", static_base.Resolve("/static/app_v1.js").spec(),
                        ">; rel=preload; as=script; crossorigin"}));
      response->AddCustomHeader(
          "Link",
          base::StrCat({"<", static_base.Resolve("/static/nocors.js").spec(),
                        ">; rel=preload; as=script"}));
      response->AddCustomHeader(
          "Link",
          base::StrCat({"<", static_base.Resolve("/static/base.dict").spec(),
                        ">; rel=\"compression-dictionary\""}));
      response->set_content("");
      return response;
    }

    if (path == "/glic-fetch-dict") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->AddCustomHeader("Cache-Control", "no-store");
      // Emit as `rel=preload; as=fetch` WITHOUT explicit `crossorigin` to
      // verify GlicNetworkWarmer still fetches with CORS mode.
      response->AddCustomHeader(
          "Link",
          base::StrCat({"<", static_base.Resolve("/static/fetch.dict").spec(),
                        ">; rel=preload; as=fetch"}));
      response->set_content("");
      return response;
    }

    if (path == "/glic-cross-origin-redirect") {
      response->set_code(net::HTTP_FOUND);
      response->AddCustomHeader("Location",
                                static_base.Resolve("/login").spec());
      return response;
    }

    if (path == "/glic-same-origin-redirect") {
      response->set_code(net::HTTP_FOUND);
      response->AddCustomHeader("Location", "/u/1/glic");
      return response;
    }

    if (path == "/u/1/glic") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->AddCustomHeader("Cache-Control", "no-store");
      response->AddCustomHeader(
          "Link",
          base::StrCat({"<", static_base.Resolve("/static/app_v1.js").spec(),
                        ">; rel=preload; as=script; crossorigin"}));
      response->set_content("");
      return response;
    }

    if (path == "/glic-empty") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->AddCustomHeader("Cache-Control", "no-store");
      response->set_content("");
      return response;
    }

    if (path == "/glic-many") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->AddCustomHeader("Cache-Control", "no-store");
      for (size_t i = 0;
           i < GlicNetworkWarmupController::kMaxSubresourcesToWarm + 10; ++i) {
        response->AddCustomHeader(
            "Link",
            base::StrCat(
                {"<",
                 static_base
                     .Resolve(base::StrCat(
                         {"/static/item_", base::NumberToString(i), ".js"}))
                     .spec(),
                 ">; rel=preload; as=script; crossorigin"}));
      }
      response->set_content("");
      return response;
    }

    if (path == "/page") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content(
          base::StrCat({"<!doctype html><html><head>"
                        "<script src=\"",
                        static_base.Resolve("/static/app_v1.js").spec(),
                        "\" crossorigin></script>"
                        "<script src=\"",
                        static_base.Resolve("/static/nocors.js").spec(),
                        "\"></script>"
                        "<script src=\"",
                        static_base.Resolve("/static/app_v2.js").spec(),
                        "\" crossorigin></script>"
                        "</head><body>ok</body></html>"}));
      return response;
    }

    if (path == "/page-fetch-dict") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content(
          base::StrCat({"<!doctype html><html><head>"
                        "<script src=\"",
                        static_base.Resolve("/static/next.js").spec(),
                        "\" crossorigin></script>"
                        "</head><body>ok</body></html>"}));
      return response;
    }

    if (path == "/static/app_v1.js") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("application/javascript");
      response->AddCustomHeader("Cache-Control",
                                "public, max-age=3600, immutable");
      response->AddCustomHeader("Access-Control-Allow-Origin", "*");
      response->set_content("window.__appV1Loaded = true;");
      return response;
    }

    if (path == "/static/nocors.js") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("application/javascript");
      response->AddCustomHeader("Cache-Control",
                                "public, max-age=3600, immutable");
      response->set_content("window.__noCorsLoaded = true;");
      return response;
    }

    if (path == "/static/base.dict") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("application/octet-stream");
      response->AddCustomHeader("Cache-Control", "public, max-age=3600");
      response->AddCustomHeader("Access-Control-Allow-Origin", "*");
      response->AddCustomHeader("Use-As-Dictionary",
                                "match=\"/static/*.js\", id=\"glic-dict-v1\"");
      response->set_content(kDictionaryBody);
      return response;
    }

    if (path == "/static/fetch.dict") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("application/octet-stream");
      response->AddCustomHeader("Cache-Control", "public, max-age=3600");
      response->AddCustomHeader("Access-Control-Allow-Origin", "*");
      response->AddCustomHeader("Use-As-Dictionary",
                                "match=\"/static/next.js\", id=\"fetch-dict\"");
      response->set_content(kDictionaryBody);
      return response;
    }

    if (path == "/static/app_v2.js") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("application/javascript");
      response->AddCustomHeader("Cache-Control", "no-store");
      response->AddCustomHeader("Access-Control-Allow-Origin", "*");
      response->set_content("window.__appV2Loaded = true;");
      return response;
    }

    if (path == "/static/next.js") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("application/javascript");
      response->AddCustomHeader("Cache-Control", "no-store");
      response->AddCustomHeader("Access-Control-Allow-Origin", "*");
      response->set_content("window.__nextLoaded = true;");
      return response;
    }

    if (base::StartsWith(path, "/static/item_")) {
      response->set_code(net::HTTP_OK);
      response->set_content_type("application/javascript");
      response->AddCustomHeader("Cache-Control", "public, max-age=3600");
      response->AddCustomHeader("Access-Control-Allow-Origin", "*");
      response->set_content("/* item */");
      return response;
    }

    if (path == "/glic-cacheable") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->AddCustomHeader("Cache-Control",
                                "public, max-age=3600, immutable");
      response->AddCustomHeader(
          "Link",
          base::StrCat({"<", static_base.Resolve("/static/app_v1.js").spec(),
                        ">; rel=preload; as=script; crossorigin"}));
      response->set_content("");
      return response;
    }

    if (path == "/glic-dynamic") {
      bool include_links = false;
      {
        base::AutoLock lock(lock_);
        include_links = dynamic_entry_returns_links_;
      }
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->AddCustomHeader("Cache-Control", "no-store");
      if (include_links) {
        response->AddCustomHeader(
            "Link",
            base::StrCat({"<", static_base.Resolve("/static/app_v1.js").spec(),
                          ">; rel=preload; as=script; crossorigin"}));
      }
      response->set_content("");
      return response;
    }

    if (path == "/glic-security") {
      const GURL entry_base = https_server_.GetURL(kEntryHost, "/");
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->AddCustomHeader("Cache-Control", "no-store");
      response->AddCustomHeader(
          "Link", base::StrCat(
                      {"<", entry_base.Resolve("/static/same_origin.js").spec(),
                       ">; rel=preload; as=script"}));
      response->AddCustomHeader(
          "Link",
          base::StrCat({"<", static_base.Resolve("/static/app_v1.js").spec(),
                        ">; rel=preload; as=script; crossorigin"}));
      response->AddCustomHeader(
          "Link",
          base::StrCat(
              {"<",
               entry_base.Resolve("/static/redirect_to_cross_origin.js").spec(),
               ">; rel=preload; as=script"}));
      response->AddCustomHeader(
          "Link",
          base::StrCat(
              {"<", entry_base.Resolve("/static/redirect_to_http.js").spec(),
               ">; rel=preload; as=script"}));
      response->AddCustomHeader(
          "Link",
          base::StrCat(
              {"<",
               http_server_.GetURL(kStaticHost, "/static/insecure.js").spec(),
               ">; rel=preload; as=script"}));
      response->set_content("");
      return response;
    }

    if (path == "/static/insecure.js" || path == "/static/downgraded.js") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("application/javascript");
      response->set_content("window.__insecure = true;");
      return response;
    }

    if (path == "/static/same_origin.js") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("application/javascript");
      response->AddCustomHeader("Cache-Control", "public, max-age=3600");
      response->set_content("window.__sameOrigin = true;");
      return response;
    }

    if (path == "/static/redirect_to_cross_origin.js") {
      response->set_code(net::HTTP_FOUND);
      response->AddCustomHeader(
          "Location", static_base.Resolve("/static/redirect_target.js").spec());
      return response;
    }

    if (path == "/static/redirect_target.js") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("application/javascript");
      response->AddCustomHeader("Cache-Control", "public, max-age=3600");
      response->set_content("window.__redirectTarget = true;");
      return response;
    }

    if (path == "/static/redirect_to_http.js") {
      response->set_code(net::HTTP_FOUND);
      response->AddCustomHeader(
          "Location",
          http_server_.GetURL(kStaticHost, "/static/downgraded.js").spec());
      return response;
    }

    if (path == "/login") {
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content("<html>login</html>");
      return response;
    }

    return nullptr;
  }

  base::test::ScopedFeatureList scoped_feature_list_;

  base::Lock lock_;
  bool dynamic_entry_returns_links_ GUARDED_BY(lock_) = false;
  std::map<std::string, int> hit_counts_ GUARDED_BY(lock_);
  std::map<std::string, std::map<std::string, std::string>> recorded_headers_
      GUARDED_BY(lock_);

  // Declared last so both servers are stopped before the lock and maps accessed
  // by their request handler on the server threads are destroyed.
  net::EmbeddedTestServer http_server_;
  net::EmbeddedTestServer https_server_;
};

IN_PROC_BROWSER_TEST_F(GlicNetworkWarmerBrowserTest,
                       WarmsHttpDiskCacheAndCompressionDictionaryEndToEnd) {
  base::HistogramTester histograms;
  base::test::TestFuture<GlicNetworkWarmupController::WarmupMetrics> future;

  GlicNetworkWarmupController controller(GetProfile());
  controller.WarmUrlForTesting(https_server_.GetURL(kEntryHost, "/glic"),
                               future.GetCallback());
  const GlicNetworkWarmupController::WarmupMetrics metrics = future.Get();

  EXPECT_TRUE(metrics.success);
  EXPECT_EQ(metrics.subresources_warmed, 3u);
  EXPECT_EQ(metrics.dictionaries_warmed, 1u);
  EXPECT_GT(metrics.total_bytes_fetched, 0u);

  EXPECT_EQ(GetLastHeader("/glic", "sec-purpose"), "prefetch");
  EXPECT_EQ(GetHitCount("/static/app_v1.js"), 1);
  EXPECT_EQ(GetHitCount("/static/nocors.js"), 1);
  EXPECT_EQ(GetHitCount("/static/base.dict"), 1);
  EXPECT_EQ(GetLastHeader("/static/base.dict", "sec-fetch-dest"),
            "compression-dictionary");

  histograms.ExpectUniqueSample("Glic.NetworkWarmup.Result",
                                GlicNetworkWarmupResult::kSuccess, 1);
  histograms.ExpectUniqueSample("Glic.Consumer.NetworkWarmup.Result",
                                GlicNetworkWarmupResult::kSuccess, 1);
  histograms.ExpectUniqueSample("Glic.NetworkWarmup.SubresourcesWarmed", 3, 1);
  histograms.ExpectUniqueSample(
      "Glic.Consumer.NetworkWarmup.SubresourcesWarmed", 3, 1);
  histograms.ExpectUniqueSample("Glic.NetworkWarmup.DictionariesWarmed", 1, 1);
  histograms.ExpectUniqueSample(
      "Glic.Consumer.NetworkWarmup.DictionariesWarmed", 1, 1);
  histograms.ExpectTotalCount("Glic.NetworkWarmup.TotalBytesFetched", 1);
  histograms.ExpectTotalCount("Glic.Consumer.NetworkWarmup.TotalBytesFetched",
                              1);
  histograms.ExpectTotalCount("Glic.NetworkWarmup.Duration", 1);
  histograms.ExpectTotalCount("Glic.Consumer.NetworkWarmup.Duration", 1);

  ASSERT_TRUE(WaitForSharedDictionaryCount(
      https_server_.GetURL(kEntryHost, "/glic"), 1));

  // Navigate a real WebContents on the same origin to verify both HTTP disk
  // cache hits for the warmed scripts and Available-Dictionary emission for a
  // newly fetched script matching the warmed compression dictionary.
  content::WebContents* web_contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(content::NavigateToURL(
      web_contents, https_server_.GetURL(kEntryHost, "/page")));
  EXPECT_EQ(true,
            content::EvalJs(
                web_contents,
                "Boolean(window.__appV1Loaded && window.__noCorsLoaded && "
                "window.__appV2Loaded)"));

  // Warmed scripts must have been served from HTTP disk cache (no second hit).
  EXPECT_EQ(GetHitCount("/static/app_v1.js"), 1);
  EXPECT_EQ(GetHitCount("/static/nocors.js"), 1);

  // The newly fetched script matching Use-As-Dictionary must advertise the
  // warmed dictionary via Available-Dictionary and Dictionary-ID.
  EXPECT_EQ(GetHitCount("/static/app_v2.js"), 1);
  std::optional<std::string> available_dict =
      GetLastHeader("/static/app_v2.js", "available-dictionary");
  ASSERT_TRUE(available_dict.has_value());
  EXPECT_FALSE(available_dict->empty());
  EXPECT_EQ(GetLastHeader("/static/app_v2.js", "dictionary-id"),
            "\"glic-dict-v1\"");
}

IN_PROC_BROWSER_TEST_F(GlicNetworkWarmerBrowserTest,
                       PreloadAsFetchUsesCorsForDictionary) {
  base::test::TestFuture<GlicNetworkWarmupController::WarmupMetrics> future;
  GlicNetworkWarmupController controller(GetProfile());
  controller.WarmUrlForTesting(
      https_server_.GetURL(kEntryHost, "/glic-fetch-dict"),
      future.GetCallback());
  const GlicNetworkWarmupController::WarmupMetrics metrics = future.Get();

  EXPECT_TRUE(metrics.success);
  EXPECT_EQ(metrics.subresources_warmed, 1u);
  EXPECT_EQ(GetHitCount("/static/fetch.dict"), 1);
  EXPECT_EQ(GetLastHeader("/static/fetch.dict", "sec-fetch-mode"), "cors");

  ASSERT_TRUE(WaitForSharedDictionaryCount(
      https_server_.GetURL(kEntryHost, "/glic-fetch-dict"), 1));

  ASSERT_TRUE(content::NavigateToURL(
      chrome_test_utils::GetActiveWebContents(this),
      https_server_.GetURL(kEntryHost, "/page-fetch-dict")));
  EXPECT_EQ(GetHitCount("/static/next.js"), 1);
  std::optional<std::string> available_dict =
      GetLastHeader("/static/next.js", "available-dictionary");
  ASSERT_TRUE(available_dict.has_value());
  EXPECT_FALSE(available_dict->empty());
  EXPECT_EQ(GetLastHeader("/static/next.js", "dictionary-id"),
            "\"fetch-dict\"");
}

IN_PROC_BROWSER_TEST_F(GlicNetworkWarmerBrowserTest,
                       CrossOriginRedirectFailsAndCancelsRedirect) {
  base::HistogramTester histograms;
  base::test::TestFuture<GlicNetworkWarmupController::WarmupMetrics> future;

  GlicNetworkWarmupController controller(GetProfile());
  controller.WarmUrlForTesting(
      https_server_.GetURL(kEntryHost, "/glic-cross-origin-redirect"),
      future.GetCallback());
  const GlicNetworkWarmupController::WarmupMetrics metrics = future.Get();

  EXPECT_FALSE(metrics.success);
  EXPECT_EQ(metrics.subresources_warmed, 0u);
  // The cross-origin login URL must never be requested.
  EXPECT_EQ(GetHitCount("/login"), 0);
  EXPECT_TRUE(GetProfile()
                  ->GetPrefs()
                  ->GetTime(prefs::kGlicLastNetworkWarmupTime)
                  .is_null());

  histograms.ExpectUniqueSample(
      "Glic.NetworkWarmup.Result",
      GlicNetworkWarmupResult::kEntryRedirectedCrossOrigin, 1);
  histograms.ExpectUniqueSample(
      "Glic.Consumer.NetworkWarmup.Result",
      GlicNetworkWarmupResult::kEntryRedirectedCrossOrigin, 1);
}

IN_PROC_BROWSER_TEST_F(GlicNetworkWarmerBrowserTest,
                       SameOriginRedirectSucceeds) {
  base::HistogramTester histograms;
  base::test::TestFuture<GlicNetworkWarmupController::WarmupMetrics> future;

  GlicNetworkWarmupController controller(GetProfile());
  controller.WarmUrlForTesting(
      https_server_.GetURL(kEntryHost, "/glic-same-origin-redirect"),
      future.GetCallback());
  const GlicNetworkWarmupController::WarmupMetrics metrics = future.Get();

  EXPECT_TRUE(metrics.success);
  EXPECT_EQ(metrics.subresources_warmed, 1u);
  EXPECT_EQ(GetHitCount("/u/1/glic"), 1);
  EXPECT_EQ(GetHitCount("/static/app_v1.js"), 1);
  histograms.ExpectUniqueSample("Glic.NetworkWarmup.Result",
                                GlicNetworkWarmupResult::kSuccess, 1);
}

IN_PROC_BROWSER_TEST_F(GlicNetworkWarmerBrowserTest,
                       NoLinkHeadersCountsAsFailure) {
  base::HistogramTester histograms;
  base::test::TestFuture<GlicNetworkWarmupController::WarmupMetrics> future;

  GlicNetworkWarmupController controller(GetProfile());
  controller.WarmUrlForTesting(https_server_.GetURL(kEntryHost, "/glic-empty"),
                               future.GetCallback());
  const GlicNetworkWarmupController::WarmupMetrics metrics = future.Get();

  EXPECT_FALSE(metrics.success);
  EXPECT_EQ(metrics.subresources_warmed, 0u);
  histograms.ExpectUniqueSample("Glic.NetworkWarmup.Result",
                                GlicNetworkWarmupResult::kNoSubresourcesFound,
                                1);
}

IN_PROC_BROWSER_TEST_F(GlicNetworkWarmerBrowserTest, CapsSubresourceCount) {
  base::test::TestFuture<GlicNetworkWarmupController::WarmupMetrics> future;

  GlicNetworkWarmupController controller(GetProfile());
  controller.WarmUrlForTesting(https_server_.GetURL(kEntryHost, "/glic-many"),
                               future.GetCallback());
  const GlicNetworkWarmupController::WarmupMetrics metrics = future.Get();

  EXPECT_TRUE(metrics.success);
  EXPECT_EQ(metrics.subresources_warmed,
            GlicNetworkWarmupController::kMaxSubresourcesToWarm);

  int total_item_hits = 0;
  for (size_t i = 0;
       i < GlicNetworkWarmupController::kMaxSubresourcesToWarm + 10; ++i) {
    total_item_hits += GetHitCount(
        base::StrCat({"/static/item_", base::NumberToString(i), ".js"}));
  }
  EXPECT_EQ(static_cast<size_t>(total_item_hits),
            GlicNetworkWarmupController::kMaxSubresourcesToWarm);
}

IN_PROC_BROWSER_TEST_F(GlicNetworkWarmerBrowserTest,
                       LimitsConcurrentSubresourceRequests) {
  constexpr size_t kTotalSubresources =
      GlicNetworkWarmupController::kMaxConcurrentSubresources + 2;

  net::EmbeddedTestServer controlled_server(
      net::EmbeddedTestServer::TYPE_HTTPS);
  controlled_server.SetCertHostnames({kEntryHost, kStaticHost});

  std::vector<std::unique_ptr<net::test_server::ControllableHttpResponse>>
      subresource_responses;
  subresource_responses.reserve(kTotalSubresources);
  for (size_t i = 0; i < kTotalSubresources; ++i) {
    subresource_responses.push_back(
        std::make_unique<net::test_server::ControllableHttpResponse>(
            &controlled_server,
            base::StrCat({"/static/c_", base::NumberToString(i), ".js"})));
  }

  controlled_server.RegisterRequestHandler(base::BindRepeating(
      [](net::EmbeddedTestServer* server,
         const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.GetURL().path() != "/glic-concurrency") {
          return nullptr;
        }
        auto response = std::make_unique<net::test_server::BasicHttpResponse>();
        response->set_code(net::HTTP_OK);
        response->set_content_type("text/html");
        response->AddCustomHeader("Cache-Control", "no-store");
        const GURL static_base = server->GetURL(kStaticHost, "/");
        for (size_t i = 0; i < kTotalSubresources; ++i) {
          response->AddCustomHeader(
              "Link",
              base::StrCat(
                  {"<",
                   static_base
                       .Resolve(base::StrCat(
                           {"/static/c_", base::NumberToString(i), ".js"}))
                       .spec(),
                   ">; rel=preload; as=script; crossorigin"}));
        }
        response->set_content("");
        return response;
      },
      &controlled_server));
  ASSERT_TRUE(controlled_server.Start());

  base::test::TestFuture<GlicNetworkWarmupController::WarmupMetrics> future;
  GlicNetworkWarmupController controller(GetProfile());
  controller.WarmUrlForTesting(
      controlled_server.GetURL(kEntryHost, "/glic-concurrency"),
      future.GetCallback());

  // The first kMaxConcurrentSubresources requests must start immediately.
  for (size_t i = 0;
       i < GlicNetworkWarmupController::kMaxConcurrentSubresources; ++i) {
    subresource_responses[i]->WaitForRequest();
  }
  // Flush the NetworkContext Mojo pipe before checking that extra subresources
  // remain queued.
  GetProfile()->GetDefaultStoragePartition()->FlushNetworkInterfaceForTesting();
  for (size_t i = GlicNetworkWarmupController::kMaxConcurrentSubresources;
       i < kTotalSubresources; ++i) {
    EXPECT_FALSE(subresource_responses[i]->has_received_request());
  }

  // Completing one in-flight request must release exactly one queued request.
  const std::vector<std::string> headers = {
      "Cache-Control: public, max-age=3600",
      "Access-Control-Allow-Origin: *",
  };
  subresource_responses[0]->Send(net::HTTP_OK, "application/javascript",
                                 "/* 0 */", /*cookies=*/{}, headers);
  subresource_responses[0]->Done();

  subresource_responses[GlicNetworkWarmupController::kMaxConcurrentSubresources]
      ->WaitForRequest();
  GetProfile()->GetDefaultStoragePartition()->FlushNetworkInterfaceForTesting();
  EXPECT_FALSE(subresource_responses
                   [GlicNetworkWarmupController::kMaxConcurrentSubresources + 1]
                       ->has_received_request());

  // Complete the remaining requests and verify warmup finishes cleanly.
  for (size_t i = 1; i < kTotalSubresources; ++i) {
    if (i > GlicNetworkWarmupController::kMaxConcurrentSubresources) {
      subresource_responses[i]->WaitForRequest();
    }
    subresource_responses[i]->Send(net::HTTP_OK, "application/javascript",
                                   "/* ok */", /*cookies=*/{}, headers);
    subresource_responses[i]->Done();
  }

  const GlicNetworkWarmupController::WarmupMetrics metrics = future.Get();
  EXPECT_TRUE(metrics.success);
  EXPECT_EQ(metrics.subresources_warmed, kTotalSubresources);
  ASSERT_TRUE(controlled_server.ShutdownAndWaitUntilComplete());
}

IN_PROC_BROWSER_TEST_F(GlicNetworkWarmerBrowserTest,
                       SendsGlicHeadersToAllResourcesAndRequiresHttps) {
  base::test::TestFuture<GlicNetworkWarmupController::WarmupMetrics> future;
  GlicNetworkWarmupController controller(GetProfile());
  controller.WarmUrlForTesting(
      https_server_.GetURL(kEntryHost, "/glic-security"), future.GetCallback());
  const GlicNetworkWarmupController::WarmupMetrics metrics = future.Get();

  EXPECT_TRUE(metrics.success);
  // Same-origin script, cross-origin script, and same-origin -> cross-origin
  // HTTPS redirect succeed; HTTP link and HTTPS -> HTTP redirect are rejected.
  EXPECT_EQ(metrics.subresources_warmed, 3u);

  EXPECT_EQ(GetLastHeader("/glic-security", "x-glic"), "1");
  EXPECT_EQ(GetLastHeader("/static/same_origin.js", "x-glic"), "1");
  EXPECT_EQ(GetLastHeader("/static/app_v1.js", "x-glic"), "1");
  EXPECT_EQ(GetLastHeader("/static/redirect_to_cross_origin.js", "x-glic"),
            "1");
  EXPECT_EQ(GetLastHeader("/static/redirect_target.js", "x-glic"), "1");
  EXPECT_EQ(GetHitCount("/static/insecure.js"), 0);
  EXPECT_EQ(GetHitCount("/static/downgraded.js"), 0);
}

IN_PROC_BROWSER_TEST_F(GlicNetworkWarmerBrowserTest,
                       EntryBypassesCacheAndBytesExcludeCacheHits) {
  GlicNetworkWarmupController controller(GetProfile());
  const GURL entry_url = https_server_.GetURL(kEntryHost, "/glic-cacheable");

  base::test::TestFuture<GlicNetworkWarmupController::WarmupMetrics> first;
  controller.WarmUrlForTesting(entry_url, first.GetCallback());
  const auto first_metrics = first.Get();
  EXPECT_TRUE(first_metrics.success);
  EXPECT_GT(first_metrics.total_bytes_fetched, 0u);
  EXPECT_EQ(GetHitCount("/glic-cacheable"), 1);
  EXPECT_EQ(GetHitCount("/static/app_v1.js"), 1);

  base::test::TestFuture<GlicNetworkWarmupController::WarmupMetrics> second;
  controller.WarmUrlForTesting(entry_url, second.GetCallback());
  const auto second_metrics = second.Get();
  EXPECT_TRUE(second_metrics.success);
  // Entry request must bypass the HTTP cache to pick up fresh Link headers,
  // while the cached subresource must not be re-fetched or re-counted.
  EXPECT_EQ(GetHitCount("/glic-cacheable"), 2);
  EXPECT_EQ(GetHitCount("/static/app_v1.js"), 1);
  EXPECT_LT(second_metrics.total_bytes_fetched,
            first_metrics.total_bytes_fetched);
}

IN_PROC_BROWSER_TEST_F(GlicNetworkWarmerBrowserTest,
                       MaybeStartWarmupWritesPrefAndAppliesFailureCooldown) {
  GlicEnabling::ScopedBypassEnablementChecksForTesting bypass_enablement;
  PrefService* prefs = GetProfile()->GetPrefs();
  ASSERT_TRUE(prefs->GetTime(prefs::kGlicLastNetworkWarmupTime).is_null());

  // Failure path: `/glic-dynamic` returns no Link headers, so the pref stays
  // unset and a failure cooldown suppresses immediate re-invocation (e.g. from
  // TryPreload signals).
  {
    SetDynamicEntryReturnsLinks(false);
    GlicNetworkWarmupController controller(GetProfile());
    ASSERT_TRUE(controller.ShouldWarm());
    controller.MaybeStartWarmup();
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return GetHitCount("/glic-dynamic") == 1 &&
             !controller.GetDelayUntilNextWarmup().is_zero();
    }));
    EXPECT_TRUE(prefs->GetTime(prefs::kGlicLastNetworkWarmupTime).is_null());
    EXPECT_FALSE(controller.ShouldWarm());

    // Immediate retry must be suppressed by the failure cooldown.
    controller.MaybeStartWarmup();
    GetProfile()
        ->GetDefaultStoragePartition()
        ->FlushNetworkInterfaceForTesting();
    EXPECT_EQ(GetHitCount("/glic-dynamic"), 1);
  }

  // Success path: `/glic-dynamic` now emits a Link header and warmup records
  // `prefs::kGlicLastNetworkWarmupTime`.
  {
    SetDynamicEntryReturnsLinks(true);
    GlicNetworkWarmupController controller(GetProfile());
    ASSERT_TRUE(controller.ShouldWarm());
    controller.MaybeStartWarmup();
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return !prefs->GetTime(prefs::kGlicLastNetworkWarmupTime).is_null();
    }));
    EXPECT_EQ(GetHitCount("/glic-dynamic"), 2);
    EXPECT_EQ(GetHitCount("/static/app_v1.js"), 1);
    EXPECT_FALSE(controller.ShouldWarm());
  }
}

}  // namespace
}  // namespace glic
