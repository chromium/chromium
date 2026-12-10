// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/webapps/browser/android/webapk/webapk_icons_hasher.h"

#include <limits>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "base/command_line.h"
#include "base/containers/span.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/synchronization/lock.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/thread_annotations.h"
#include "chrome/test/base/android/android_browser_test.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/webapps/browser/android/shortcut_info.h"
#include "components/webapps/browser/android/webapp_icon.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/manifest_icon_downloader.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "net/base/features.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/controllable_http_response.h"
#include "net/test/embedded_test_server/default_handlers.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/network_switches.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/image/image_unittest_util.h"
#include "url/origin.h"

// Browser tests for WebApkIconHasher.
class WebApkIconHasherBrowserTest : public AndroidBrowserTest {
 public:
  WebApkIconHasherBrowserTest()
      : http_server_(net::EmbeddedTestServer::TYPE_HTTP) {
    scoped_feature_list_.InitAndEnableFeature(
        net::features::kSplitCacheByNetworkIsolationKey);
  }

  WebApkIconHasherBrowserTest(const WebApkIconHasherBrowserTest&) = delete;
  WebApkIconHasherBrowserTest& operator=(const WebApkIconHasherBrowserTest&) =
      delete;

  ~WebApkIconHasherBrowserTest() override = default;

  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    http_server_.RegisterRequestHandler(base::BindRepeating(
        &WebApkIconHasherBrowserTest::OnResourceLoad, base::Unretained(this)));
    http_server_.ServeFilesFromSourceDirectory("chrome/test/data/banners");
    ASSERT_TRUE(http_server_.Start());

    ASSERT_TRUE(content::NavigateToURL(
        GetActiveWebContents(),
        http_server_.GetURL("/no_manifest_test_page.html")));

    PlatformBrowserTest::SetUpOnMainThread();
  }

  content::WebContents* GetActiveWebContents() {
    return chrome_test_utils::GetActiveWebContents(this);
  }

  std::unique_ptr<net::test_server::HttpResponse> OnResourceLoad(
      const net::test_server::HttpRequest& request) {
    base::AutoLock auto_lock(network_requests_lock_);
    network_requests_.insert(request.GetURL());
    return nullptr;
  }

  // Returns whether `http_server_` has received a request for `url` since the
  // last call to ClearNetworkRequests().
  bool HasNetworkRequest(const GURL& url) {
    base::AutoLock auto_lock(network_requests_lock_);
    return network_requests_.contains(url);
  }

  void ClearNetworkRequests() {
    base::AutoLock auto_lock(network_requests_lock_);
    network_requests_.clear();
  }

  // `network_requests_` is written on the test server's IO thread and read on
  // the UI thread. Declare it and its lock before `http_server_` so they
  // outlive the server's IO thread during teardown.
  base::Lock network_requests_lock_;
  std::set<GURL> network_requests_ GUARDED_BY(network_requests_lock_);
  net::EmbeddedTestServer http_server_;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

namespace {

void OnDownloadedManifestIcon(base::OnceClosure callback,
                              const SkBitmap& unused_icon) {
  std::move(callback).Run();
}

void OnGotMurmur2Hash(
    base::OnceClosure callback,
    std::map<GURL, std::unique_ptr<webapps::WebappIcon>> icon) {
  std::move(callback).Run();
}

}  // anonymous namespace

