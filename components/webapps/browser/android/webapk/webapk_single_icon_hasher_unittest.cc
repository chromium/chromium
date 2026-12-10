// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/webapps/browser/android/webapk/webapk_single_icon_hasher.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/byte_size.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/path_service.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/test_future.h"
#include "components/webapps/browser/android/webapk/webapk_icons_hasher.h"
#include "components/webapps/browser/android/webapp_icon.h"
#include "components/webapps/browser/android/webapps_icon_utils.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_web_contents_factory.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/http/http_util.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/cpp/url_loader_completion_status.h"
#include "services/network/public/mojom/client_security_state.mojom.h"
#include "services/network/public/mojom/ip_address_space.mojom.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/codec/png_codec.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace webapps {
namespace {

// Murmur2 hash for |icon_url| in Success test.
const char kIconMurmur2Hash[] = "2081059568551351877";

// Runs WebApkSingleIconHasher and blocks till the murmur2 hash is computed.
class WebApkIconHasherRunner {
 public:
  WebApkIconHasherRunner() = default;
  ~WebApkIconHasherRunner() = default;
  WebApkIconHasherRunner(const WebApkIconHasherRunner&) = delete;
  WebApkIconHasherRunner& operator=(const WebApkIconHasherRunner&) = delete;

  void Run(network::mojom::URLLoaderFactory* url_loader_factory,
           content::WebContents* web_contents,
           const GURL& icon_url) {
    icon_ = std::make_unique<WebappIcon>(icon_url);
    hasher_ = std::make_unique<WebApkSingleIconHasher>(
        WebApkIconsHasher::PassKeyForTesting(), url_loader_factory,
        web_contents->GetWeakPtr(), url::Origin::Create(icon_url),
        /*timeout_ms=*/300, icon_.get(),
        base::BindOnce(&WebApkIconHasherRunner::OnCompleted,
                       base::Unretained(this)));

    base::RunLoop run_loop;
    on_completed_callback_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void OnCompleted() {
    if (!on_completed_callback_.is_null())
      std::move(on_completed_callback_).Run();
  }

  const WebappIcon* icon() const { return icon_.get(); }

 private:
  // Fake factory that can be primed to return fake data.
  network::TestURLLoaderFactory test_url_loader_factory_;

  // Called once the Murmur2 hash is taken.
  base::OnceClosure on_completed_callback_;

  // Holds icon data and computed hash.
  std::unique_ptr<WebappIcon> icon_;

  std::unique_ptr<WebApkSingleIconHasher> hasher_;
};

}  // anonymous namespace

class WebApkSingleIconHasherTest : public ::testing::Test {
 public:
  WebApkSingleIconHasherTest() {
    web_contents_ = web_contents_factory_.CreateWebContents(&browser_context_);
  }
  ~WebApkSingleIconHasherTest() override = default;
  WebApkSingleIconHasherTest(const WebApkSingleIconHasherTest&) = delete;
  WebApkSingleIconHasherTest&
  operator=(const WebApkSingleIconHasherTest&) = delete;

 protected:
  network::TestURLLoaderFactory* test_url_loader_factory() {
    return &test_url_loader_factory_;
  }

  content::WebContents* web_contents() { return web_contents_; }

  // Navigates the primary main frame of `web_contents()` to `url`, simulating
  // a response served from `ip_address`.
  void NavigateWithSocketAddress(const GURL& url,
                                 const net::IPAddress& ip_address) {
    auto simulator = content::NavigationSimulator::CreateBrowserInitiated(
        url, web_contents());
    simulator->SetSocketAddress(
        net::IPEndPoint(ip_address, url.EffectiveIntPort()));
    simulator->Commit();
  }

  // Starts a WebApkSingleIconHasher for `icon_url` and returns the resource
  // request it sends to the URL loader factory, if any.
  std::optional<network::ResourceRequest> CaptureIconRequest(
      base::WeakPtr<content::WebContents> web_contents,
      const url::Origin& request_initiator,
      const GURL& icon_url) {
    std::optional<network::ResourceRequest> captured_request;
    test_url_loader_factory()->SetInterceptor(base::BindLambdaForTesting(
        [&](const network::ResourceRequest& request) {
          if (request.url == icon_url) {
            captured_request = request;
          }
        }));

    auto icon = std::make_unique<WebappIcon>(icon_url);
    auto hasher = std::make_unique<WebApkSingleIconHasher>(
        WebApkIconsHasher::PassKeyForTesting(), test_url_loader_factory(),
        std::move(web_contents), request_initiator, /*timeout_ms=*/300,
        icon.get(), base::DoNothing());
    EXPECT_TRUE(
        base::test::RunUntil([&]() { return captured_request.has_value(); }));
    // Clear the interceptor, which references locals of this function.
    test_url_loader_factory()->SetInterceptor(
        network::TestURLLoaderFactory::Interceptor());
    return captured_request;
  }

