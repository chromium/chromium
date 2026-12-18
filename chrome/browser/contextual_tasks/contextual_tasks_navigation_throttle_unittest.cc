// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_navigation_throttle.h"

#include <optional>

#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_test_base.h"
#include "chrome/browser/contextual_tasks/guest_opener_user_data.h"
#include "components/contextual_tasks/public/features.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/mock_navigation_throttle_registry.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/url_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

using testing::_;
using testing::Return;

namespace contextual_tasks {

class ContextualTasksNavigationThrottleTest
    : public ContextualTasksUiServiceTestBase {};

TEST_F(ContextualTasksNavigationThrottleTest,
       BrowserInitiated_UntrustedParamNotAppended) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kContextualTasks}, {});
  GURL ai_url(kAiPageUrl);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  content::MockNavigationHandle handle(ai_url,
                                       web_contents->GetPrimaryMainFrame());
  handle.set_is_in_primary_main_frame(true);
  handle.set_is_renderer_initiated(false);
  handle.set_source_site_instance(nullptr);

  content::MockNavigationThrottleRegistry registry(
      &handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  ContextualTasksNavigationThrottle::MaybeCreateAndAdd(registry);

  ASSERT_EQ(1u, registry.throttles().size());
  auto* throttle = static_cast<ContextualTasksNavigationThrottle*>(
      registry.throttles().back().get());

  base::RunLoop run_loop;
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _, _, _))
      .WillOnce([&](const GURL& intercepted_url,
                    base::WeakPtr<tabs::TabInterface> tab, bool is_to_new_tab,
                    ui::PageTransition) {
        std::string value;
        EXPECT_FALSE(
            net::GetValueForKeyInQuery(intercepted_url, "cru", &value));
        run_loop.Quit();
      });

  EXPECT_EQ(content::NavigationThrottle::CANCEL,
            throttle->WillStartRequest().action());
  run_loop.Run();
}

TEST_F(ContextualTasksNavigationThrottleTest,
       ProcessNavigation_AboutBlank_Proceeds) {
  GURL about_blank_url("about:blank");
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  content::MockNavigationHandle handle(about_blank_url,
                                       web_contents->GetPrimaryMainFrame());
  handle.set_is_in_primary_main_frame(true);

  content::MockNavigationThrottleRegistry registry(
      &handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  ContextualTasksNavigationThrottle::MaybeCreateAndAdd(registry);

  ASSERT_EQ(1u, registry.throttles().size());
  auto* throttle = static_cast<ContextualTasksNavigationThrottle*>(
      registry.throttles().back().get());

  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillStartRequest().action());
}

TEST_F(ContextualTasksNavigationThrottleTest,
       ProcessNavigation_DataUrl_Proceeds) {
  GURL data_url("data:text/html,test");
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));

  content::MockNavigationHandle handle(data_url,
                                       web_contents->GetPrimaryMainFrame());
  handle.set_is_in_primary_main_frame(true);

  content::MockNavigationThrottleRegistry registry(
      &handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  ContextualTasksNavigationThrottle::MaybeCreateAndAdd(registry);

  ASSERT_EQ(1u, registry.throttles().size());
  auto* throttle = static_cast<ContextualTasksNavigationThrottle*>(
      registry.throttles().back().get());

  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillStartRequest().action());
}

