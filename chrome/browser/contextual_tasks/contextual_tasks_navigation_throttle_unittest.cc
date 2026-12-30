// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_navigation_throttle.h"

#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_test_base.h"
#include "chrome/browser/contextual_tasks/guest_opener_user_data.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_panel_controller.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/webui_url_constants.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/contextual_search/mock_contextual_search_context_controller.h"
#include "components/contextual_search/mock_contextual_search_session_handle.h"
#include "components/contextual_tasks/public/features.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/frame_type.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/mock_navigation_throttle_registry.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "net/base/url_util.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "url/gurl.h"
#include "url/origin.h"

using testing::_;
using testing::Return;

namespace contextual_tasks {

class ContextualTasksNavigationThrottleTest
    : public ContextualTasksUiServiceTestBase {};

TEST_F(ContextualTasksNavigationThrottleTest,
       BrowserInitiated_UntrustedParamNotAppended) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures({kContextualTasksSidePanel}, {});
  ON_CALL(*aim_eligibility_service_, IsCobrowseEligible())
      .WillByDefault(Return(false));

  testing::NiceMock<MockBrowserWindowInterface> browser;
  testing::NiceMock<MockContextualTasksPanelController> panel_controller(
      &browser);
  testing::NiceMock<contextual_search::MockContextualSearchContextController>
      mock_controller;

  GURL ai_url(kAiPageUrl);
  auto web_contents = content::WebContentsTester::CreateTestWebContents(
      profile_.get(), content::SiteInstance::Create(profile_.get()));
  webui::SetBrowserWindowInterface(web_contents.get(), &browser);
  sessions::SessionTabHelper::CreateForWebContents(
      web_contents.get(),
      base::BindRepeating([](content::WebContents* contents) {
        return static_cast<sessions::SessionTabHelperDelegate*>(nullptr);
      }));

