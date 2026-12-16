// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/media_router/browser/mirroring_to_flinging_switcher.h"

#include "components/media_router/browser/media_router_factory.h"
#include "components/media_router/browser/presentation/web_contents_presentation_manager.h"
#include "components/media_router/browser/test/mock_media_router.h"
#include "content/public/browser/presentation_request.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_browser_context.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

using testing::_;

namespace media_router {

namespace {

constexpr char kOriginUrl[] = "https://origin.example/";
constexpr char kOtherOriginUrl[] = "https://evil.example/";
constexpr char kCastAppUrl[] = "cast:ABCDEFGH?clientId=12345";
constexpr char kCastAppUrl2[] = "cast:BBBBBBBB?clientId=12345";
constexpr char kLegacyCastAppUrl[] =
    "https://google.com/cast#__castAppId__=ABCDEFGH/__castClientId__=12345";
constexpr char kCastStreamingAudioVideoUrl[] = "cast:0F5096E8?clientId=12345";
constexpr char kCastStreamingAudioOnlyUrl[] = "cast:85CDB22F?clientId=12345";
constexpr char kHttpsPresentationUrl[] = "https://defaultpresentation.com/";

}  // namespace

class TestMediaRouterFactory : public MediaRouterFactory {
 public:
  TestMediaRouterFactory() = default;
  ~TestMediaRouterFactory() override = default;

  void ShutdownForBrowserContext(content::BrowserContext* context) {
    BrowserContextShutdown(context);
    BrowserContextDestroyed(context);
  }

  MOCK_METHOD(std::unique_ptr<KeyedService>,
              BuildServiceInstanceForBrowserContext,
              (content::BrowserContext * context),
              (const));
};

class TestWebContentsPresentationManager
    : public WebContentsPresentationManager {
 public:
  TestWebContentsPresentationManager() = default;
  ~TestWebContentsPresentationManager() override = default;

  void SetDefaultPresentationRequest(
      const content::PresentationRequest& request) {
    default_presentation_request_ = request;
  }

  bool HasDefaultPresentationRequest() const override {
    return default_presentation_request_.has_value();
  }

  const content::PresentationRequest& GetDefaultPresentationRequest()
      const override {
    return *default_presentation_request_;
  }

  base::WeakPtr<media_router::WebContentsPresentationManager> GetWeakPtr()
      override {
    return weak_factory_.GetWeakPtr();
  }

  // Not relevant for this test.
  void AddObserver(content::PresentationObserver* observer) override {}
  void RemoveObserver(content::PresentationObserver* observer) override {}
  std::vector<MediaRoute> GetMediaRoutes() override { return {}; }
  void OnPresentationResponse(
      const content::PresentationRequest& presentation_request,
      mojom::RoutePresentationConnectionPtr connection,
      const RouteRequestResult& result) override {}

 private:
  std::optional<content::PresentationRequest> default_presentation_request_;
  base::WeakPtrFactory<TestWebContentsPresentationManager> weak_factory_{this};
};

class MirroringToFlingingSwitcherTest : public testing::Test {
 public:
  MirroringToFlingingSwitcherTest() = default;

  ~MirroringToFlingingSwitcherTest() override {
    media_router_factory_.ShutdownForBrowserContext(&browser_context_);
  }

  void SetUp() override {
    media_router_ = static_cast<MockMediaRouter*>(
        media_router_factory_.SetTestingFactoryAndUse(
            &browser_context_, base::BindRepeating(&MockMediaRouter::Create)));
    ASSERT_TRUE(
        MediaRouterFactory::GetApiForBrowserContextIfExists(&browser_context_));

    web_contents_ = content::WebContentsTester::CreateTestWebContents(
        &browser_context_, nullptr);
    content::WebContentsTester::For(web_contents_.get())
        ->NavigateAndCommit(GURL(kOriginUrl));

    presentation_manager_ =
        std::make_unique<TestWebContentsPresentationManager>();
    media_router::WebContentsPresentationManager::SetTestInstance(
        presentation_manager_.get());
  }

  void TearDown() override {
    media_router::WebContentsPresentationManager::SetTestInstance(nullptr);
  }

  content::FrameTreeNodeId GetNewTabSource() {
    return web_contents_->GetPrimaryMainFrame()->GetFrameTreeNodeId();
  }

  url::Origin GetOrigin() const {
    return url::Origin::Create(GURL(kOriginUrl));
  }

