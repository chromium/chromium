// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/sanitized_image/sanitized_image_source.h"

#include <array>
#include <string_view>

#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted_memory.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "base/test/bind.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/with_feature_override.h"
#include "build/build_config.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_profile.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_user_profile.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/testing_profile.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/cookies/site_for_cookies.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_status_code.h"
#include "net/url_request/redirect_info.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/public/mojom/url_response_head.mojom.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/image/image.h"
#include "url/url_util.h"

using data_decoder::mojom::AnimationFramePtr;

namespace {

AnimationFramePtr MakeImageFrame(SkColor color) {
  auto frame = data_decoder::mojom::AnimationFrame::New();

  SkBitmap bitmap;
  bitmap.allocN32Pixels(5, 5);
  bitmap.eraseColor(color);

  frame->bitmap = bitmap;
  frame->duration = base::TimeDelta();

  return frame;
}

}  // namespace

MATCHER_P(MemoryEq, other, "Eq matcher for base::RefCountedMemory contents") {
  return arg->Equals(other);
}

class MockDataDecoderDelegate
    : public SanitizedImageSource::DataDecoderDelegate {
 public:
  MOCK_METHOD(void,
              DecodeImage,
              (const std::string& data,
               SanitizedImageSource::DecodeImageCallback callback));
  MOCK_METHOD(void,
              DecodeAnimation,
              (const std::string& data,
               SanitizedImageSource::DecodeAnimationCallback callback));
};

class SanitizedImageSourceTest : public testing::Test {
 public:
  void SetUp() override {
    profile_ = std::make_unique<TestingProfile>();
    auto data_decoder_delegate = std::make_unique<MockDataDecoderDelegate>();
    mock_data_decoder_delegate_ = data_decoder_delegate.get();
    sanitized_image_source_ = std::make_unique<SanitizedImageSource>(
        profile_.get(),
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_),
        std::move(data_decoder_delegate));
  }

  void TearDown() override {
    mock_data_decoder_delegate_ = nullptr;
    sanitized_image_source_.reset();
    profile_.reset();
    test_url_loader_factory_.ClearResponses();
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  network::TestURLLoaderFactory test_url_loader_factory_{
      /*observe_loader_requests=*/true};
  raw_ptr<MockDataDecoderDelegate> mock_data_decoder_delegate_ = nullptr;
  std::unique_ptr<SanitizedImageSource> sanitized_image_source_;
};

// Verifies that the image source can handle multiple requests in parallel.
TEST_F(SanitizedImageSourceTest, MultiRequest) {
  std::vector<std::tuple<SkColor, std::string, std::string>> data(
      {{SK_ColorRED, "https://foo.com/img.png", "abc"},
       {SK_ColorBLUE, "https://bar.com/img.png", "def"},
       {SK_ColorGREEN, "https://baz.com/img.png", "ghi"}});

  // Set up expectations and mock data.
  base::MockCallback<content::URLDataSource::GotDataCallback> callback;
  for (const auto& datum : data) {
    SkColor color;
    std::string url;
    std::string body;
    std::tie(color, url, body) = datum;
    EXPECT_CALL(*mock_data_decoder_delegate_, DecodeImage(body, testing::_))
        .Times(1)
        .WillOnce([color](const std::string&,
                          SanitizedImageSource::DecodeImageCallback callback) {
          std::move(callback).Run(MakeImageFrame(color)->bitmap);
        });
    auto image = gfx::Image::CreateFrom1xBitmap(MakeImageFrame(color)->bitmap);
    EXPECT_CALL(callback, Run(MemoryEq(image.As1xPNGBytes()))).Times(1);
  }

  // Issue requests.
  for (const auto& datum : data) {
    std::string url;
    std::tie(std::ignore, url, std::ignore) = datum;
    sanitized_image_source_->StartDataRequest(
        GURL(base::StrCat(
            {chrome::kChromeUIImageURL, "?url=", url, "&staticEncode=true"})),
        content::WebContents::Getter(), callback.Get());
  }

  ASSERT_EQ(data.size(),
            static_cast<unsigned long>(test_url_loader_factory_.NumPending()));

  // Answer requests and check correctness.
  for (size_t i = 0; i < data.size(); i++) {
    auto [color, url, body] = data[i];
    auto* request = test_url_loader_factory_.GetPendingRequest(i);
    EXPECT_EQ(network::mojom::CredentialsMode::kOmit,
              request->request.credentials_mode);
    EXPECT_EQ(url, request->request.url);
    test_url_loader_factory_.SimulateResponseWithoutRemovingFromPendingList(
        request, body);
  }

  task_environment_.RunUntilIdle();
}