// Checks that WebApkIconHasher fetches the icon cached in the HTTP cache by
// ManifestIconDownloader.
//
// Disabled due to flakiness. https://crbug.com/40709179
IN_PROC_BROWSER_TEST_F(WebApkIconHasherBrowserTest,
                       DISABLED_HasherUsesIconFromCache) {
  const GURL kIconUrl = http_server_.GetURL("/launcher-icon-max-age.png");

  content::WebContents* web_contents = GetActiveWebContents();

  {
    base::RunLoop run_loop;
    content::ManifestIconDownloader::Download(
        web_contents, kIconUrl, 0, 0, std::numeric_limits<int>::max(),
        base::BindOnce(&OnDownloadedManifestIcon, run_loop.QuitClosure()),
        false /* square_only */);
    run_loop.Run();
  }

  ASSERT_TRUE(HasNetworkRequest(kIconUrl));
  ClearNetworkRequests();

  {
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory =
        web_contents->GetBrowserContext()
            ->GetDefaultStoragePartition()
            ->GetURLLoaderFactoryForBrowserProcess();

    webapps::ShortcutInfo shortcut_info(kIconUrl);
    shortcut_info.best_primary_icon_url = kIconUrl;

    base::RunLoop run_loop;
    webapps::WebApkIconsHasher hasher;
    hasher.DownloadAndComputeMurmur2Hash(
        url_loader_factory.get(), web_contents->GetWeakPtr(),
        url::Origin::Create(kIconUrl), shortcut_info,
        gfx::test::CreateBitmap(1, SK_ColorRED),
        base::BindOnce(&OnGotMurmur2Hash, run_loop.QuitClosure()));
    run_loop.Run();
  }

  EXPECT_FALSE(HasNetworkRequest(kIconUrl));
}

// Regression test for crbug.com/585559860: verifies that if the tab navigates
// cross-origin while Stage 1 icon fetching is in flight, the Stage 2 Blink
// image download fallback is skipped rather than re-fetching the attacker-
// selected final URL in the victim tab's credentialed context.
IN_PROC_BROWSER_TEST_F(WebApkIconHasherBrowserTest,
                       CrossOriginNavigationDoesNotSendVictimCredentials) {
  constexpr char kSvgBody[] =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"10\" height=\"10\">"
      "<rect width=\"10\" height=\"10\" fill=\"red\"/></svg>";

  // Declare `lock` and `victim_svg_headers` before `https_server` so they
  // outlive the server's IO thread during teardown.
  base::Lock lock;
  std::vector<net::test_server::HttpRequest::HeaderMap> victim_svg_headers;

  net::EmbeddedTestServer https_server(net::EmbeddedTestServer::TYPE_HTTPS);
  https_server.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
  https_server.RegisterRequestHandler(base::BindLambdaForTesting(
      [&](const net::test_server::HttpRequest& request)
          -> std::unique_ptr<net::test_server::HttpResponse> {
        if (request.relative_url == "/victim_icon.svg") {
          {
            base::AutoLock auto_lock(lock);
            victim_svg_headers.push_back(request.headers);
          }
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("image/svg+xml");
          response->AddCustomHeader("Cache-Control", "no-store");
          response->set_content(kSvgBody);
          return response;
        }
        return nullptr;
      }));
  net::test_server::ControllableHttpResponse stalled_redirect(
      &https_server, "/stalled_redirect");
  https_server.ServeFilesFromSourceDirectory("chrome/test/data/banners");
  ASSERT_TRUE(https_server.Start());

  const GURL victim_url =
      https_server.GetURL("b.test", "/no_manifest_test_page.html");
  const GURL victim_svg_url = https_server.GetURL("b.test", "/victim_icon.svg");
  const GURL attacker_url =
      https_server.GetURL("a.test", "/no_manifest_test_page.html");
  const GURL attacker_redirect_url =
      https_server.GetURL("a.test", "/stalled_redirect");

  content::WebContents* web_contents = GetActiveWebContents();

  // Set a SameSite=Strict cookie on the victim origin.
  ASSERT_TRUE(content::SetCookie(web_contents->GetBrowserContext(), victim_url,
                                 "session=secret; SameSite=Strict; Path=/"));

  // Start the icon hash on the attacker page.
  ASSERT_TRUE(content::NavigateToURL(web_contents, attacker_url));

  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory =
      web_contents->GetBrowserContext()
          ->GetDefaultStoragePartition()
          ->GetURLLoaderFactoryForBrowserProcess();

  webapps::ShortcutInfo shortcut_info(attacker_url);
  shortcut_info.best_primary_icon_url = attacker_redirect_url;

  base::test::TestFuture<std::map<GURL, std::unique_ptr<webapps::WebappIcon>>>
      hash_future;
  webapps::WebApkIconsHasher hasher;
  hasher.DownloadAndComputeMurmur2Hash(
      url_loader_factory.get(), web_contents->GetWeakPtr(),
      url::Origin::Create(attacker_url), shortcut_info,
      gfx::test::CreateBitmap(1, SK_ColorRED), hash_future.GetCallback());

  stalled_redirect.WaitForRequest();

  // Navigate the same tab to the victim origin before Stage 1 resolves.
  ASSERT_TRUE(content::NavigateToURL(web_contents, victim_url));

  // Redirect Stage 1 to the victim SVG endpoint.
  const std::string location_header = "Location: " + victim_svg_url.spec();
  stalled_redirect.Send(net::HTTP_FOUND, "text/plain", "", {},
                        base::span_from_ref(location_header));
  stalled_redirect.Done();

  auto icons = hash_future.Take();
  ASSERT_TRUE(icons.contains(attacker_redirect_url));
  SkBitmap decoded = gfx::PNGCodec::Decode(
      base::as_byte_span(icons.at(attacker_redirect_url)->unsafe_data()));
  ASSERT_FALSE(decoded.isNull());
  EXPECT_EQ(1, decoded.width());
  EXPECT_EQ(1, decoded.height());
  EXPECT_EQ(SK_ColorRED, decoded.getColor(0, 0));

  base::AutoLock auto_lock(lock);
  // Only the initial uncredentialed Stage 1 fetch should hit victim_icon.svg;
  // Stage 2 must not re-fetch with victim credentials or same-origin headers.
  ASSERT_EQ(1u, victim_svg_headers.size());
  EXPECT_FALSE(victim_svg_headers[0].contains("Cookie"));
  auto sec_fetch_site = victim_svg_headers[0].find("Sec-Fetch-Site");
  if (sec_fetch_site != victim_svg_headers[0].end()) {
    EXPECT_NE("same-origin", sec_fetch_site->second);
  }
}