  auto mock_session = std::make_unique<testing::NiceMock<
      contextual_search::MockContextualSearchSessionHandle>>();
  ON_CALL(*mock_session, GetController())
      .WillByDefault(Return(&mock_controller));
  contextual_search::FileInfo file_info;
  file_info.tab_session_id =
      sessions::SessionTabHelper::IdForTab(web_contents.get());
  ON_CALL(*mock_session, GetSubmittedContextFileInfos)
      .WillByDefault(
          Return(std::vector<contextual_search::FileInfo>{file_info}));
  auto* helper = ContextualSearchWebContentsHelper::GetOrCreateForWebContents(
      web_contents.get());
  helper->SetTaskSession(std::nullopt, std::move(mock_session),
                         /*input_state_model=*/nullptr);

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
  EXPECT_CALL(*service_for_nav_, OnNavigationToAiPageIntercepted(_, _))
      .WillOnce([&](const GURL& intercepted_url,
                    base::WeakPtr<tabs::TabInterface> tab) {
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

namespace {

std::unique_ptr<content::WebContents> CreateCommittedWebContents(
    content::BrowserContext* browser_context,
    std::string_view url) {
  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(
          browser_context, content::SiteInstance::Create(browser_context));
  content::WebContentsTester::For(web_contents.get())
      ->NavigateAndCommit(GURL(url));
  return web_contents;
}

content::RenderFrameHost* AppendSubframe(content::WebContents* web_contents) {
  content::RenderFrameHostTester* rfh_tester =
      content::RenderFrameHostTester::For(web_contents->GetPrimaryMainFrame());
  rfh_tester->InitializeRenderFrameIfNeeded();
  return rfh_tester->AppendChild("subframe");
}

void SetRendererInitiator(content::MockNavigationHandle& handle,
                          content::RenderFrameHost* initiator_rfh,
                          std::string_view origin_url) {
  const content::GlobalRenderFrameHostToken token =
      initiator_rfh->GetGlobalFrameToken();
  handle.set_is_renderer_initiated(true);
  handle.set_initiator_origin(url::Origin::Create(GURL(origin_url)));
  handle.set_initiator_frame_token(&token.frame_token);
  handle.set_initiator_process_id(initiator_rfh->GetProcess()->GetID());
}

ContextualTasksNavigationThrottle* AttachSingleThrottle(
    content::MockNavigationThrottleRegistry& registry) {
  ContextualTasksNavigationThrottle::MaybeCreateAndAdd(registry);
  if (registry.throttles().size() != 1u) {
    return nullptr;
  }
  return static_cast<ContextualTasksNavigationThrottle*>(
      registry.throttles().back().get());
}

}  // namespace

TEST_F(ContextualTasksNavigationThrottleTest,
       SidePanel_CrossWebContentsMainFrame_Cancelled) {
  base::test::ScopedFeatureList scoped_feature_list(
      kContextualTasksSidePanelRearchitecture);
  std::unique_ptr<content::WebContents> panel_contents =
      CreateCommittedWebContents(profile_.get(),
                                 "https://www.google.com/search?q=shoes&gsc=2");
  std::unique_ptr<content::WebContents> child_contents =
      CreateCommittedWebContents(profile_.get(), "https://merchant.test/child");
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  for (const GURL& url :
       {GURL("about:blank"), GURL("about:blank#blocked"),
        GURL("data:text/html,hi"), GURL("blob:https://merchant.test/1234")}) {
    content::MockNavigationHandle handle(url,
                                         panel_contents->GetPrimaryMainFrame());
    handle.set_is_in_primary_main_frame(true);
    SetRendererInitiator(handle, child_contents->GetPrimaryMainFrame(),
                         "https://merchant.test");

    content::MockNavigationThrottleRegistry registry(
        &handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    ContextualTasksNavigationThrottle* throttle =
        AttachSingleThrottle(registry);
    ASSERT_NE(throttle, nullptr);
    EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
              throttle->WillCommitWithoutUrlLoader().action())
        << url;
    EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
              throttle->WillStartRequest().action())
        << url;
  }
}

TEST_F(ContextualTasksNavigationThrottleTest,
       SidePanel_CrossWebContentsSubframe_Cancelled) {
  base::test::ScopedFeatureList scoped_feature_list(
      kContextualTasksSidePanelRearchitecture);
  std::unique_ptr<content::WebContents> panel_contents =
      CreateCommittedWebContents(profile_.get(),
                                 "https://www.google.com/search?q=shoes&gsc=2");
  std::unique_ptr<content::WebContents> child_contents =
      CreateCommittedWebContents(profile_.get(), "https://merchant.test/child");
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  content::RenderFrameHost* panel_subframe =
      AppendSubframe(panel_contents.get());
  content::MockNavigationHandle handle(GURL("about:blank"), panel_subframe);
  SetRendererInitiator(handle, child_contents->GetPrimaryMainFrame(),
                       "https://merchant.test");
  ASSERT_FALSE(handle.IsInOutermostMainFrame());

  content::MockNavigationThrottleRegistry registry(
      &handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  ContextualTasksNavigationThrottle* throttle = AttachSingleThrottle(registry);
  ASSERT_NE(throttle, nullptr);
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillCommitWithoutUrlLoader().action());
  EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
            throttle->WillStartRequest().action());
}

TEST_F(ContextualTasksNavigationThrottleTest,
       SidePanel_SameWebContentsSubframe_Proceeds) {
  base::test::ScopedFeatureList scoped_feature_list(
      kContextualTasksSidePanelRearchitecture);
  std::unique_ptr<content::WebContents> panel_contents =
      CreateCommittedWebContents(profile_.get(),
                                 "https://www.google.com/search?q=shoes&gsc=2");
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  content::RenderFrameHost* panel_subframe =
      AppendSubframe(panel_contents.get());
  content::MockNavigationHandle handle(GURL("about:blank"), panel_subframe);
  SetRendererInitiator(handle, panel_contents->GetPrimaryMainFrame(),
                       "https://www.google.com");
  ASSERT_FALSE(handle.IsInOutermostMainFrame());

  content::MockNavigationThrottleRegistry registry(
      &handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  ContextualTasksNavigationThrottle* throttle = AttachSingleThrottle(registry);
  ASSERT_NE(throttle, nullptr);
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillCommitWithoutUrlLoader().action());
  EXPECT_EQ(content::NavigationThrottle::PROCEED,
            throttle->WillStartRequest().action());
}

TEST_F(ContextualTasksNavigationThrottleTest,
       SidePanel_SubframeToMainFramePivot_Cancelled) {
  base::test::ScopedFeatureList scoped_feature_list(
      kContextualTasksSidePanelRearchitecture);
  std::unique_ptr<content::WebContents> panel_contents =
      CreateCommittedWebContents(profile_.get(),
                                 "https://www.google.com/search?q=shoes&gsc=2");
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  content::RenderFrameHost* panel_subframe =
      AppendSubframe(panel_contents.get());
  for (const GURL& url :
       {GURL("about:blank"), GURL("blob:https://attacker.test/1234")}) {
    content::MockNavigationHandle handle(url,
                                         panel_contents->GetPrimaryMainFrame());
    handle.set_is_in_primary_main_frame(true);
    SetRendererInitiator(handle, panel_subframe, "https://attacker.test");

    content::MockNavigationThrottleRegistry registry(
        &handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    ContextualTasksNavigationThrottle* throttle =
        AttachSingleThrottle(registry);
    ASSERT_NE(throttle, nullptr);
    EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
              throttle->WillCommitWithoutUrlLoader().action())
        << url;
    EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
              throttle->WillStartRequest().action())
        << url;
  }
}