  network::mojom::URLResponseHeadPtr CreateSvgResponseHead() {
    auto head = network::mojom::URLResponseHead::New();
    std::string headers("HTTP/1.1 200 OK\nContent-type: image/svg+xml\n\n");
    head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
        net::HttpUtil::AssembleRawHeaders(headers));
    head->mime_type = "image/svg+xml";
    return head;
  }

  void AddSvgResponse(const GURL& url, const std::string& body) {
    network::URLLoaderCompletionStatus status;
    status.decoded_body_length = base::ByteSize(body.size());
    test_url_loader_factory()->AddResponse(url, CreateSvgResponseHead(), body,
                                           status);
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  content::TestBrowserContext browser_context_;
  content::TestWebContentsFactory web_contents_factory_;
  raw_ptr<content::WebContents>
      web_contents_;  // Owned by `web_contents_factory_`.
};

TEST_F(WebApkSingleIconHasherTest, Success) {
  GURL icon_url("http://www.google.com/chrome/test/data/android/google.png");
  base::FilePath source_path;
  base::FilePath icon_path;
  ASSERT_TRUE(
      base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &source_path));
  icon_path = source_path.AppendASCII("components")
                  .AppendASCII("test")
                  .AppendASCII("data")
                  .AppendASCII("webapps")
                  .AppendASCII("google.png");
  std::string icon_data;
  ASSERT_TRUE(base::ReadFileToString(icon_path, &icon_data));
  auto head = network::mojom::URLResponseHead::New();
  std::string headers("HTTP/1.1 200 OK\nContent-type: image/png\n\n");
  head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(headers));
  head->mime_type = "image/png";
  network::URLLoaderCompletionStatus status;
  status.decoded_body_length = base::ByteSize(icon_data.size());
  test_url_loader_factory()->AddResponse(icon_url, std::move(head), icon_data,
                                         status);

  WebApkIconHasherRunner runner;
  runner.Run(test_url_loader_factory(), web_contents(), icon_url);
  EXPECT_EQ(kIconMurmur2Hash, runner.icon()->hash());
  EXPECT_FALSE(runner.icon()->unsafe_data().empty());
}

TEST_F(WebApkSingleIconHasherTest, DataUri) {
  GURL icon_url(
      "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAUA"
      "AAAFCAYAAACNbyblAAAAHElEQVQI12P4//8/w38GIAXDIBKE0DHxgljNBAAO"
      "9TXL0Y4OHwAAAABJRU5ErkJggg==");
  WebApkIconHasherRunner runner;
  runner.Run(test_url_loader_factory(), web_contents(), icon_url);
  EXPECT_EQ("536500236142107998", runner.icon()->hash());
  EXPECT_FALSE(runner.icon()->unsafe_data().empty());
}

TEST_F(WebApkSingleIconHasherTest, SVGImage) {
  GURL icon_url("http://www.google.com/chrome/test/data/android/icon.svg");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(icon_url);
  base::FilePath source_path;
  base::FilePath icon_path;
  ASSERT_TRUE(
      base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &source_path));
  icon_path = source_path.AppendASCII("components")
                  .AppendASCII("test")
                  .AppendASCII("data")
                  .AppendASCII("webapps")
                  .AppendASCII("icon.svg");
  std::string icon_data;
  ASSERT_TRUE(base::ReadFileToString(icon_path, &icon_data));
  auto head = network::mojom::URLResponseHead::New();
  std::string headers("HTTP/1.1 200 OK\nContent-type: image/svg+xml\n\n");
  head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(headers));
  head->mime_type = "image/svg+xml";
  network::URLLoaderCompletionStatus status;
  status.decoded_body_length = base::ByteSize(icon_data.size());
  test_url_loader_factory()->AddResponse(icon_url, std::move(head), icon_data,
                                         status);

  auto icon = std::make_unique<WebappIcon>(icon_url);
  auto hasher = std::make_unique<WebApkSingleIconHasher>(
      WebApkIconsHasher::PassKeyForTesting(), test_url_loader_factory(),
      web_contents()->GetWeakPtr(), url::Origin::Create(icon_url),
      /*timeout_ms=*/300, icon.get(), base::DoNothing());
  base::RunLoop().RunUntilIdle();

  SkBitmap dummy_bitmap;
  dummy_bitmap.allocN32Pixels(10, 10);
  dummy_bitmap.setImmutable();
  EXPECT_TRUE(content::WebContentsTester::For(web_contents())
                  ->TestDidDownloadImage(
                      icon_url, 200, std::vector<SkBitmap>{dummy_bitmap},
                      std::vector<gfx::Size>{gfx::Size(10, 10)}));
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ("12895188166704127516", icon->hash());
  EXPECT_FALSE(icon->unsafe_data().empty());
}