// Treats `https_server_` as IPAddressSpace::kPublic while the fixture's
// `http_server_` stays on 127.0.0.1 (IPAddressSpace::kLoopback).
class WebApkIconHasherLocalNetworkAccessBrowserTest
    : public WebApkIconHasherBrowserTest {
 public:
  WebApkIconHasherLocalNetworkAccessBrowserTest()
      : https_server_(net::EmbeddedTestServer::TYPE_HTTPS) {}

  void SetUpCommandLine(base::CommandLine* command_line) override {
    WebApkIconHasherBrowserTest::SetUpCommandLine(command_line);
    https_server_.SetSSLConfig(net::EmbeddedTestServer::CERT_TEST_NAMES);
    https_server_.ServeFilesFromSourceDirectory("chrome/test/data/banners");
    // Provides /server-redirect?<url>.
    net::test_server::RegisterDefaultHandlers(&https_server_);
    ASSERT_TRUE(https_server_.InitializeAndListen());
    command_line->AppendSwitchASCII(
        network::switches::kIpAddressSpaceOverrides,
        base::StrCat({https_server_.host_port_pair().ToString(), "=public"}));
  }

  void SetUpOnMainThread() override {
    WebApkIconHasherBrowserTest::SetUpOnMainThread();
    https_server_.StartAcceptingConnections();
  }

 protected:
  // Navigates the active tab to `page_url`, then hashes `icon_url` as a WebAPK
  // shortcut icon on behalf of that page via the browser-process URL loader
  // factory, as WebApkInstaller does.
  std::map<GURL, std::unique_ptr<webapps::WebappIcon>> HashShortcutIcon(
      const GURL& page_url,
      const GURL& icon_url) {
    content::WebContents* web_contents = GetActiveWebContents();
    EXPECT_TRUE(content::NavigateToURL(web_contents, page_url));
    ClearNetworkRequests();

    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory =
        web_contents->GetBrowserContext()
            ->GetDefaultStoragePartition()
            ->GetURLLoaderFactoryForBrowserProcess();

    webapps::ShortcutInfo shortcut_info(page_url);
    shortcut_info.best_shortcut_icon_urls.push_back(icon_url);

    base::test::TestFuture<std::map<GURL, std::unique_ptr<webapps::WebappIcon>>>
        hash_future;
    webapps::WebApkIconsHasher hasher;
    hasher.DownloadAndComputeMurmur2Hash(
        url_loader_factory.get(), web_contents->GetWeakPtr(),
        url::Origin::Create(page_url), shortcut_info,
        gfx::test::CreateBitmap(1, SK_ColorRED), hash_future.GetCallback());
    return hash_future.Take();
  }

  net::EmbeddedTestServer https_server_;
};