TEST_F(ContextualTasksNavigationThrottleTest,
       SidePanel_SameDocumentAndBrowserInitiated_Proceeds) {
  base::test::ScopedFeatureList scoped_feature_list(
      kContextualTasksSidePanelRearchitecture);
  std::unique_ptr<content::WebContents> panel_contents =
      CreateCommittedWebContents(profile_.get(),
                                 "https://www.google.com/search?q=shoes&gsc=2");
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  {
    content::MockNavigationHandle handle(
        GURL("https://www.google.com/search?q=shoes&gsc=2#section"),
        panel_contents->GetPrimaryMainFrame());
    handle.set_is_in_primary_main_frame(true);
    handle.set_is_same_document(true);
    SetRendererInitiator(handle, panel_contents->GetPrimaryMainFrame(),
                         "https://www.google.com");

    content::MockNavigationThrottleRegistry registry(
        &handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    ContextualTasksNavigationThrottle* throttle =
        AttachSingleThrottle(registry);
    ASSERT_NE(throttle, nullptr);
    EXPECT_EQ(content::NavigationThrottle::PROCEED,
              throttle->WillCommitWithoutUrlLoader().action());
  }
  {
    content::MockNavigationHandle handle(GURL("about:blank"),
                                         panel_contents->GetPrimaryMainFrame());
    handle.set_is_in_primary_main_frame(true);
    handle.set_is_renderer_initiated(false);

    content::MockNavigationThrottleRegistry registry(
        &handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    ContextualTasksNavigationThrottle* throttle =
        AttachSingleThrottle(registry);
    ASSERT_NE(throttle, nullptr);
    EXPECT_EQ(content::NavigationThrottle::PROCEED,
              throttle->WillCommitWithoutUrlLoader().action());
  }
}

TEST_F(ContextualTasksNavigationThrottleTest,
       MaybeCreateAndAddForCommitWithoutUrlLoader_MainFrameGating) {
  base::test::ScopedFeatureList scoped_feature_list(
      kContextualTasksSidePanelRearchitecture);

  // Regular-tab main frame is skipped when no UI service exists yet.
  {
    ASSERT_EQ(nullptr,
              ContextualTasksUiServiceFactory::GetForBrowserContextIfExists(
                  browser_context()));
    std::unique_ptr<content::WebContents> tab_contents =
        CreateCommittedWebContents(browser_context(), "https://example.com");
    content::MockNavigationHandle handle(GURL("about:blank"),
                                         tab_contents->GetPrimaryMainFrame());
    handle.set_is_in_primary_main_frame(true);
    handle.set_is_renderer_initiated(true);

    content::MockNavigationThrottleRegistry registry(
        &handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    ContextualTasksNavigationThrottle::
        MaybeCreateAndAddForCommitWithoutUrlLoader(registry);
    EXPECT_TRUE(registry.throttles().empty());
  }

  // Regular-tab main frame is skipped when the service reports not in panel.
  {
    std::unique_ptr<content::WebContents> tab_contents =
        CreateCommittedWebContents(profile_.get(), "https://example.com");
    service_for_nav_->SetIsWebContentsInSidePanelForTesting(false);
    content::MockNavigationHandle handle(GURL("about:blank"),
                                         tab_contents->GetPrimaryMainFrame());
    handle.set_is_in_primary_main_frame(true);
    handle.set_is_renderer_initiated(true);

    content::MockNavigationThrottleRegistry registry(
        &handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    ContextualTasksNavigationThrottle::
        MaybeCreateAndAddForCommitWithoutUrlLoader(registry);
    EXPECT_TRUE(registry.throttles().empty());
  }

  // Side-panel main frame attaches when the service reports in panel.
  {
    std::unique_ptr<content::WebContents> panel_contents =
        CreateCommittedWebContents(
            profile_.get(), "https://www.google.com/search?q=shoes&gsc=2");
    service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);
    content::MockNavigationHandle handle(GURL("about:blank"),
                                         panel_contents->GetPrimaryMainFrame());
    handle.set_is_in_primary_main_frame(true);
    handle.set_is_renderer_initiated(true);

    content::MockNavigationThrottleRegistry registry(
        &handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    ContextualTasksNavigationThrottle::
        MaybeCreateAndAddForCommitWithoutUrlLoader(registry);
    EXPECT_EQ(1u, registry.throttles().size());
  }
}

TEST_F(ContextualTasksNavigationThrottleTest,
       SidePanel_MailtoAndTel_RequireUserGesture) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksSidePanelRearchitecture}, {});
  std::unique_ptr<content::WebContents> panel_contents =
      CreateCommittedWebContents(profile_.get(),
                                 "https://www.google.com/search?q=shoes&gsc=2");
  service_for_nav_->SetIsWebContentsInSidePanelForTesting(true);

  for (const GURL& url :
       {GURL("mailto:support@example.com"), GURL("tel:+15550100")}) {
    for (bool has_user_gesture : {true, false}) {
      content::MockNavigationHandle handle(
          url, panel_contents->GetPrimaryMainFrame());
      handle.set_is_in_primary_main_frame(true);
      ON_CALL(handle, HasUserGesture()).WillByDefault(Return(has_user_gesture));
      SetRendererInitiator(handle, panel_contents->GetPrimaryMainFrame(),
                           "https://www.google.com");

      content::MockNavigationThrottleRegistry registry(
          &handle,
          content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
      ContextualTasksNavigationThrottle* throttle =
          AttachSingleThrottle(registry);
      ASSERT_NE(throttle, nullptr);
      EXPECT_EQ(has_user_gesture
                    ? content::NavigationThrottle::PROCEED
                    : content::NavigationThrottle::CANCEL_AND_IGNORE,
                throttle->WillStartRequest().action())
          << url << " has_user_gesture=" << has_user_gesture;
    }
  }
}

namespace {

class GuestMockNavigationHandle : public content::MockNavigationHandle {
 public:
  using content::MockNavigationHandle::MockNavigationHandle;

  content::FrameType GetNavigatingFrameType() const override {
    return content::FrameType::kGuestMainFrame;
  }
};

}  // namespace

TEST_F(
    ContextualTasksNavigationThrottleTest,
    EmbeddedGuestBrowserInitiatedRedirect_CrossOriginInterceptedAndSameOriginAllowed) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks}, {kContextualTasksRearchitecture,
                           kContextualTasksSidePanelRearchitecture});

  ON_CALL(*aim_eligibility_service_, IsAimUrl(_, _))
      .WillByDefault(Return(false));
  ON_CALL(*aim_eligibility_service_, IsAimHost(_, _))
      .WillByDefault(Return(false));

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(GURL(chrome::kChromeUIContextualTasksURL));

  const GURL initial_url("https://g.ai/share/sample");
  const GURL external_url("https://attacker.test/landing");
  {
    GuestMockNavigationHandle handle(external_url,
                                     web_contents->GetPrimaryMainFrame());
    handle.set_is_in_primary_main_frame(true);
    handle.set_is_renderer_initiated(false);
    ON_CALL(handle, WasServerRedirect()).WillByDefault(Return(true));
    handle.set_redirect_chain({initial_url, external_url});

    base::RunLoop run_loop;
    GURL captured_url;
    bool captured_is_renderer_initiated = false;
    EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _))
        .WillOnce([&](const content::OpenURLParams& params,
                      const blink::mojom::WindowFeatures&,
                      base::WeakPtr<BrowserWindowInterface>) {
          captured_url = params.url;
          captured_is_renderer_initiated = params.is_renderer_initiated;
          run_loop.Quit();
        });

    content::MockNavigationThrottleRegistry registry(
        &handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    ContextualTasksNavigationThrottle* throttle =
        AttachSingleThrottle(registry);
    ASSERT_NE(throttle, nullptr);
    EXPECT_EQ(content::NavigationThrottle::CANCEL,
              throttle->WillRedirectRequest().action());
    run_loop.Run();
    EXPECT_EQ(captured_url, external_url);
    EXPECT_TRUE(captured_is_renderer_initiated);
  }

  // A multi-hop chain that already crossed origins remains treated as
  // cross-origin even when the final hop is same-origin.
  const GURL external_followup_url("https://attacker.test/next");
  {
    GuestMockNavigationHandle handle(external_followup_url,
                                     web_contents->GetPrimaryMainFrame());
    handle.set_is_in_primary_main_frame(true);
    handle.set_is_renderer_initiated(false);
    ON_CALL(handle, WasServerRedirect()).WillByDefault(Return(true));
    handle.set_redirect_chain(
        {initial_url, external_url, external_followup_url});

    base::RunLoop run_loop;
    GURL captured_url;
    bool captured_is_renderer_initiated = false;
    EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _))
        .WillOnce([&](const content::OpenURLParams& params,
                      const blink::mojom::WindowFeatures&,
                      base::WeakPtr<BrowserWindowInterface>) {
          captured_url = params.url;
          captured_is_renderer_initiated = params.is_renderer_initiated;
          run_loop.Quit();
        });

    content::MockNavigationThrottleRegistry registry(
        &handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    ContextualTasksNavigationThrottle* throttle =
        AttachSingleThrottle(registry);
    ASSERT_NE(throttle, nullptr);
    EXPECT_EQ(content::NavigationThrottle::CANCEL,
              throttle->WillRedirectRequest().action());
    run_loop.Run();
    EXPECT_EQ(captured_url, external_followup_url);
    EXPECT_TRUE(captured_is_renderer_initiated);
  }

  // Same-origin server redirects keep their original browser-initiated flag.
  const GURL same_origin_url("https://g.ai/share/sample?gsc=2&hl=en&cs=0");
  {
    GuestMockNavigationHandle handle(same_origin_url,
                                     web_contents->GetPrimaryMainFrame());
    handle.set_is_in_primary_main_frame(true);
    handle.set_is_renderer_initiated(false);
    ON_CALL(handle, WasServerRedirect()).WillByDefault(Return(true));
    handle.set_redirect_chain({initial_url, same_origin_url});

    EXPECT_CALL(*service_for_nav_, OpenUrl(_, _, _)).Times(0);

    content::MockNavigationThrottleRegistry registry(
        &handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    ContextualTasksNavigationThrottle* throttle =
        AttachSingleThrottle(registry);
    ASSERT_NE(throttle, nullptr);
    EXPECT_EQ(content::NavigationThrottle::PROCEED,
              throttle->WillRedirectRequest().action());
  }
}