TEST_F(WebApkSingleIconHasherTest, WebpImage) {
  GURL icon_url("http://www.google.com/chrome/test/data/android/splash.webp");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(icon_url);
  base::FilePath source_path;
  base::FilePath icon_path;
  ASSERT_TRUE(
      base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &source_path));
  icon_path = source_path.AppendASCII("components")
                  .AppendASCII("test")
                  .AppendASCII("data")
                  .AppendASCII("webapps")
                  .AppendASCII("splash.webp");
  std::string icon_data;
  ASSERT_TRUE(base::ReadFileToString(icon_path, &icon_data));
  auto head = network::mojom::URLResponseHead::New();
  std::string headers("HTTP/1.1 200 OK\nContent-type: image/webp\n\n");
  head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(headers));
  head->mime_type = "image/webp";
  network::URLLoaderCompletionStatus status;
  status.decoded_body_length = base::ByteSize(icon_data.size());
  test_url_loader_factory()->AddResponse(icon_url, std::move(head), icon_data,
                                         status);

  auto icon = std::make_unique<WebappIcon>(icon_url);
  auto hasher = std::make_unique<WebApkSingleIconHasher>(
      WebApkIconsHasher::PassKeyForTesting(), test_url_loader_factory(),
      web_contents()->GetWeakPtr(), url::Origin::Create(icon_url),
      /*timeout_ms=*/300, icon.get(), base::DoNothing());
  base::RunLoop().RunUntilIdle();

  SkBitmap dummy_bitmap;
  dummy_bitmap.allocN32Pixels(10, 10);
  dummy_bitmap.setImmutable();
  EXPECT_TRUE(content::WebContentsTester::For(web_contents())
                  ->TestDidDownloadImage(
                      icon_url, 200, std::vector<SkBitmap>{dummy_bitmap},
                      std::vector<gfx::Size>{gfx::Size(10, 10)}));
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ("2160198985949168049", icon->hash());
  EXPECT_FALSE(icon->unsafe_data().empty());
}

TEST_F(WebApkSingleIconHasherTest, Favicon) {
  GURL icon_url("http://www.google.com/chrome/test/data/android/favicon_1.ico");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(icon_url);
  base::FilePath source_path;
  base::FilePath icon_path;
  ASSERT_TRUE(
      base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &source_path));
  icon_path = source_path.AppendASCII("components")
                  .AppendASCII("test")
                  .AppendASCII("data")
                  .AppendASCII("webapps")
                  .AppendASCII("favicon_1.ico");
  std::string icon_data;
  ASSERT_TRUE(base::ReadFileToString(icon_path, &icon_data));
  auto head = network::mojom::URLResponseHead::New();
  std::string headers(
      "HTTP/1.1 200 OK\nContent-type: image/vnd.microsoft.icon\n\n");
  head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(headers));
  head->mime_type = "image/vnd.microsoft.icon";
  network::URLLoaderCompletionStatus status;
  status.decoded_body_length = base::ByteSize(icon_data.size());
  test_url_loader_factory()->AddResponse(icon_url, std::move(head), icon_data,
                                         status);

  auto icon = std::make_unique<WebappIcon>(icon_url);
  auto hasher = std::make_unique<WebApkSingleIconHasher>(
      WebApkIconsHasher::PassKeyForTesting(), test_url_loader_factory(),
      web_contents()->GetWeakPtr(), url::Origin::Create(icon_url),
      /*timeout_ms=*/300, icon.get(), base::DoNothing());
  base::RunLoop().RunUntilIdle();

  SkBitmap dummy_bitmap;
  dummy_bitmap.allocN32Pixels(10, 10);
  dummy_bitmap.setImmutable();
  EXPECT_TRUE(content::WebContentsTester::For(web_contents())
                  ->TestDidDownloadImage(
                      icon_url, 200, std::vector<SkBitmap>{dummy_bitmap},
                      std::vector<gfx::Size>{gfx::Size(10, 10)}));
  base::RunLoop().RunUntilIdle();

  EXPECT_EQ("14576046868078225019", icon->hash());
  EXPECT_FALSE(icon->unsafe_data().empty());
}