TEST_F(ContextualTasksNavigationThrottleTest,
       ProcessNavigation_GuestOpener_RendererInitiated_Cancelled) {
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  GuestOpenerUserData::CreateForWebContents(web_contents.get());

  // Test with arbitrary URL.
  {
    content::MockNavigationHandle handle(
        GURL("https://attacker.example/persist.html"),
        web_contents->GetPrimaryMainFrame());
    handle.set_is_in_primary_main_frame(true);
    handle.set_is_renderer_initiated(true);

    content::MockNavigationThrottleRegistry registry(
        &handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    ContextualTasksNavigationThrottle::MaybeCreateAndAdd(registry);

    ASSERT_EQ(1u, registry.throttles().size());
    auto* throttle = static_cast<ContextualTasksNavigationThrottle*>(
        registry.throttles().back().get());

    EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
              throttle->WillStartRequest().action());
    EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
              throttle->WillRedirectRequest().action());
    EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
              throttle->WillCommitWithoutUrlLoader().action());
  }

  // Test with about:blank when renderer-initiated.
  {
    content::MockNavigationHandle handle(GURL("about:blank"),
                                         web_contents->GetPrimaryMainFrame());
    handle.set_is_in_primary_main_frame(true);
    handle.set_is_renderer_initiated(true);

    content::MockNavigationThrottleRegistry registry(
        &handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    ContextualTasksNavigationThrottle::MaybeCreateAndAdd(registry);

    ASSERT_EQ(1u, registry.throttles().size());
    auto* throttle = static_cast<ContextualTasksNavigationThrottle*>(
        registry.throttles().back().get());

    EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
              throttle->WillStartRequest().action());
    EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
              throttle->WillRedirectRequest().action());
    EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
              throttle->WillCommitWithoutUrlLoader().action());
  }

  // Test with data: URL when renderer-initiated.
  {
    content::MockNavigationHandle handle(GURL("data:text/html,test"),
                                         web_contents->GetPrimaryMainFrame());
    handle.set_is_in_primary_main_frame(true);
    handle.set_is_renderer_initiated(true);

    content::MockNavigationThrottleRegistry registry(
        &handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    ContextualTasksNavigationThrottle::MaybeCreateAndAdd(registry);

    ASSERT_EQ(1u, registry.throttles().size());
    auto* throttle = static_cast<ContextualTasksNavigationThrottle*>(
        registry.throttles().back().get());

    EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
              throttle->WillStartRequest().action());
    EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
              throttle->WillRedirectRequest().action());
    EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
              throttle->WillCommitWithoutUrlLoader().action());
  }
}

TEST_F(ContextualTasksNavigationThrottleTest,
       ProcessNavigation_GuestOpener_BrowserInitiated_AboutBlankProceeds) {
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  GuestOpenerUserData::CreateForWebContents(web_contents.get());

  content::MockNavigationHandle handle(GURL("about:blank"),
                                       web_contents->GetPrimaryMainFrame());
  handle.set_is_in_primary_main_frame(true);
  handle.set_is_renderer_initiated(false);

  content::MockNavigationThrottleRegistry registry(
      &handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  ContextualTasksNavigationThrottle::MaybeCreateAndAdd(registry);

  ASSERT_EQ(1u, registry.throttles().size());
  auto* throttle = static_cast<ContextualTasksNavigationThrottle*>(
      registry.throttles().back().get());

  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillStartRequest().action());
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillRedirectRequest().action());
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillCommitWithoutUrlLoader().action());
}

TEST_F(ContextualTasksNavigationThrottleTest,
       ProcessNavigation_GuestOpener_BrowserInitiated_OtherUrlCancelled) {
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  GuestOpenerUserData::CreateForWebContents(web_contents.get());

  content::MockNavigationHandle handle(GURL("https://example.com"),
                                       web_contents->GetPrimaryMainFrame());
  handle.set_is_in_primary_main_frame(true);
  handle.set_is_renderer_initiated(false);

  content::MockNavigationThrottleRegistry registry(
      &handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  ContextualTasksNavigationThrottle::MaybeCreateAndAdd(registry);

  ASSERT_EQ(1u, registry.throttles().size());
  auto* throttle = static_cast<ContextualTasksNavigationThrottle*>(
      registry.throttles().back().get());

  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillStartRequest().action());
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillRedirectRequest().action());
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillCommitWithoutUrlLoader().action());
}

TEST_F(ContextualTasksNavigationThrottleTest,
       MaybeCreateAndAdd_GuestOpener_AddedEvenIfSubframe) {
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  GuestOpenerUserData::CreateForWebContents(web_contents.get());

  content::RenderFrameHostTester* rfh_tester =
      content::RenderFrameHostTester::For(web_contents->GetPrimaryMainFrame());
  rfh_tester->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* child_rfh = rfh_tester->AppendChild("subframe");
  content::MockNavigationHandle handle(GURL("https://attacker.example"),
                                       child_rfh);
  handle.set_is_renderer_initiated(true);
  ASSERT_FALSE(handle.IsInOutermostMainFrame());

  content::MockNavigationThrottleRegistry registry(
      &handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  ContextualTasksNavigationThrottle::MaybeCreateAndAdd(registry);

  ASSERT_EQ(1u, registry.throttles().size());
  auto* throttle = static_cast<ContextualTasksNavigationThrottle*>(
      registry.throttles().back().get());

  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillStartRequest().action());
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillCommitWithoutUrlLoader().action());

  // Verify that a standard non-guest WebContents subframe does not get the
  // throttle.
  auto non_guest_wc = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::RenderFrameHostTester* non_guest_rfh_tester =
      content::RenderFrameHostTester::For(non_guest_wc->GetPrimaryMainFrame());
  non_guest_rfh_tester->InitializeRenderFrameIfNeeded();
  content::RenderFrameHost* non_guest_child_rfh =
      non_guest_rfh_tester->AppendChild("subframe");
  content::MockNavigationHandle non_guest_handle(
      GURL("https://attacker.example"), non_guest_child_rfh);
  non_guest_handle.set_is_renderer_initiated(true);
  ASSERT_FALSE(non_guest_handle.IsInOutermostMainFrame());

  content::MockNavigationThrottleRegistry non_guest_registry(
      &non_guest_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  ContextualTasksNavigationThrottle::MaybeCreateAndAdd(non_guest_registry);
  EXPECT_TRUE(non_guest_registry.throttles().empty());
}

