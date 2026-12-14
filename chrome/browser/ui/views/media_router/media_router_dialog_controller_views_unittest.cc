// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/media_router/media_router_dialog_controller_views.h"

#include <memory>

#include "base/functional/bind.h"
#include "build/build_config.h"
#include "chrome/browser/media/router/chrome_media_router_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/media_router/media_router_ui_service.h"
#include "chrome/browser/ui/media_router/media_router_ui_service_factory.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/media_router/browser/media_router_metrics.h"
#include "components/media_router/browser/test/mock_media_router.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/test/mock_callback.h"
#include "components/media_router/browser/presentation/start_presentation_context.h"
#include "content/public/browser/presentation_request.h"
#include "content/public/browser/render_frame_host.h"
#include "url/gurl.h"
#include "url/origin.h"
#endif  // !BUILDFLAG(IS_CHROMEOS)

namespace media_router {

namespace {

#if !BUILDFLAG(IS_CHROMEOS)
using ::testing::_;
#endif  // !BUILDFLAG(IS_CHROMEOS)

class MockWebContentsDelegate : public content::WebContentsDelegate {
 public:
  MockWebContentsDelegate() = default;
  ~MockWebContentsDelegate() override = default;

  MOCK_METHOD(void, ActivateContents, (content::WebContents*), (override));
};

}  // namespace

class MediaRouterDialogControllerViewsUnitTest
    : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    ChromeMediaRouterFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating(&MockMediaRouter::Create));
    MediaRouterUIServiceFactory::GetInstance()->SetTestingFactory(
        profile(), base::BindRepeating([](content::BrowserContext* context)
                                           -> std::unique_ptr<KeyedService> {
          return std::make_unique<MediaRouterUIService>(
              Profile::FromBrowserContext(context), nullptr);
        }));

    web_contents()->SetDelegate(&web_contents_delegate_);
    MediaRouterDialogControllerViews::CreateForWebContents(web_contents());
  }

  void TearDown() override {
    if (web_contents()) {
      web_contents()->SetDelegate(nullptr);
    }
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  MediaRouterDialogControllerViews* controller() {
    return MediaRouterDialogControllerViews::FromWebContents(web_contents());
  }

#if !BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<StartPresentationContext> CreateStartPresentationContext(
      content::PresentationConnectionErrorCallback error_cb) {
    return std::make_unique<StartPresentationContext>(
        content::PresentationRequest(
            web_contents()->GetPrimaryMainFrame()->GetGlobalId(),
            {GURL("https://example.com")},
            url::Origin::Create(GURL("https://example.com"))),
        base::DoNothing(), std::move(error_cb));
  }
#endif  // !BUILDFLAG(IS_CHROMEOS)

  MockWebContentsDelegate web_contents_delegate_;
};

TEST_F(MediaRouterDialogControllerViewsUnitTest,
       ShowMediaRouterDialogDestroysWebContentsDuringActivate) {
  EXPECT_CALL(web_contents_delegate_, ActivateContents(web_contents()))
      .WillOnce([this](content::WebContents*) { DeleteContents(); });

  ASSERT_TRUE(controller());
  EXPECT_FALSE(controller()->ShowMediaRouterDialog(
      MediaRouterDialogActivationLocation::TOOLBAR));
  EXPECT_EQ(web_contents(), nullptr);
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(MediaRouterDialogControllerViewsUnitTest,
       ShowDialogForPresentationDestroysWebContentsDuringActivate) {
  base::MockCallback<content::PresentationConnectionErrorCallback> error_cb;
  EXPECT_CALL(error_cb, Run(_)).Times(1);
  EXPECT_CALL(web_contents_delegate_, ActivateContents(web_contents()))
      .WillOnce([this](content::WebContents*) { DeleteContents(); });

  ASSERT_TRUE(controller());
  EXPECT_FALSE(controller()->ShowMediaRouterDialogForPresentation(
      CreateStartPresentationContext(error_cb.Get())));
  EXPECT_EQ(web_contents(), nullptr);
}

TEST_F(MediaRouterDialogControllerViewsUnitTest,
       ShowDialogForPresentationWithNullDelegate) {
  web_contents()->SetDelegate(nullptr);

  ASSERT_TRUE(controller());
  EXPECT_TRUE(controller()->ShowMediaRouterDialogForPresentation(
      CreateStartPresentationContext(base::DoNothing())));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // namespace media_router