TEST_F(WebApkSingleIconHasherTest, MultiFrameFaviconPicksBestBitmap) {
  GURL icon_url("http://www.google.com/chrome/test/data/android/favicon_1.ico");
  content::WebContentsTester::For(web_contents())->NavigateAndCommit(icon_url);
  base::FilePath source_path;
  base::FilePath icon_path;
  ASSERT_TRUE(
      base::PathService::Get(base::DIR_SRC_TEST_DATA_ROOT, &source_path));
  icon_path = source_path.AppendASCII("components")
                  .AppendASCII("test")
                  .AppendASCII("data")
                  .AppendASCII("webapps")
                  .AppendASCII("favicon_1.ico");
  std::string icon_data;
  ASSERT_TRUE(base::ReadFileToString(icon_path, &icon_data));
  auto head = network::mojom::URLResponseHead::New();
  std::string headers(
      "HTTP/1.1 200 OK\nContent-type: image/vnd.microsoft.icon\n\n");
  head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(headers));
  head->mime_type = "image/vnd.microsoft.icon";
  network::URLLoaderCompletionStatus status;
  status.decoded_body_length = base::ByteSize(icon_data.size());
  test_url_loader_factory()->AddResponse(icon_url, std::move(head), icon_data,
                                         status);

  WebappsIconUtils::SetIconSizesForTesting({144, 48, 256, 48, 48, 192, 96});

  auto icon = std::make_unique<WebappIcon>(icon_url, /*is_maskable=*/false,
                                           webapk::Image::PRIMARY_ICON);
  base::test::TestFuture<void> done;
  auto hasher = std::make_unique<WebApkSingleIconHasher>(
      WebApkIconsHasher::PassKeyForTesting(), test_url_loader_factory(),
      web_contents()->GetWeakPtr(), url::Origin::Create(icon_url),
      /*timeout_ms=*/300, icon.get(), done.GetCallback());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::WebContentsTester::For(web_contents())
        ->HasPendingDownloadImage(icon_url);
  }));

  auto make_bitmap = [](int size, SkColor color) {
    SkBitmap bitmap;
    bitmap.allocN32Pixels(size, size);
    bitmap.eraseColor(color);
    bitmap.setImmutable();
    return bitmap;
  };
  // Blink's ImageDownloaderImpl reverses decoded .ico frames into
  // smallest-first order (e.g., [16x16, 32x32, 48x48, 256x256]).
  std::vector<SkBitmap> bitmaps = {
      make_bitmap(16, SK_ColorRED),
      make_bitmap(32, SK_ColorGREEN),
      make_bitmap(48, SK_ColorBLUE),
      make_bitmap(256, SK_ColorYELLOW),
  };
  std::vector<gfx::Size> sizes = {
      gfx::Size(16, 16),
      gfx::Size(32, 32),
      gfx::Size(48, 48),
      gfx::Size(256, 256),
  };
  EXPECT_TRUE(content::WebContentsTester::For(web_contents())
                  ->TestDidDownloadImage(icon_url, 200, bitmaps, sizes));
  ASSERT_TRUE(done.Wait());

  EXPECT_EQ("14576046868078225019", icon->hash());
  ASSERT_FALSE(icon->unsafe_data().empty());
  SkBitmap decoded =
      gfx::PNGCodec::Decode(base::as_byte_span(icon->unsafe_data()));
  ASSERT_FALSE(decoded.isNull());
  EXPECT_EQ(256, decoded.width());
  EXPECT_EQ(256, decoded.height());
}

TEST_F(WebApkSingleIconHasherTest, DataUriInvalid) {
  GURL icon_url("data:image/png;base64");
  WebApkIconHasherRunner runner;
  runner.Run(test_url_loader_factory(), web_contents(), icon_url);
  EXPECT_TRUE(runner.icon()->hash().empty());
  EXPECT_TRUE(runner.icon()->unsafe_data().empty());
}