// Verifies that the image source sends back an empty image in case the external
// image download fails.
TEST_F(SanitizedImageSourceTest, FailedLoad) {
  constexpr char kImageUrl[] = "https://foo.com/img.png";

  // Set up expectations and mock data.
  test_url_loader_factory_.AddResponse(kImageUrl, "", net::HTTP_NOT_FOUND);
  EXPECT_CALL(*mock_data_decoder_delegate_,
              DecodeAnimation(testing::_, testing::_))
      .Times(0);
  base::MockCallback<content::URLDataSource::GotDataCallback> callback;
  EXPECT_CALL(callback, Run(testing::IsNull())).Times(1);

  // Issue request.
  sanitized_image_source_->StartDataRequest(
      GURL(base::StrCat({chrome::kChromeUIImageURL, "?", kImageUrl})),
      content::WebContents::Getter(), callback.Get());
  task_environment_.RunUntilIdle();
}

// Verifies that the image source sends back an error in case the external
// image is served via an HTTP scheme.
TEST_F(SanitizedImageSourceTest, HttpScheme) {
  constexpr char kImageUrl[] = "http://foo.com/img.png";

  // Set up expectations and mock data.
  test_url_loader_factory_.AddResponse(kImageUrl, "abcd");
  EXPECT_CALL(*mock_data_decoder_delegate_,
              DecodeAnimation(testing::_, testing::_))
      .Times(0);
  base::MockCallback<content::URLDataSource::GotDataCallback> callback;
  EXPECT_CALL(callback, Run(testing::IsNull())).Times(1);

  // Issue request.
  sanitized_image_source_->StartDataRequest(
      GURL(base::StrCat({chrome::kChromeUIImageURL, "?", kImageUrl})),
      content::WebContents::Getter(), callback.Get());
  task_environment_.RunUntilIdle();
}

// Verifies that the image source ignores requests with a wrong URL.
TEST_F(SanitizedImageSourceTest, WrongUrl) {
  // Set up expectations and mock data.
  EXPECT_CALL(*mock_data_decoder_delegate_,
              DecodeAnimation(testing::_, testing::_))
      .Times(0);
  base::MockCallback<content::URLDataSource::GotDataCallback> callback;
  EXPECT_CALL(callback, Run(testing::IsNull())).Times(2);

  // Issue request.
  sanitized_image_source_->StartDataRequest(
      GURL("chrome://abc?https://foo.com/img.png"),
      content::WebContents::Getter(), callback.Get());
  sanitized_image_source_->StartDataRequest(
      GURL(base::StrCat({chrome::kChromeUIImageURL, "?abc"})),
      content::WebContents::Getter(), callback.Get());
  task_environment_.RunUntilIdle();

  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
}

// Verifies that in TopChromeWebUIProfile, which is shared by the windows of all
// profiles, an image is downloaded with the network of the user profile of the
// requesting WebContents.
TEST_F(SanitizedImageSourceTest, TopChromeWebUIProfileUsesUserProfile) {
  content::RenderViewHostTestEnabler rvh_test_enabler;
  webui::ScopedTopChromeWebUIProfileForTesting scoped_top_chrome_webui_profile;
  network::TestURLLoaderFactory user_url_loader_factory;
  std::unique_ptr<TestingProfile> user_profile =
      TestingProfile::Builder()
          .SetSharedURLLoaderFactory(
              base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
                  &user_url_loader_factory))
          .Build();
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(
          webui::GetTopChromeWebUIProfile(), /*instance=*/nullptr);
  webui::SetUserProfile(web_contents.get(), user_profile.get());
  SanitizedImageSource source(
      webui::GetTopChromeWebUIProfile(),
      base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
          &test_url_loader_factory_),
      std::make_unique<MockDataDecoderDelegate>());

  source.StartDataRequest(
      GURL(base::StrCat(
          {chrome::kChromeUIImageURL, "?https://foo.com/img.png"})),
      base::BindLambdaForTesting([&] { return web_contents.get(); }),
      base::DoNothing());

  EXPECT_EQ(0, test_url_loader_factory_.NumPending());
  ASSERT_EQ(1, user_url_loader_factory.NumPending());
  EXPECT_EQ(GURL("https://foo.com/img.png"),
            user_url_loader_factory.GetPendingRequest(0)->request.url);
}