TEST_F(ContextualTasksNavigationThrottleTest,
       EmbeddedGuestBrowserInitiatedRedirect_NonHttpSchemeCancelled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeatures(
      {kContextualTasks}, {kContextualTasksRearchitecture,
                           kContextualTasksSidePanelRearchitecture});

  std::unique_ptr<content::WebContents> web_contents =
      content::WebContentsTester::CreateTestWebContents(
          profile_.get(), content::SiteInstance::Create(profile_.get()));
  content::WebContentsTester::For(web_contents.get())
      ->SetLastCommittedURL(GURL(chrome::kChromeUIContextualTasksURL));

  const GURL initial_url("https://g.ai/share/sample");
  for (const GURL& target : {GURL("about:blank"), GURL("data:text/html,sample"),
                             GURL("javascript:alert(1)")}) {
    GuestMockNavigationHandle handle(target,
                                     web_contents->GetPrimaryMainFrame());
    handle.set_is_in_primary_main_frame(true);
    handle.set_is_renderer_initiated(false);
    ON_CALL(handle, WasServerRedirect()).WillByDefault(Return(true));
    handle.set_redirect_chain({initial_url, target});

    content::MockNavigationThrottleRegistry registry(
        &handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    ContextualTasksNavigationThrottle* throttle =
        AttachSingleThrottle(registry);
    ASSERT_NE(throttle, nullptr);
    EXPECT_EQ(content::NavigationThrottle::CANCEL_AND_IGNORE,
              throttle->WillRedirectRequest().action())
        << target;
  }
}

}  // namespace contextual_tasks