TEST_F(WebApkSingleIconHasherTest, InvalidUrl) {
  GURL icon_url("http::google.com");
  WebApkIconHasherRunner runner;
  runner.Run(test_url_loader_factory(), web_contents(), icon_url);
  EXPECT_TRUE(runner.icon()->hash().empty());
  EXPECT_TRUE(runner.icon()->unsafe_data().empty());
}

TEST_F(WebApkSingleIconHasherTest, DownloadTimedOut) {
  std::string icon_url = "http://www.google.com/timeout";
  WebApkIconHasherRunner runner;
  runner.Run(test_url_loader_factory(), web_contents(), GURL(icon_url));
  EXPECT_TRUE(runner.icon()->hash().empty());
  EXPECT_TRUE(runner.icon()->unsafe_data().empty());
}

// Test that the hash callback is called with an empty string if an HTTP error
// prevents the icon URL from being fetched.
TEST_F(WebApkSingleIconHasherTest, HTTPError) {
  std::string icon_url = "http://www.google.com/404";
  auto head = network::mojom::URLResponseHead::New();
  std::string headers("HTTP/1.1 404 Not Found\nContent-type: text/html\n\n");
  head->headers = base::MakeRefCounted<net::HttpResponseHeaders>(
      net::HttpUtil::AssembleRawHeaders(headers));
  head->mime_type = "text/html";
  network::URLLoaderCompletionStatus status;
  status.decoded_body_length = base::ByteSize(0);
  test_url_loader_factory()->AddResponse(GURL(icon_url), std::move(head), "",
                                         status);

  WebApkIconHasherRunner runner;
  runner.Run(test_url_loader_factory(), web_contents(), GURL(icon_url));
  EXPECT_TRUE(runner.icon()->hash().empty());
  EXPECT_TRUE(runner.icon()->unsafe_data().empty());
}

TEST_F(WebApkSingleIconHasherTest,
       DownloadImageSkippedAfterCrossOriginNavigation) {
  const GURL attacker_url("https://attacker.test/index.html");
  const GURL victim_url("https://victim.test/index.html");
  const GURL icon_url("https://attacker.test/icon.svg");
  const std::string svg_data =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"10\" height=\"10\"/>";

  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(attacker_url);

  auto icon = std::make_unique<WebappIcon>(icon_url);
  base::test::TestFuture<void> done;
  auto hasher = std::make_unique<WebApkSingleIconHasher>(
      WebApkIconsHasher::PassKeyForTesting(), test_url_loader_factory(),
      web_contents()->GetWeakPtr(), url::Origin::Create(attacker_url),
      /*timeout_ms=*/300, icon.get(), done.GetCallback());

  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return test_url_loader_factory()->IsPending(icon_url.spec()); }));

  // Navigate the tab to a cross-origin victim page before Stage 1 completes.
  content::WebContentsTester::For(web_contents())
      ->NavigateAndCommit(victim_url);

  network::URLLoaderCompletionStatus status;
  status.decoded_body_length = base::ByteSize(svg_data.size());
  ASSERT_TRUE(test_url_loader_factory()->SimulateResponseForPendingRequest(
      icon_url, status, CreateSvgResponseHead(), svg_data));

  ASSERT_TRUE(done.Wait());
  EXPECT_FALSE(content::WebContentsTester::For(web_contents())
                   ->HasPendingDownloadImage(icon_url));
  EXPECT_TRUE(icon->hash().empty());
  EXPECT_TRUE(icon->unsafe_data().empty());
}

TEST_F(WebApkSingleIconHasherTest, DownloadImageSkippedOnOpaqueOrigin) {
  const GURL icon_url("https://attacker.test/icon.svg");
  const std::string svg_data =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"10\" height=\"10\"/>";
  AddSvgResponse(icon_url, svg_data);

  // `web_contents()` has no committed navigation, so its primary main frame has
  // an opaque origin. Passing that same opaque origin exercises the explicit
  // `request_initiator_.opaque()` guard even when nonces match.
  const url::Origin opaque_origin =
      web_contents()->GetPrimaryMainFrame()->GetLastCommittedOrigin();
  ASSERT_TRUE(opaque_origin.opaque());

  auto icon = std::make_unique<WebappIcon>(icon_url);
  base::test::TestFuture<void> done;
  auto hasher = std::make_unique<WebApkSingleIconHasher>(
      WebApkIconsHasher::PassKeyForTesting(), test_url_loader_factory(),
      web_contents()->GetWeakPtr(), opaque_origin,
      /*timeout_ms=*/300, icon.get(), done.GetCallback());

  ASSERT_TRUE(done.Wait());
  EXPECT_FALSE(content::WebContentsTester::For(web_contents())
                   ->HasPendingDownloadImage(icon_url));
  EXPECT_TRUE(icon->hash().empty());
  EXPECT_TRUE(icon->unsafe_data().empty());
}