// Verifies that the image source sends a Google Photos auth token with its data
// request if and only if asked to by URL specification.
TEST_F(SanitizedImageSourceTest, GooglePhotosImage) {
  constexpr char kImageUrl[] = "https://lh3.googleusercontent.com/img.png";
  base::MockCallback<content::URLDataSource::GotDataCallback> callback;
  signin::IdentityTestEnvironment identity_test_env;
  identity_test_env.MakePrimaryAccountAvailable("test@gmail.com",
                                                signin::ConsentLevel::kSignin);
  sanitized_image_source_->set_identity_manager_for_test(
      identity_test_env.identity_manager());

  // Verify that by default, requests are sent with no auth token.
  sanitized_image_source_->StartDataRequest(
      GURL(base::StrCat({chrome::kChromeUIImageURL, "?", kImageUrl})),
      content::WebContents::Getter(), callback.Get());
  EXPECT_FALSE(identity_test_env.IsAccessTokenRequestPending());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_FALSE(
      test_url_loader_factory_.GetPendingRequest(0)->request.headers.HasHeader(
          net::HttpRequestHeaders::kAuthorization));

  // Encode a URL so that it can be used as a param value.
  url::UriComponentEncoder encoded_url(kImageUrl);
  EXPECT_GT(encoded_url.view().length(), 0u);

  // Verify that param-formatted requests can be sent with auth tokens.
  sanitized_image_source_->StartDataRequest(
      GURL(base::StrCat({chrome::kChromeUIImageURL, "?url=", encoded_url.view(),
                         "&isGooglePhotos=true"})),
      content::WebContents::Getter(), callback.Get());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(identity_test_env.IsAccessTokenRequestPending());
  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "token", base::Time::Max());
  EXPECT_FALSE(identity_test_env.IsAccessTokenRequestPending());
  ASSERT_EQ(2, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(
      test_url_loader_factory_.GetPendingRequest(1)->request.headers.HasHeader(
          net::HttpRequestHeaders::kAuthorization));

  // Verify that param-formatted requests can be sent without auth tokens.
  sanitized_image_source_->StartDataRequest(
      GURL(base::StrCat({chrome::kChromeUIImageURL, "?url=", encoded_url.view(),
                         "&isGooglePhotos=false"})),
      content::WebContents::Getter(), callback.Get());
  EXPECT_FALSE(identity_test_env.IsAccessTokenRequestPending());
  ASSERT_EQ(3, test_url_loader_factory_.NumPending());
  EXPECT_FALSE(
      test_url_loader_factory_.GetPendingRequest(2)->request.headers.HasHeader(
          net::HttpRequestHeaders::kAuthorization));

  sanitized_image_source_->StartDataRequest(
      GURL(base::StrCat(
          {chrome::kChromeUIImageURL, "?url=", encoded_url.view()})),
      content::WebContents::Getter(), callback.Get());
  EXPECT_FALSE(identity_test_env.IsAccessTokenRequestPending());

  ASSERT_EQ(4, test_url_loader_factory_.NumPending());
  EXPECT_FALSE(
      test_url_loader_factory_.GetPendingRequest(3)->request.headers.HasHeader(
          net::HttpRequestHeaders::kAuthorization));

  // Verify that no download is attempted when authentication fails.
  sanitized_image_source_->StartDataRequest(
      GURL(base::StrCat({chrome::kChromeUIImageURL, "?url=", encoded_url.view(),
                         "&isGooglePhotos=true"})),
      content::WebContents::Getter(), callback.Get());
  ASSERT_EQ(4, test_url_loader_factory_.NumPending());
  EXPECT_TRUE(identity_test_env.IsAccessTokenRequestPending());
  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithError(
      GoogleServiceAuthError::CreateRequestCanceled());
  EXPECT_FALSE(identity_test_env.IsAccessTokenRequestPending());
  ASSERT_EQ(4, test_url_loader_factory_.NumPending());

  // Verify that other valid Google Photos hosts also receive auth tokens.
  constexpr auto kValidGooglePhotosUrls = std::to_array<std::string_view>({
      "https://lh3.ggpht.com/img.png",
      "https://lh3.google.com/img.png",
      "https://lh3.googleusercontent.com:443/img.png",
      "https://lh3.photos.google.com/img.png",
      "https://photos.fife.usercontent.google.com/img.png",
      "https://photos.google.com/img.png",
  });
  int expected_pending = 4;
  for (std::string_view valid_url : kValidGooglePhotosUrls) {
    SCOPED_TRACE(valid_url);
    url::UriComponentEncoder encoded_valid_url(valid_url);
    EXPECT_GT(encoded_valid_url.view().length(), 0u);

    sanitized_image_source_->StartDataRequest(
        GURL(base::StrCat({chrome::kChromeUIImageURL, "?url=",
                           encoded_valid_url.view(), "&isGooglePhotos=true"})),
        content::WebContents::Getter(), callback.Get());
    ASSERT_EQ(expected_pending, test_url_loader_factory_.NumPending());
    EXPECT_TRUE(identity_test_env.IsAccessTokenRequestPending());
    identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
        "token", base::Time::Max());
    EXPECT_FALSE(identity_test_env.IsAccessTokenRequestPending());
    expected_pending++;
    ASSERT_EQ(expected_pending, test_url_loader_factory_.NumPending());
    EXPECT_TRUE(
        test_url_loader_factory_.GetPendingRequest(expected_pending - 1)
            ->request.headers.HasHeader(
                net::HttpRequestHeaders::kAuthorization));
  }

  // Verify that no auth token is sent for URLs not served by Google Photos.
  constexpr auto kBadImageUrls = std::to_array<std::string_view>({
      "https://foo.com/img.png",
      "https://www.google.com/img.png",
      "https://www.google.com/url?q=https://foo.com/img.png",
      "https://google.com/img.png",
      "https://drive.google.com/thumbnail",
      "https://googleusercontent.com/img.png",
      "https://.googleusercontent.com/img.png",
      "https://foo.bc.googleusercontent.com/img.png",
      "https://script.googleusercontent.com/img.png",
      "https://foo.usercontent.google.com/img.png",
      "https://fife.usercontent.google.com/img.png",
      "https://.fife.usercontent.google.com/img.png",
      "https://.photos.google.com/img.png",
      "https://evil-lh3.google.com/img.png",
      "https://evil.lh3.google.com/img.png",
      "https://evilgoogleusercontent.com/img.png",
      "https://lh3.googleusercontent.com./img.png",
      "https://lh3.googleusercontent.com:8443/img.png",
      "https://user@lh3.googleusercontent.com/img.png",
      "https://user:pass@lh3.googleusercontent.com/img.png",
      "ftp://lh3.googleusercontent.com/img.png",
  });
  for (std::string_view bad_url : kBadImageUrls) {
    SCOPED_TRACE(bad_url);
    url::UriComponentEncoder encoded_bad_url(bad_url);
    EXPECT_GT(encoded_bad_url.view().length(), 0u);

    sanitized_image_source_->StartDataRequest(
        GURL(base::StrCat({chrome::kChromeUIImageURL, "?url=",
                           encoded_bad_url.view(), "&isGooglePhotos=true"})),
        content::WebContents::Getter(), callback.Get());
    EXPECT_FALSE(identity_test_env.IsAccessTokenRequestPending());
    expected_pending++;
    ASSERT_EQ(expected_pending, test_url_loader_factory_.NumPending());
    EXPECT_FALSE(
        test_url_loader_factory_.GetPendingRequest(expected_pending - 1)
            ->request.headers.HasHeader(
                net::HttpRequestHeaders::kAuthorization));
  }

  // Verify that HTTP Google Photos URLs are rejected without requesting auth
  // tokens.
  {
    constexpr std::string_view kHttpGooglePhotosUrl =
        "http://lh3.googleusercontent.com/img.png";
    url::UriComponentEncoder encoded_http_url(kHttpGooglePhotosUrl);
    EXPECT_GT(encoded_http_url.view().length(), 0u);

    EXPECT_CALL(callback, Run(testing::IsNull())).Times(1);
    sanitized_image_source_->StartDataRequest(
        GURL(base::StrCat({chrome::kChromeUIImageURL, "?url=",
                           encoded_http_url.view(), "&isGooglePhotos=true"})),
        content::WebContents::Getter(), callback.Get());
    EXPECT_FALSE(identity_test_env.IsAccessTokenRequestPending());
    ASSERT_EQ(expected_pending, test_url_loader_factory_.NumPending());
  }
}