// Regression test for crbug.com/593572700: verifies that a public page cannot
// use a WebAPK icon URL from its manifest to make the browser process send a
// request to a loopback address (Local Network Access bypass).
IN_PROC_BROWSER_TEST_F(WebApkIconHasherLocalNetworkAccessBrowserTest,
                       PublicToLoopbackIconFetch_BlockedByLna) {
  const GURL page_url =
      https_server_.GetURL("a.test", "/no_manifest_test_page.html");
  const GURL loopback_icon_url =
      http_server_.GetURL("/192x192-red.png?action=reboot");
  ASSERT_TRUE(loopback_icon_url.HostIsIPAddress());

  auto icons = HashShortcutIcon(page_url, loopback_icon_url);

  ASSERT_TRUE(icons.contains(loopback_icon_url));
  EXPECT_TRUE(icons.at(loopback_icon_url)->hash().empty());
  EXPECT_FALSE(icons.at(loopback_icon_url)->has_unsafe_data());
  EXPECT_FALSE(HasNetworkRequest(loopback_icon_url));
}

// Verifies that a public icon URL that redirects to a loopback address is also
// blocked: Local Network Access is re-checked on every redirect hop.
IN_PROC_BROWSER_TEST_F(WebApkIconHasherLocalNetworkAccessBrowserTest,
                       PublicToLoopbackIconRedirect_BlockedByLna) {
  const GURL page_url =
      https_server_.GetURL("a.test", "/no_manifest_test_page.html");
  const GURL loopback_icon_url =
      http_server_.GetURL("/192x192-red.png?action=reboot");
  const GURL redirect_icon_url = https_server_.GetURL(
      "a.test", "/server-redirect?" + loopback_icon_url.spec());

  auto icons = HashShortcutIcon(page_url, redirect_icon_url);

  ASSERT_TRUE(icons.contains(redirect_icon_url));
  EXPECT_TRUE(icons.at(redirect_icon_url)->hash().empty());
  EXPECT_FALSE(icons.at(redirect_icon_url)->has_unsafe_data());
  EXPECT_FALSE(HasNetworkRequest(loopback_icon_url));
}

// Verifies that a page served from a non-public address space can still hash
// a cross-origin icon from the same address space, e.g. an intranet PWA whose
// icons are hosted on another local server. The page (http://a.test, resolved
// to 127.0.0.1) and the icon (http://127.0.0.1) are both loopback.
IN_PROC_BROWSER_TEST_F(WebApkIconHasherLocalNetworkAccessBrowserTest,
                       LoopbackToLoopbackCrossOriginIconFetch_Allowed) {
  const GURL page_url =
      http_server_.GetURL("a.test", "/no_manifest_test_page.html");
  const GURL loopback_icon_url = http_server_.GetURL("/192x192-red.png");
  ASSERT_FALSE(url::Origin::Create(page_url).IsSameOriginWith(
      url::Origin::Create(loopback_icon_url)));

  auto icons = HashShortcutIcon(page_url, loopback_icon_url);

  ASSERT_TRUE(icons.contains(loopback_icon_url));
  EXPECT_FALSE(icons.at(loopback_icon_url)->hash().empty());
  EXPECT_TRUE(icons.at(loopback_icon_url)->has_unsafe_data());
  EXPECT_TRUE(HasNetworkRequest(loopback_icon_url));
}