  void SetDefaultPresentationUrls(const std::vector<GURL>& urls,
                                  const url::Origin& origin) {
    content::PresentationRequest presentation_request(
        web_contents_->GetPrimaryMainFrame()->GetGlobalId(), urls, origin);
    presentation_manager_->SetDefaultPresentationRequest(presentation_request);
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  content::TestBrowserContext browser_context_;
  TestMediaRouterFactory media_router_factory_;
  raw_ptr<MockMediaRouter, DanglingUntriaged> media_router_ = nullptr;
  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<TestWebContentsPresentationManager> presentation_manager_;
};

TEST_F(MirroringToFlingingSwitcherTest, SwitchToFlingingFaliure) {
  // No switch to flinging is expected as DefaultPresentationRequest is not set.
  EXPECT_CALL(*media_router_, JoinRoute).Times(0);
  SwitchToFlingingIfPossible(GetNewTabSource());
}

// This test checks if a request for switching to flinging is sent. It doesn't
// actually verify if the flinging session started.
TEST_F(MirroringToFlingingSwitcherTest, SwitchToFlinging) {
  const url::Origin origin = GetOrigin();
  SetDefaultPresentationUrls({GURL(kCastAppUrl)}, origin);

  ASSERT_TRUE(presentation_manager_->HasDefaultPresentationRequest());
  const auto source_id =
      MediaSource::ForPresentationUrl(GURL(kCastAppUrl)).id();
  EXPECT_CALL(*media_router_,
              JoinRoute(source_id, kAutoJoinPresentationId, origin,
                        web_contents_.get(), _, base::TimeDelta()));

  // Switch to flinging request is expected to be sent.
  SwitchToFlingingIfPossible(GetNewTabSource());
}

TEST_F(MirroringToFlingingSwitcherTest, SwitchToFlingingRejectsNonCastUrl) {
  SetDefaultPresentationUrls({GURL(kHttpsPresentationUrl)}, GetOrigin());
  EXPECT_CALL(*media_router_, JoinRoute).Times(0);
  SwitchToFlingingIfPossible(GetNewTabSource());
}

TEST_F(MirroringToFlingingSwitcherTest, SwitchToFlingingRejectsStreamingApp) {
  SetDefaultPresentationUrls(
      {GURL(kCastStreamingAudioVideoUrl), GURL(kCastStreamingAudioOnlyUrl)},
      GetOrigin());
  EXPECT_CALL(*media_router_, JoinRoute).Times(0);
  SwitchToFlingingIfPossible(GetNewTabSource());
}

TEST_F(MirroringToFlingingSwitcherTest,
       SwitchToFlingingPicksFirstEligibleCastUrl) {
  const url::Origin origin = GetOrigin();
  SetDefaultPresentationUrls(
      {GURL(kHttpsPresentationUrl), GURL(kCastStreamingAudioVideoUrl),
       GURL(kCastAppUrl)},
      origin);
  const auto source_id =
      MediaSource::ForPresentationUrl(GURL(kCastAppUrl)).id();
  EXPECT_CALL(*media_router_,
              JoinRoute(source_id, kAutoJoinPresentationId, origin,
                        web_contents_.get(), _, base::TimeDelta()));
  SwitchToFlingingIfPossible(GetNewTabSource());
}

TEST_F(MirroringToFlingingSwitcherTest,
       SwitchToFlingingRejectsDefaultRequestFromOtherOrigin) {
  // The default request's origin doesn't match the committed primary main
  // frame origin.
  SetDefaultPresentationUrls({GURL(kCastAppUrl)},
                             url::Origin::Create(GURL(kOtherOriginUrl)));
  EXPECT_CALL(*media_router_, JoinRoute).Times(0);
  SwitchToFlingingIfPossible(GetNewTabSource());
}

TEST_F(MirroringToFlingingSwitcherTest, SwitchToFlingingRejectsSubframe) {
  SetDefaultPresentationUrls({GURL(kCastAppUrl)}, GetOrigin());
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(web_contents_->GetPrimaryMainFrame())
          ->AppendChild("subframe");
  ASSERT_TRUE(subframe);
  EXPECT_CALL(*media_router_, JoinRoute).Times(0);
  SwitchToFlingingIfPossible(subframe->GetFrameTreeNodeId());
}

TEST_F(MirroringToFlingingSwitcherTest,
       CanSwitchMirroringToFlingingAllowsMatchingAppId) {
  const url::Origin origin = GetOrigin();
  SetDefaultPresentationUrls({GURL(kCastAppUrl)}, origin);

  EXPECT_TRUE(CanSwitchMirroringToFlinging(
      MediaSource::ForPresentationUrl(GURL(kCastAppUrl)).id(), origin,
      GetNewTabSource()));
  EXPECT_TRUE(CanSwitchMirroringToFlinging(
      MediaSource::ForPresentationUrl(GURL(kLegacyCastAppUrl)).id(), origin,
      GetNewTabSource()));
}

TEST_F(MirroringToFlingingSwitcherTest,
       CanSwitchMirroringToFlingingRejectsMissingDefaultRequest) {
  EXPECT_FALSE(CanSwitchMirroringToFlinging(
      MediaSource::ForPresentationUrl(GURL(kCastAppUrl)).id(), GetOrigin(),
      GetNewTabSource()));
}

TEST_F(MirroringToFlingingSwitcherTest,
       CanSwitchMirroringToFlingingRejectsMismatchedAppId) {
  const url::Origin origin = GetOrigin();
  SetDefaultPresentationUrls({GURL(kCastAppUrl)}, origin);

  EXPECT_FALSE(CanSwitchMirroringToFlinging(
      MediaSource::ForPresentationUrl(GURL(kCastAppUrl2)).id(), origin,
      GetNewTabSource()));
}

TEST_F(MirroringToFlingingSwitcherTest,
       CanSwitchMirroringToFlingingRejectsMismatchedOrOpaqueOrigin) {
  const url::Origin origin = GetOrigin();
  const url::Origin other_origin = url::Origin::Create(GURL(kOtherOriginUrl));
  SetDefaultPresentationUrls({GURL(kCastAppUrl)}, origin);

  EXPECT_FALSE(CanSwitchMirroringToFlinging(
      MediaSource::ForPresentationUrl(GURL(kCastAppUrl)).id(), other_origin,
      GetNewTabSource()));
  EXPECT_FALSE(CanSwitchMirroringToFlinging(
      MediaSource::ForPresentationUrl(GURL(kCastAppUrl)).id(), url::Origin(),
      GetNewTabSource()));

  // Also reject when the default request origin doesn't match the committed
  // primary main frame origin.
  SetDefaultPresentationUrls({GURL(kCastAppUrl)}, other_origin);
  EXPECT_FALSE(CanSwitchMirroringToFlinging(
      MediaSource::ForPresentationUrl(GURL(kCastAppUrl)).id(), origin,
      GetNewTabSource()));
}

TEST_F(MirroringToFlingingSwitcherTest,
       CanSwitchMirroringToFlingingRejectsSubframe) {
  const url::Origin origin = GetOrigin();
  SetDefaultPresentationUrls({GURL(kCastAppUrl)}, origin);

  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(web_contents_->GetPrimaryMainFrame())
          ->AppendChild("subframe");
  ASSERT_TRUE(subframe);
  EXPECT_FALSE(CanSwitchMirroringToFlinging(
      MediaSource::ForPresentationUrl(GURL(kCastAppUrl)).id(), origin,
      subframe->GetFrameTreeNodeId()));
}

TEST_F(MirroringToFlingingSwitcherTest,
       CanSwitchMirroringToFlingingRejectsNonCastAndStreamingSources) {
  const url::Origin origin = GetOrigin();
  SetDefaultPresentationUrls(
      {GURL(kHttpsPresentationUrl), GURL(kCastStreamingAudioVideoUrl),
       GURL(kCastStreamingAudioOnlyUrl), GURL(kCastAppUrl)},
      origin);

  EXPECT_FALSE(CanSwitchMirroringToFlinging(
      MediaSource::ForPresentationUrl(GURL(kHttpsPresentationUrl)).id(), origin,
      GetNewTabSource()));
  EXPECT_FALSE(CanSwitchMirroringToFlinging(
      MediaSource::ForPresentationUrl(GURL(kCastStreamingAudioVideoUrl)).id(),
      origin, GetNewTabSource()));
  EXPECT_FALSE(CanSwitchMirroringToFlinging(
      MediaSource::ForPresentationUrl(GURL(kCastStreamingAudioOnlyUrl)).id(),
      origin, GetNewTabSource()));
}

}  // namespace media_router