TEST_F(ContextualTasksNavigationThrottleTest,
       ProcessNavigation_ValidatesAndConsumesTransientUserActivation) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksSidePanelRearchitecture}, {});

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));

  auto panel_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  service_for_nav_->SetSidePanelWebContentsForTesting(panel_contents.get());

  content::RenderFrameHost* rfh = panel_contents->GetPrimaryMainFrame();
  GURL citation_url("https://example.com/article#:~:text=sample+text");

  // Helper to run a renderer-initiated navigation claiming HasUserGesture=true
  // and verify whether OpenUrl is invoked (and with user_gesture=true).
  auto run_nav_expecting_open_url = [&](bool expect_open_url) {
    content::MockNavigationHandle handle(citation_url, rfh);
    handle.set_is_in_primary_main_frame(true);
    handle.set_is_renderer_initiated(true);
    ON_CALL(handle, HasUserGesture()).WillByDefault(Return(true));
    handle.set_initiator_frame_token(&rfh->GetFrameToken());
    handle.set_initiator_process_id(rfh->GetProcess()->GetID());

    content::MockNavigationThrottleRegistry registry(
        &handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    ContextualTasksNavigationThrottle::MaybeCreateAndAdd(registry);
    EXPECT_EQ(1u, registry.throttles().size());
    auto* throttle = static_cast<ContextualTasksNavigationThrottle*>(
        registry.throttles().back().get());

    if (expect_open_url) {
      base::RunLoop run_loop;
      EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _))
          .WillOnce([&](const content::OpenURLParams& url_params,
                        const blink::mojom::WindowFeatures&,
                        base::WeakPtr<BrowserWindowInterface>) {
            EXPECT_TRUE(url_params.user_gesture);
            run_loop.Quit();
          });
      EXPECT_EQ(content::NavigationThrottle::CANCEL,
                throttle->WillStartRequest().action());
      run_loop.Run();
    } else {
      EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _)).Times(0);
      EXPECT_EQ(content::NavigationThrottle::CANCEL,
                throttle->WillStartRequest().action());
      base::RunLoop run_loop;
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, run_loop.QuitClosure());
      run_loop.Run();
    }
    testing::Mock::VerifyAndClearExpectations(service_for_nav_.get());
  };

  // 1. Forged HasUserGesture=true without browser-tracked transient activation
  // must be cleared to false and blocked without calling OpenUrl.
  ASSERT_FALSE(rfh->HasTransientUserActivation());
  run_nav_expecting_open_url(/*expect_open_url=*/false);

  // 2. With genuine transient user activation, user_gesture stays true,
  // OpenUrl is invoked, and activation is consumed on interception.
  content::RenderFrameHostTester::For(rfh)->SimulateUserActivation();
  ASSERT_TRUE(rfh->HasTransientUserActivation());
  run_nav_expecting_open_url(/*expect_open_url=*/true);
  EXPECT_FALSE(rfh->HasTransientUserActivation());

  // 3. Replaying a second navigation without a new user gesture must be
  // blocked without calling OpenUrl.
  run_nav_expecting_open_url(/*expect_open_url=*/false);

  // 4. Simulate a main-frame link click where Blink's
  // FrameLoader::StartNavigation() already consumed transient user activation
  // before BeginNavigation reached the browser, leaving only a recent
  // browser-verified interaction on the WebContents. The first navigation must
  // succeed and consume that interaction; a replay must be blocked.
  content::WebContentsTester::For(panel_contents.get())
      ->TestDidReceiveMouseDownEvent();
  content::RenderFrameHostTester::For(rfh)->SimulateUserActivation();
  EXPECT_TRUE(rfh->ConsumeTransientUserActivation());
  ASSERT_FALSE(rfh->HasTransientUserActivation());
  ASSERT_TRUE(panel_contents->HasRecentInteraction());

  run_nav_expecting_open_url(/*expect_open_url=*/true);
  run_nav_expecting_open_url(/*expect_open_url=*/false);
}

}  // namespace contextual_tasks