TEST_F(WebApkSingleIconHasherTest,
       CrossOriginCdnIconAllowedWhenTabRemainsSameOrigin) {
  const GURL page_url("https://app.example.com/index.html");
  const GURL cdn_icon_url("https://cdn.example.com/icon.svg");
  const std::string svg_data =
      "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"10\" height=\"10\"/>";

  content::WebContentsTester::For(web_contents())->NavigateAndCommit(page_url);
  AddSvgResponse(cdn_icon_url, svg_data);

  auto icon = std::make_unique<WebappIcon>(cdn_icon_url);
  base::test::TestFuture<void> done;
  auto hasher = std::make_unique<WebApkSingleIconHasher>(
      WebApkIconsHasher::PassKeyForTesting(), test_url_loader_factory(),
      web_contents()->GetWeakPtr(), url::Origin::Create(page_url),
      /*timeout_ms=*/300, icon.get(), done.GetCallback());

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return content::WebContentsTester::For(web_contents())
        ->HasPendingDownloadImage(cdn_icon_url);
  }));

  SkBitmap dummy_bitmap;
  dummy_bitmap.allocN32Pixels(10, 10);
  dummy_bitmap.setImmutable();
  EXPECT_TRUE(content::WebContentsTester::For(web_contents())
                  ->TestDidDownloadImage(
                      cdn_icon_url, 200, std::vector<SkBitmap>{dummy_bitmap},
                      std::vector<gfx::Size>{gfx::Size(10, 10)}));
  ASSERT_TRUE(done.Wait());
  EXPECT_FALSE(icon->hash().empty());
  EXPECT_FALSE(icon->unsafe_data().empty());
}

// Without a live WebContents there is no frame to derive the initiator's
// address space from, so the icon request must fail closed: the initiator is
// treated as public and Local Network Access requests are blocked.
TEST_F(WebApkSingleIconHasherTest,
       RequestTreatsInitiatorAsPublicWithoutWebContents) {
  const GURL page_url("https://example.com/");
  const GURL icon_url("http://127.0.0.1/icon.png");

  std::optional<network::ResourceRequest> captured_request =
      CaptureIconRequest(base::WeakPtr<content::WebContents>(),
                         url::Origin::Create(page_url), icon_url);

  ASSERT_TRUE(captured_request.has_value());
  ASSERT_TRUE(captured_request->trusted_params.has_value());
  const network::mojom::ClientSecurityStatePtr& state =
      captured_request->trusted_params->client_security_state;
  ASSERT_TRUE(state);
  EXPECT_EQ(network::mojom::IPAddressSpace::kPublic, state->ip_address_space);
  EXPECT_TRUE(state->is_web_secure_context);
  EXPECT_EQ(network::mojom::LocalNetworkAccessRequestPolicy::kBlock,
            state->local_network_access_request_policy);
}

// If the primary main frame is not same-origin with the request initiator, the
// frame's address space must not be used; the initiator is treated as public.
TEST_F(WebApkSingleIconHasherTest,
       RequestTreatsInitiatorAsPublicForCrossOriginFrame) {
  GURL page_url("https://example.com/");
  GURL icon_url("http://192.168.0.1/icon.png");
  NavigateWithSocketAddress(GURL("https://intranet.example/"),
                            net::IPAddress(192, 168, 1, 10));

  std::optional<network::ResourceRequest> captured_request = CaptureIconRequest(
      web_contents()->GetWeakPtr(), url::Origin::Create(page_url), icon_url);

  ASSERT_TRUE(captured_request.has_value());
  ASSERT_TRUE(captured_request->trusted_params.has_value());
  const network::mojom::ClientSecurityStatePtr& state =
      captured_request->trusted_params->client_security_state;
  ASSERT_TRUE(state);
  EXPECT_EQ(network::mojom::IPAddressSpace::kPublic, state->ip_address_space);
  EXPECT_EQ(network::mojom::LocalNetworkAccessRequestPolicy::kBlock,
            state->local_network_access_request_policy);
}

}  // namespace webapps