// Verifies that the Authorization header is removed when a request is
// redirected.
TEST_F(SanitizedImageSourceTest, GooglePhotosImageRedirectRemovesAuthHeader) {
  constexpr char kImageUrl[] = "https://lh3.googleusercontent.com/img.png";
  base::MockCallback<content::URLDataSource::GotDataCallback> callback;
  signin::IdentityTestEnvironment identity_test_env;
  identity_test_env.MakePrimaryAccountAvailable("test@gmail.com",
                                                signin::ConsentLevel::kSignin);
  sanitized_image_source_->set_identity_manager_for_test(
      identity_test_env.identity_manager());

  url::UriComponentEncoder encoded_url(kImageUrl);
  sanitized_image_source_->StartDataRequest(
      GURL(base::StrCat({chrome::kChromeUIImageURL, "?url=", encoded_url.view(),
                         "&isGooglePhotos=true"})),
      content::WebContents::Getter(), callback.Get());
  EXPECT_TRUE(identity_test_env.IsAccessTokenRequestPending());
  identity_test_env.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "token", base::Time::Max());
  ASSERT_EQ(1, test_url_loader_factory_.NumPending());

  auto* pending_request = test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_TRUE(pending_request);
  ASSERT_TRUE(pending_request->test_url_loader);
  EXPECT_TRUE(pending_request->request.headers.HasHeader(
      net::HttpRequestHeaders::kAuthorization));

  net::RedirectInfo redirect_info;
  redirect_info.status_code = net::HTTP_FOUND;
  redirect_info.new_method = "GET";
  redirect_info.new_url = GURL("https://foo.com/redirected.png");
  pending_request->client->OnReceiveRedirect(
      redirect_info, network::mojom::URLResponseHead::New());
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !pending_request->test_url_loader->follow_redirect_params().empty();
  }));

  const auto& follow_redirect_params =
      pending_request->test_url_loader->follow_redirect_params();
  ASSERT_EQ(1u, follow_redirect_params.size());
  EXPECT_THAT(follow_redirect_params[0].headers_update_params.removed_headers,
              testing::ElementsAre(net::HttpRequestHeaders::kAuthorization));
}

TEST_F(SanitizedImageSourceTest, StaticImage) {
  const std::string test_body = "abc";
  const std::string test_url = "https://foo.com/img.png";

  // Set up expectations and mock data.
  base::MockCallback<content::URLDataSource::GotDataCallback> callback;
  EXPECT_CALL(*mock_data_decoder_delegate_, DecodeImage(test_body, testing::_))
      .Times(1)
      .WillOnce([](const std::string&,
                   SanitizedImageSource::DecodeImageCallback callback) {
        std::move(callback).Run(MakeImageFrame(SK_ColorRED)->bitmap);
      });
  auto image =
      gfx::Image::CreateFrom1xBitmap(MakeImageFrame(SK_ColorRED)->bitmap);
  EXPECT_CALL(callback, Run(MemoryEq(image.As1xPNGBytes()))).Times(1);

  // Issue requests.
  sanitized_image_source_->StartDataRequest(
      GURL(base::StrCat({chrome::kChromeUIImageURL, "?url=", test_url,
                         "&staticEncode=true"})),
      content::WebContents::Getter(), callback.Get());

  // Answer requests and check correctness.
  auto* request = test_url_loader_factory_.GetPendingRequest(0);
  EXPECT_EQ(network::mojom::CredentialsMode::kOmit,
            request->request.credentials_mode);
  EXPECT_EQ(test_url, request->request.url);
  test_url_loader_factory_.SimulateResponseWithoutRemovingFromPendingList(
      request, test_body);

  task_environment_.RunUntilIdle();
}

TEST_F(SanitizedImageSourceTest, StaticImageWithWebPEncode) {
  const std::string test_body = "abc";
  const std::string test_url = "https://foo.com/img.png";

  // Set up expectations and mock data.
  base::MockCallback<content::URLDataSource::GotDataCallback> callback;
  EXPECT_CALL(*mock_data_decoder_delegate_, DecodeImage(test_body, testing::_))
      .Times(1)
      .WillOnce([](const std::string&,
                   SanitizedImageSource::DecodeImageCallback callback) {
        std::move(callback).Run(MakeImageFrame(SK_ColorRED)->bitmap);
      });
  auto image =
      gfx::Image::CreateFrom1xBitmap(MakeImageFrame(SK_ColorRED)->bitmap);
  EXPECT_CALL(callback, Run(testing::_))
      .Times(1)
      .WillOnce([](scoped_refptr<base::RefCountedMemory> bytes) {
        std::string data_string(reinterpret_cast<char const*>(bytes->data()));
        // Make sure the image is encoded into WebP format.
        EXPECT_TRUE(base::StartsWith(data_string, "RIFF"));
      });

  // Issue requests.
  sanitized_image_source_->StartDataRequest(
      GURL(base::StrCat({chrome::kChromeUIImageURL, "?url=", test_url,
                         "&staticEncode=true&encodeType=webp"})),
      content::WebContents::Getter(), callback.Get());

  // Answer requests and check correctness.
  auto* request = test_url_loader_factory_.GetPendingRequest(0);
  EXPECT_EQ(network::mojom::CredentialsMode::kOmit,
            request->request.credentials_mode);
  EXPECT_EQ(test_url, request->request.url);
  test_url_loader_factory_.SimulateResponseWithoutRemovingFromPendingList(
      request, test_body);

  task_environment_.RunUntilIdle();
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(SanitizedImageSourceTest, AnimatedImage) {
  const std::string test_body = "abc";
  const std::string test_url = "https://foo.com/img.png";

  // Set up expectations and mock data.
  base::MockCallback<content::URLDataSource::GotDataCallback> callback;
  EXPECT_CALL(*mock_data_decoder_delegate_,
              DecodeAnimation(test_body, testing::_))
      .Times(1)
      .WillOnce([](const std::string&,
                   SanitizedImageSource::DecodeAnimationCallback callback) {
        std::vector<AnimationFramePtr> frames;
        frames.push_back(MakeImageFrame(SK_ColorRED));
        frames.push_back(MakeImageFrame(SK_ColorBLUE));
        frames.push_back(MakeImageFrame(SK_ColorGREEN));
        std::move(callback).Run(std::move(frames));
      });
  auto image =
      gfx::Image::CreateFrom1xBitmap(MakeImageFrame(SK_ColorRED)->bitmap);
  EXPECT_CALL(callback, Run(testing::_))
      .Times(1)
      .WillOnce([](scoped_refptr<base::RefCountedMemory> bytes) {
        std::string data_string(reinterpret_cast<char const*>(bytes->data()));
        // Make sure the image is encoded into WebP format.
        EXPECT_TRUE(base::StartsWith(data_string, "RIFF"));
      });

  // Issue requests.
  sanitized_image_source_->StartDataRequest(
      GURL(base::StrCat({chrome::kChromeUIImageURL, "?", test_url})),
      content::WebContents::Getter(), callback.Get());

  // Answer requests and check correctness.
  auto* request = test_url_loader_factory_.GetPendingRequest(0);
  EXPECT_EQ(network::mojom::CredentialsMode::kOmit,
            request->request.credentials_mode);
  EXPECT_EQ(test_url, request->request.url);
  test_url_loader_factory_.SimulateResponseWithoutRemovingFromPendingList(
      request, test_body);

  task_environment_.RunUntilIdle();
}
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || \
    BUILDFLAG(IS_LINUX)
TEST_F(SanitizedImageSourceTest, AnimatedImageWithStaticEncode) {
  const std::string test_body = "abc";
  const std::string test_url = "https://foo.com/img.png";

  // Set up expectations and mock data.
  base::MockCallback<content::URLDataSource::GotDataCallback> callback;
  EXPECT_CALL(*mock_data_decoder_delegate_, DecodeImage(test_body, testing::_))
      .Times(1)
      .WillOnce([](const std::string&,
                   SanitizedImageSource::DecodeImageCallback callback) {
        std::move(callback).Run(std::move(MakeImageFrame(SK_ColorRED)->bitmap));
      });
  auto image =
      gfx::Image::CreateFrom1xBitmap(MakeImageFrame(SK_ColorRED)->bitmap);
  // Make sure the image is encoded into static PNG bytes.
  EXPECT_CALL(callback, Run(MemoryEq(image.As1xPNGBytes()))).Times(1);

  // Issue requests.
  sanitized_image_source_->StartDataRequest(
      GURL(base::StrCat({chrome::kChromeUIImageURL, "?url=", test_url,
                         "&staticEncode=true"})),
      content::WebContents::Getter(), callback.Get());

  // Answer requests and check correctness.
  auto* request = test_url_loader_factory_.GetPendingRequest(0);
  EXPECT_EQ(network::mojom::CredentialsMode::kOmit,
            request->request.credentials_mode);
  EXPECT_EQ(test_url, request->request.url);
  test_url_loader_factory_.SimulateResponseWithoutRemovingFromPendingList(
      request, test_body);

  task_environment_.RunUntilIdle();
}
#endif  // BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) ||
        // BUILDFLAG(IS_LINUX)

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)
TEST_F(SanitizedImageSourceTest, AnimatedImageWithStaticEncodeFalse) {
  const std::string test_body = "abc";
  const std::string test_url = "https://foo.com/img.png";

  // Set up expectations and mock data.
  base::RunLoop run_loop;
  base::MockCallback<content::URLDataSource::GotDataCallback> callback;
  EXPECT_CALL(*mock_data_decoder_delegate_,
              DecodeAnimation(test_body, testing::_))
      .Times(1)
      .WillOnce([](const std::string&,
                   SanitizedImageSource::DecodeAnimationCallback callback) {
        std::vector<AnimationFramePtr> frames;
        frames.push_back(MakeImageFrame(SK_ColorRED));
        frames.push_back(MakeImageFrame(SK_ColorBLUE));
        frames.push_back(MakeImageFrame(SK_ColorGREEN));
        std::move(callback).Run(std::move(frames));
      });
  auto image =
      gfx::Image::CreateFrom1xBitmap(MakeImageFrame(SK_ColorRED)->bitmap);
  EXPECT_CALL(callback, Run(testing::_))
      .Times(1)
      .WillOnce([&run_loop](scoped_refptr<base::RefCountedMemory> bytes) {
        std::string data_string(reinterpret_cast<char const*>(bytes->data()));
        // Make sure the image is encoded into WebP format.
        EXPECT_TRUE(base::StartsWith(data_string, "RIFF"));
        run_loop.Quit();
      });

  // Issue requests.
  sanitized_image_source_->StartDataRequest(
      GURL(base::StrCat({chrome::kChromeUIImageURL, "?url=", test_url,
                         "&staticEncode=false"})),
      content::WebContents::Getter(), callback.Get());

  // Answer requests and check correctness.
  auto* request = test_url_loader_factory_.GetPendingRequest(0);
  EXPECT_EQ(network::mojom::CredentialsMode::kOmit,
            request->request.credentials_mode);
  EXPECT_EQ(test_url, request->request.url);
  test_url_loader_factory_.SimulateResponseWithoutRemovingFromPendingList(
      request, test_body);

  run_loop.Run();
}

#endif  // BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_LINUX)

TEST_F(SanitizedImageSourceTest, DriveThumbnailIncludesSiteForCookies) {
  const GURL test_url("https://drive.google.com/thumbnail?sz=w320&id=abc123");
  base::MockCallback<content::URLDataSource::GotDataCallback> callback;

  sanitized_image_source_->StartDataRequest(
      GURL(base::StrCat({chrome::kChromeUIImageURL, "?", test_url.spec()})),
      content::WebContents::Getter(), callback.Get());

  auto* request = test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_TRUE(request);
  EXPECT_EQ(test_url, request->request.url);
  EXPECT_EQ(network::mojom::CredentialsMode::kInclude,
            request->request.credentials_mode);
  EXPECT_TRUE(request->request.site_for_cookies.IsEquivalent(
      net::SiteForCookies::FromUrl(test_url)));
}

TEST_F(SanitizedImageSourceTest, DriveNonThumbnailOmitsCredentials) {
  const GURL test_url("https://drive.google.com/drive/my-drive");
  base::MockCallback<content::URLDataSource::GotDataCallback> callback;

  sanitized_image_source_->StartDataRequest(
      GURL(base::StrCat({chrome::kChromeUIImageURL, "?", test_url.spec()})),
      content::WebContents::Getter(), callback.Get());

  auto* request = test_url_loader_factory_.GetPendingRequest(0);
  ASSERT_TRUE(request);
  EXPECT_EQ(test_url, request->request.url);
  EXPECT_EQ(network::mojom::CredentialsMode::kOmit,
            request->request.credentials_mode);
  EXPECT_TRUE(request->request.site_for_cookies.IsNull());
}
